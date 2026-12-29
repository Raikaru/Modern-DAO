#pragma once
#include <atomic>
#include <cstdint>
#include <string.h>
#include <type_traits>
#ifdef DAO_LINUX_ENGINE
#include <chrono>
#include <condition_variable>
#include <mutex>
#endif

namespace Renderer
{
// Command ids written by Renderer::ThreadedGraphicsDriver (one per recorded call).
enum GraphicsCommandId
{
    CmdBeginScene = 0,
    CmdEndScene = 1,
    CmdPresent = 2,
    CmdClear = 3,
    CmdSetScissorRect = 4,
    CmdUnbindRenderTarget = 5,
    CmdBindSwapSurface = 6,
    CmdPresentSurface = 7,
    CmdPresentSurfaceRect = 8,
    CmdSetRenderTargetTexture = 9,
    CmdApplyViewport = 10,
    CmdSetVertexShader = 11,
    CmdSetPixelShader = 12,
    CmdSetRenderState = 13,
    CmdSetSamplerState = 14,
    CmdSetTexture = 15,
    CmdCopyBackBufferToSurface = 16,
    CmdDrawBatch = 17,
    CmdDrawBatchRange = 18,
    CmdSetClearColor = 19,
    CmdSetClearDepth = 20,
    CmdSetClearStencil = 21,
    CmdSetShaderParameterData = 22,
    CmdSetShaderConstants = 23,
    CmdSetShaderParameterFloat4 = 24,
    CmdDestroySwapChain = 25,
    CmdDestroyViewport = 26,
    CmdDestroyStream = 27,
    CmdDestroyBatch = 28,
    CmdDestroyShader = 29,
    CmdDestroyTexture = 30,
    CmdDestroyRenderTarget = 31,
    CmdDestroyFontGlyphBatch = 32,
    CmdStretchRect = 33,
    CmdSetShaderParameterBool = 34,
    CmdDrawBatchIndexedRange = 35,
    CmdSetGammaRamp = 36,
    CmdUploadTextureLevel = 37,
    CmdUnlockBuffer = 38,
    CmdSaveToFile = 39,
    CmdSaveToFileOther = 40,
#ifdef DAO_LINUX_ENGINE
    CmdSetShaderConstantRanges = 41,
#endif
};

class GraphicsCommandRing
{
  public:
#ifdef DAO_LINUX_ENGINE
    // Producer only. Bindings survive consecutive draws during a submission
    // stage. They never cross a drain, a target or driver switch, resource
    // destruction, a nested stage, or any other non-draw publication.
    class BindingScope
    {
        GraphicsCommandRing *ring;

      public:
        explicit BindingScope(GraphicsCommandRing *commands) : ring(commands)
        {
            if (ring && ring->reuseBindings)
                ring->bindings.begin();
        }
        ~BindingScope()
        {
            if (ring)
                ring->bindings.end();
        }
        BindingScope(const BindingScope &) = delete;
        BindingScope &operator=(const BindingScope &) = delete;
    };
    class Bindings
    {
        // Keep null as a valid unbind, separate from an unknown slot.
        static constexpr unsigned stages = 16;
        static constexpr unsigned active = 1u << 31;
        const void *slots[stages + 2]{};
        unsigned known = 0;
        bool unchanged(unsigned index, const void *value)
        {
            if (!known)
                return false;
            const unsigned bit = 1u << index;
            if ((known & bit) && slots[index] == value)
                return true;
            known |= bit;
            slots[index] = value;
            return false;
        }

      public:
        void begin() { known = active; }
        void end() { known = 0; }
        bool vertex(const void *value) { return unchanged(stages, value); }
        bool pixel(const void *value) { return unchanged(stages + 1, value); }
        bool texture(unsigned stage, const void *value)
        {
            return stage < stages && unchanged(stage, value);
        }
    };

    // The producer owns writeCursor and the render thread owns readCursor.
    // Publish payloads with release stores. The opposite acquire on retirement
    // lets the producer rewind both cursors only after the final read.
    // Only the producer touches staged. A draw publishes all of its preceding
    // state packets with one release. Always flush before a drain or reset,
    // including a reserve that reaches the end of the command buffer.
    void StageState() { ++staged; }
    void Publish()
    {
        ++staged;
        FlushState();
    }
    void PublishDraw()
    {
        ++staged;
        PublishStaged();
    }
    void FlushState()
    {
        bindings.end();
        PublishStaged();
    }

  private:
    void PublishStaged()
    {
        if (!staged)
            return;
        published.store(published.load(std::memory_order_relaxed) + staged, std::memory_order_release);
        staged = 0;
        if (waiting.load(std::memory_order_relaxed))
        {
            std::lock_guard<std::mutex> lock(wakeMutex);
            waiting.store(false, std::memory_order_relaxed);
            ready.notify_one();
        }
    }

