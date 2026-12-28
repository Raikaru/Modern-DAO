#include "D3DDriver/ShaderMetadata.h"
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>
#include <stdexcept>
namespace
{
struct Constant
{
    D3DXCONSTANT_DESC desc{};
    std::vector<Constant> members;
    static D3DXHANDLE handle(const Constant &c)
    {
        return reinterpret_cast<D3DXHANDLE>(&c);
    }
};
class Table final : public ID3DXConstantTable
{
    std::vector<unsigned char> bytes;
    std::atomic<ULONG> refs{1};
    D3DXCONSTANTTABLE_DESC desc{"", 0, 0};
    std::vector<Constant> roots;
    unsigned count = 0;
    template <class T> T read(size_t offset) const
    {
        if (offset > bytes.size() || bytes.size() - offset < sizeof(T))
            throw std::invalid_argument("invalid CTAB offset");
        T val;
        std::memcpy(&val, bytes.data() + offset, sizeof(val));
        return val;
    }
    unsigned word(size_t offset) const
    {
        return read<uint16_t>(offset);
    }
    size_t dword(size_t offset) const
    {
        return read<uint32_t>(offset);
    }
    const char *text(size_t offset) const
    {
        if (offset >= bytes.size() || !std::memchr(bytes.data() + offset, 0, bytes.size() - offset))
            throw std::invalid_argument("invalid CTAB name");
        return reinterpret_cast<const char *>(bytes.data() + offset);
    }
    unsigned parse(Constant &c, size_t name, size_t type, unsigned set, unsigned reg, unsigned depth)
    {
        if (depth > 16 || ++count > 8192 || set > 3)
            throw std::invalid_argument("invalid CTAB member");
        auto &d = c.desc;
        d.Name = text(name);
        d.RegisterSet = D3DXREGISTER_SET(set);
        d.RegisterIndex = reg;
        d.Class = D3DXPARAMETER_CLASS(word(type));
        d.Type = D3DXPARAMETER_TYPE(word(type + 2));
        d.Rows = word(type + 4);
        d.Columns = word(type + 6);
        d.Elements = word(type + 8);
        d.StructMembers = word(type + 10);
        if (d.StructMembers > 1024 || d.Elements > 4096)
            throw std::invalid_argument("invalid CTAB dimensions");
        const size_t members = dword(type + 12);
        c.members.resize(d.StructMembers);
        unsigned used = 0;
        for (unsigned i = 0; i < d.StructMembers; ++i)
        {
            size_t offset = members + i * 8;
            used += parse(c.members[i], dword(offset), dword(offset + 4), set, reg + used, depth + 1);
        }
        if (!d.StructMembers)
        {
            if (set == D3DXRS_BOOL)
                used = d.Rows * d.Columns;
            else if (d.Class == D3DXPC_MATRIX_COLUMNS)
                used = d.Columns;
            else
                used = d.Rows;
        }
        const uint64_t n = std::max(1u, d.Elements);
        if (n * used > 65535 || n * d.Rows * d.Columns > 1048576)
            throw std::invalid_argument("CTAB size");
        d.Bytes = unsigned(4 * n * d.Rows * d.Columns);
        d.RegisterCount = unsigned(n * used);
        return d.RegisterCount;
    }
    const std::vector<Constant> &children(D3DXHANDLE h) const
    {
        return h ? reinterpret_cast<const Constant *>(h)->members : roots;
    }

