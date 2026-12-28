#pragma once

// Diagnostic layer only. The timing layer is built without these wrappers.
// Count application API calls, never the layer's own signal, query or copy work.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <tuple>
#include <vulkan/vulkan_core.h>

namespace calls {
#ifndef VK_VERSION_1_4
#error "The optional call counter requires Vulkan 1.4 headers, including the promoted command aliases."
#endif

// clang-format off
#define DAO_TRACE_FUNCTIONS(X) \
    X(CmdDraw) X(CmdDrawIndexed) X(CmdDrawIndirect) X(CmdDrawIndexedIndirect) \
    X(CmdDrawIndirectCount) X(CmdDrawIndexedIndirectCount) \
    X(CmdDrawIndirectCountKHR) X(CmdDrawIndexedIndirectCountKHR) \
    X(CmdDrawMultiEXT) X(CmdDrawMultiIndexedEXT) X(CmdDispatch) X(CmdDispatchIndirect) \
    X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdBindDescriptorSets2) X(CmdBindDescriptorSets2KHR) \
    X(CmdBindVertexBuffers) X(CmdBindVertexBuffers2) X(CmdBindVertexBuffers2EXT) \
    X(CmdBindIndexBuffer) X(CmdBindIndexBuffer2) X(CmdBindIndexBuffer2KHR) \
    X(GetDescriptorEXT) X(CmdBindDescriptorBuffersEXT) X(CmdSetDescriptorBufferOffsetsEXT) \
    X(CmdSetDescriptorBufferOffsets2EXT) X(CmdBindDescriptorBufferEmbeddedSamplersEXT) \
    X(CmdBindDescriptorBufferEmbeddedSamplers2EXT) \
    X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(UpdateDescriptorSetWithTemplate) \
    X(UpdateDescriptorSetWithTemplateKHR) X(CmdPushDescriptorSet) X(CmdPushDescriptorSetKHR) \
    X(CmdPushDescriptorSet2) X(CmdPushDescriptorSet2KHR) X(CmdPushDescriptorSetWithTemplate) \
    X(CmdPushDescriptorSetWithTemplateKHR) X(CmdPushDescriptorSetWithTemplate2) \
    X(CmdPushDescriptorSetWithTemplate2KHR) X(CmdPushConstants) X(CmdPushConstants2) X(CmdPushConstants2KHR) \
    X(CmdBeginRendering) X(CmdBeginRenderingKHR) X(CmdBeginRenderPass) \
    X(CmdBeginRenderPass2) X(CmdBeginRenderPass2KHR) X(CmdPipelineBarrier) \
    X(CmdPipelineBarrier2) X(CmdPipelineBarrier2KHR) X(CmdCopyBufferToImage) \
    X(CmdCopyBufferToImage2) X(CmdCopyBufferToImage2KHR) X(CmdCopyImageToBuffer) \
    X(CmdCopyImageToBuffer2) X(CmdCopyImageToBuffer2KHR) X(CmdCopyBuffer) X(CmdCopyBuffer2) \
    X(CmdCopyBuffer2KHR) X(CmdBlitImage) X(CmdBlitImage2) X(CmdBlitImage2KHR) \
    X(CreateGraphicsPipelines) X(CreateShaderModule) X(CreateBuffer) X(CreateImage) \
    X(WaitForFences) X(WaitSemaphores) X(WaitSemaphoresKHR) X(DeviceWaitIdle)

#define DAO_TRACE_FIELDS(X) DAO_TRACE_FUNCTIONS(X) X(QueueSubmit) X(QueueWaitIdle) X(DescriptorWrites)
#define DAO_KEY(name) name,
enum Key { DAO_TRACE_FIELDS(DAO_KEY) Count };
#undef DAO_KEY
// clang-format on

static std::atomic<uint64_t> values[Count]{};
static FILE *out;

static void note(Key key, uint64_t amount = 1)
{
    values[key].fetch_add(amount, std::memory_order_relaxed);
}

// A different specialization for every entry point keeps core and KHR aliases
// separate even when their function types are identical.
template <Key, class> struct Wrapped;

template <Key key, class Result, class... Args>
struct Wrapped<key, Result(VKAPI_PTR *)(Args...)> {
    inline static Result(VKAPI_PTR *next)(Args...);

    static Result VKAPI_CALL call(Args... args)
    {
        note(key);
        if constexpr (key == UpdateDescriptorSets)
            note(DescriptorWrites, std::get<1>(std::tie(args...)));
        return next(args...);
    }
};

#define DAO_TYPE(name) Wrapped<name, PFN_vk##name>
static bool open(VkDevice device, PFN_vkGetDeviceProcAddr lookup, const std::string &path)
{
#define DAO_LOAD(name) DAO_TYPE(name)::next = reinterpret_cast<PFN_vk##name>(lookup(device, "vk" #name));
    DAO_TRACE_FUNCTIONS(DAO_LOAD)
#undef DAO_LOAD
    out = std::fopen((path + "calls.csv").c_str(), "w");
    if (!out)
        return false;
#define DAO_HEADING(name) "," #name
    std::fputs("frame" DAO_TRACE_FIELDS(DAO_HEADING) "\n", out);
#undef DAO_HEADING
    return true;
}

static PFN_vkVoidFunction proc(const char *fn)
{
#define DAO_GET(name)                                                                                        \
    if (!std::strcmp(fn, "vk" #name) && DAO_TYPE(name)::next)                                                \
        return reinterpret_cast<PFN_vkVoidFunction>(DAO_TYPE(name)::call);
    DAO_TRACE_FUNCTIONS(DAO_GET)
#undef DAO_GET
    return nullptr;
}

// DXVK can record on other threads. Interpret window totals as rates per
// presented frame, never as the exact command list of a particular frame.
static void present(uint64_t frame)
{
    std::fprintf(out, "%llu", (unsigned long long)frame);
    for (auto &v : values)
        std::fprintf(out, ",%llu", (unsigned long long)v.exchange(0, std::memory_order_relaxed));
    std::fputc('\n', out);
}

#undef DAO_TYPE
#undef DAO_TRACE_FIELDS
#undef DAO_TRACE_FUNCTIONS
} // namespace calls