  public:
    void Retire(unsigned count = 1)
    {
        retired.store(retired.load(std::memory_order_relaxed) + count, std::memory_order_release);
    }
    int Pending() const
    {
        const auto done = retired.load(std::memory_order_acquire);
        return static_cast<int>(published.load(std::memory_order_acquire) - done);
    }
    void WaitForWork()
    {
        // The render thread also services loading and shutdown tasks.
        // Bound the idle wait, then let its scheduler check the other queues.
        std::unique_lock<std::mutex> lock(wakeMutex);
        waiting.store(true);
        ready.wait_for(lock, std::chrono::microseconds(250), [this] { return Pending() > 0; });
        waiting.store(false, std::memory_order_relaxed);
    }
    // A drain can wait for several draws or a driver submission. Signal
    // once when the queue empties, outside the per-command path.
    void WaitForDrain()
    {
        std::unique_lock<std::mutex> lock(wakeMutex);
        draining.store(true);
        empty.wait_for(lock, std::chrono::microseconds(250), [this] { return Pending() == 0; });
        draining.store(false, std::memory_order_relaxed);
    }
    void NotifyDrained()
    {
        if (draining.load(std::memory_order_relaxed))
        {
            std::lock_guard<std::mutex> lock(wakeMutex);
            empty.notify_one();
        }
    }
#else
    // Publish a command only after writing its payload. The consumer must
    // finish reading that payload before retiring it. Keep the original
    // interlocked operations' sequentially consistent ordering.
    void Publish() { pendingCommands.fetch_add(1); }
    void StageState() { Publish(); }
    void PublishDraw() { Publish(); }
    void Retire() { pendingCommands.fetch_sub(1); }
    int Pending() const { return pendingCommands.load(); }
#endif

    // The ring is word aligned, including when a 64-bit pointer follows an opcode.
    // Both threads serialize native pointers and native text, never file-format data.
    using CapturePath = wchar_t[512];
    static constexpr unsigned int Padded(unsigned int size) { return (size + 3u) & ~3u; }
    static constexpr unsigned int CommandBytes(unsigned int words, unsigned int pointers, unsigned int payload = 0)
    {
        return 4u * words + static_cast<unsigned int>(sizeof(void *)) * pointers + Padded(payload);
    }
    void Reserve(unsigned int words, unsigned int pointers = 0, unsigned int payload = 0);
    void SkipBytes(unsigned int byteCount);
    void PushBytes(const void *src, unsigned int size)
    {
        if (size)
            memcpy(writeCursor, src, size);
        writeCursor = static_cast<char *>(writeCursor) + Padded(size);
    }
    void PushInt(int value) { PushBytes(&value, sizeof(value)); }
    // The fields have no padding between them, even for an unaligned
    // native pointer. Advance the shared cursor once for the whole packet.
    static char *AppendFields(char *cursor) { return cursor; }
    template <class First, class... Rest>
    static char *AppendFields(char *cursor, const First &value, const Rest &...rest)
    {
        static_assert(std::is_trivially_copyable<First>::value &&
                      (sizeof(First) == 4 || std::is_pointer<First>::value),
                      "A command field must be one word or a native pointer");
        memcpy(cursor, &value, sizeof(value));
        return AppendFields(cursor + sizeof(value), rest...);
    }
    template <class... Fields> void PushFields(Fields... fields)
    {
        writeCursor = AppendFields(static_cast<char *>(writeCursor), fields...);
    }
    void PushFloat(float value) { PushBytes(&value, sizeof(value)); }
    void PushPtr(const void *value) { PushBytes(&value, sizeof(value)); }
    void PushPath(const wchar_t *src)
    {
        CapturePath path{};
        for (unsigned int i = 0; i + 1 < sizeof(path) / sizeof(*path) && src[i]; ++i)
            path[i] = src[i];
        PushBytes(path, sizeof(path));
    }
    template <class T> T ReadValue()
    {
        static_assert(sizeof(T) % 4 == 0, "Command fields must occupy whole words");
        T value;
        memcpy(&value, readCursor, sizeof(value));
        readCursor += sizeof(T) / 4;
        return value;
    }
    unsigned int commandBuffer[0x180000]; // 0x600000 bytes of 32-bit words
#ifdef DAO_LINUX_ENGINE
    bool reuseBindings = true;
    Bindings bindings;
    void *writeCursor;
    unsigned int *bufferEnd;
    int freeBytes;
    unsigned staged = 0;
    std::atomic<std::uint64_t> published{0};
    std::atomic<bool> waiting{false};
    std::atomic<bool> draining{false};
    // Separate the two writers without requiring over-aligned allocation.
    char separation[64];
    unsigned int *readCursor;
    std::atomic<std::uint64_t> retired{0};
    std::mutex wakeMutex;
    std::condition_variable ready;
    std::condition_variable empty;
#else
    void *writeCursor;                    // +0x600000
    unsigned int *readCursor;             // +0x600004
    unsigned int *bufferEnd;              // +0x600008, one past commandBuffer
    int freeBytes;                        // +0x60000C
    std::atomic<std::int32_t> pendingCommands{0}; // +0x600010 in Win32
    char pad_600014[0x4];                 // +0x600014 to the end, unproven
#endif
};
} // namespace Renderer
