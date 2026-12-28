#pragma once
#include <atomic>
#include <cstdint>
#include <string.h>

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
};

class GraphicsCommandRing
{
  public:
    // Publish a command only after writing its payload. The consumer must
    // finish reading that payload before retiring it. Keep the original
    // interlocked operations' sequentially consistent ordering.
    void Publish() { pendingCommands.fetch_add(1); }
    void Retire() { pendingCommands.fetch_sub(1); }
    int Pending() const { return pendingCommands.load(); }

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
    void *writeCursor;                    // +0x600000
    unsigned int *readCursor;             // +0x600004
    unsigned int *bufferEnd;              // +0x600008, one past commandBuffer
    int freeBytes;                        // +0x60000C
    std::atomic<std::int32_t> pendingCommands{0}; // +0x600010 in Win32
    char pad_600014[0x4];                 // +0x600014 to the end, unproven
};
} // namespace Renderer
