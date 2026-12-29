#pragma once

#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace dao::vita::gxm {
inline void check(int result, const char *operation)
{
    if (result < 0) {
        char reason[128];
        std::snprintf(reason, sizeof(reason), "%s failed (0x%08x)", operation, unsigned(result));
        throw std::runtime_error(reason);
    }
}

inline std::uint64_t now() { return sceKernelGetProcessTimeWide(); }

inline unsigned checkedSize(std::uint64_t size)
{
    // Also keep additions for page rounding representable on ARMv7.
    if (size > 0x7fffffffu) throw std::runtime_error("GXM allocation is too large");
    return static_cast<unsigned>(size);
}

inline unsigned rounded(std::uint64_t size, unsigned alignment)
{
    return checkedSize((size + alignment - 1) & ~std::uint64_t(alignment - 1));
}

// Every GPU-visible allocation is uncached from the CPU's point of view.
// USSE programs require their own mapping API and a patcher-relative offset.
class Block {
public:
    enum class Kind { stream, display, surface, asset, vertexUsse, fragmentUsse };

    Block() = default;
    Block(const Block &) = delete;
    Block &operator=(const Block &) = delete;
    ~Block()
    {
        if (mapped) {
            if (kind == Kind::vertexUsse) sceGxmUnmapVertexUsseMemory(base);
            else if (kind == Kind::fragmentUsse) sceGxmUnmapFragmentUsseMemory(base);
            else sceGxmUnmapMemory(base);
        }
        if (uid >= 0) sceKernelFreeMemBlock(uid);
    }

    void allocate(const char *name, std::uint64_t requested, Kind usage = Kind::stream)
    {
        if (!requested) return;
        if (uid >= 0) throw std::logic_error("GXM block already allocated");
        kind = usage;
        if (kind == Kind::display || kind == Kind::asset || kind == Kind::surface) {
            bytes = rounded(requested, 256 * 1024);
            uid = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, nullptr);
        }
        if (uid < 0 && kind != Kind::display) {
            bytes = rounded(requested, 4096);
            uid = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_NC_RW, bytes, nullptr);
        }
        check(uid, name);
        check(sceKernelGetMemBlockBase(uid, &base), "GXM block base");
        if (kind == Kind::vertexUsse)
            check(sceGxmMapVertexUsseMemory(base, bytes, &offset), "GXM vertex USSE map");
        else if (kind == Kind::fragmentUsse)
            check(sceGxmMapFragmentUsseMemory(base, bytes, &offset), "GXM fragment USSE map");
        else
            check(sceGxmMapMemory(base, bytes, kind == Kind::asset ? SCE_GXM_MEMORY_ATTRIB_READ :
                                                                     SCE_GXM_MEMORY_ATTRIB_RW), "GXM map");
        mapped = true;
    }

    template<class T = std::uint8_t> T *data() const { return static_cast<T *>(base); }
    unsigned size() const { return bytes; }
    unsigned usse() const { return offset; }

private:
    SceUID uid = -1;
    void *base = nullptr;
    unsigned bytes = 0, offset = 0;
    Kind kind = Kind::stream;
    bool mapped = false;
};
} // namespace dao::vita::gxm