  public:
    void load(const DWORD *input, size_t size)
    {
        if (!size)
            return;
        bytes.resize(size);
        std::memcpy(bytes.data(), input, size);
        if (dword(0) < 28)
            throw std::invalid_argument("invalid CTAB");
        desc.Creator = text(dword(4));
        desc.Version = dword(8);
        desc.Constants = unsigned(dword(12));
        size_t offset = dword(16);
        if (desc.Constants > 4096)
            throw std::invalid_argument("CTAB size");
        roots.resize(desc.Constants);
        for (auto &c : roots)
        {
            parse(c, dword(offset), dword(offset + 12), word(offset + 4), word(offset + 6), 0);
            c.desc.RegisterCount = word(offset + 8);
            const size_t def = dword(offset + 16);
            if (def && def < bytes.size() && c.desc.RegisterCount * 16 <= bytes.size() - def)
                c.desc.DefaultValue = bytes.data() + def;
            offset += 20;
        }
    }
    HRESULT QueryInterface(REFIID, void **p) override
    {
        if (p)
            *p = nullptr;
        return E_NOINTERFACE;
    }
    ULONG AddRef() override
    {
        return ++refs;
    }
    ULONG Release() override
    {
        auto left = --refs;
        if (!left)
            delete this;
        return left;
    }
    void *GetBufferPointer() override
    {
        return bytes.data();
    }
    DWORD GetBufferSize() override
    {
        return DWORD(bytes.size());
    }
    HRESULT GetDesc(D3DXCONSTANTTABLE_DESC *out) override
    {
        if (!out)
            return E_POINTER;
        *out = desc;
        return S_OK;
    }
    HRESULT GetConstantDesc(D3DXHANDLE h, D3DXCONSTANT_DESC *out, UINT *n) override
    {
        if (!out || !h || !n || !*n)
            return D3DERR_INVALIDCALL;
        *out = reinterpret_cast<const Constant *>(h)->desc;
        *n = 1;
        return S_OK;
    }
    UINT GetSamplerIndex(D3DXHANDLE h) override
    {
        return h ? reinterpret_cast<const Constant *>(h)->desc.RegisterIndex : ~0u;
    }
    D3DXHANDLE GetConstant(D3DXHANDLE h, UINT i) override
    {
        auto &v = children(h);
        return i < v.size() ? Constant::handle(v[i]) : nullptr;
    }
    D3DXHANDLE GetConstantByName(D3DXHANDLE h, const char *name) override
    {
        if (name)
            for (auto &c : children(h))
                if (std::strcmp(c.desc.Name, name) == 0)
                    return Constant::handle(c);
        return nullptr;
    }
    D3DXHANDLE GetConstantElement(D3DXHANDLE, UINT) override
    {
        return nullptr;
    }
    // The engine submits its own registers. The read-only table cannot bind them.
    HRESULT SetDefaults(IDirect3DDevice9 *) override
    {
        return E_NOTIMPL;
    }
    HRESULT SetValue(IDirect3DDevice9 *, D3DXHANDLE, const void *, UINT) override
    {
        return E_NOTIMPL;
    }
#define DAO_NO_SCALAR(name, t)                                                                                     \
    HRESULT Set##name(IDirect3DDevice9 *, D3DXHANDLE, t) override                                                  \
    {                                                                                                              \
        return E_NOTIMPL;                                                                                          \
    }                                                                                                              \
    HRESULT Set##name##Array(IDirect3DDevice9 *, D3DXHANDLE, const t *, UINT) override                             \
    {                                                                                                              \
        return E_NOTIMPL;                                                                                          \
    }
    DAO_NO_SCALAR(Bool, WINBOOL)
    DAO_NO_SCALAR(Int, INT)
    DAO_NO_SCALAR(Float, float)
#define DAO_NO_MATRIX(name, t)                                                                                     \
    HRESULT Set##name(IDirect3DDevice9 *, D3DXHANDLE, const t *) override                                          \
    {                                                                                                              \
        return E_NOTIMPL;                                                                                          \
    }                                                                                                              \
    HRESULT Set##name##Array(IDirect3DDevice9 *, D3DXHANDLE, const t *, UINT) override                             \
    {                                                                                                              \
        return E_NOTIMPL;                                                                                          \
    }
    DAO_NO_MATRIX(Vector, D3DXVECTOR4)
    DAO_NO_MATRIX(Matrix, D3DXMATRIX)
    DAO_NO_MATRIX(MatrixTranspose, D3DXMATRIX)
    HRESULT SetMatrixPointerArray(IDirect3DDevice9 *, D3DXHANDLE, const D3DXMATRIX **, UINT) override
    {
        return E_NOTIMPL;
    }
    HRESULT SetMatrixTransposePointerArray(IDirect3DDevice9 *, D3DXHANDLE, const D3DXMATRIX **, UINT) override
    {
        return E_NOTIMPL;
    }
};
} // namespace
HRESULT readShaderMetadata(const DWORD *tokens, unsigned length, ID3DXConstantTable **out)
{
    if (!out || !tokens || length % 4 || length < 8)
        return D3DERR_INVALIDCALL;
    *out = nullptr;
    auto table = std::make_unique<Table>();
    size_t n = length / 4;
    for (size_t i = 1; i < n;)
    {
        DWORD instruction = tokens[i++];
        auto op = instruction & 0xffffu;
        if (op == D3DSIO_END)
            break;
        if (op == D3DSIO_COMMENT)
        {
            size_t count = (instruction >> 16) & 0x7fffu;
            if (count > n - i)
                return D3DERR_INVALIDCALL;
            if (count && tokens[i] == 0x42415443u)
            {
                try
                {
                    table->load(tokens + i + 1, (count - 1) * 4);
                }
                catch (const std::invalid_argument &)
                {
                    return D3DERR_INVALIDCALL;
                }
                break;
            }
            i += count;
        }
        else
        {
            i += (instruction >> 24) & 15u;
        }
    }
    *out = table.release();
    return S_OK;
}
