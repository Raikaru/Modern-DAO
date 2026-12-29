#include "binding.h"
#include "CVirtualMachineScript.h"
#include "CVirtualMachineCmdImplementer.h"
#include "Clock.h"
#include "Diagnostics.h"
#include "Math/Vector3Scale.h"
#include "Math/Vector4f.h"

#include <cstdarg>
#include <cwchar>
#include <stdexcept>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#else
#include <chrono>
#endif

namespace {
thread_local Resource *bound;
constexpr wchar_t lower(wchar_t ch)
{
    return ch >= L'A' && ch <= L'Z' ? wchar_t(ch - L'A' + L'a') : ch;
}
} // namespace

Resource::Resource(const dao::vita::campaign::ItemScript &value)
    : Resource(value.name(), value.bytes(), -1) {}
Resource::Resource(const std::string &key, const std::vector<std::uint8_t> &code, int floor)
    : previous(bound), name(key), bytes(code), stackFloor(floor)
{
    bound = this;
}
Resource::~Resource() { bound = previous; }

bool dao::vita::campaign::detail::checkInstruction(const CVirtualMachine &vm, const std::uint8_t *p)
{
    if (!bound) return false;
    if (bound->stackFloor < 0 || checkAreaOperand(vm, p, bound->stackFloor)) return true;
    bound->rejectedOpcode = p[0];
    bound->rejectedSubtype = p[1];
    return false;
}

extern const unsigned int kReadPriorityMedium = 2;
extern const unsigned int kReadPriorityHigh = 3;
Resources::Resources() : resource(nullptr) {}
Resources::Resources(Resource *raw) : resource(raw) {}
Resources::Resources(const Resources &) = default;
Resources &Resources::operator=(const Resources &) = default;
Resources::~Resources() = default;
void Resources::Release() { resource = nullptr; }
void *Resources::Data() const
{
    // CVirtualMachineScript stores a mutable pointer but only reads bytecode.
    return resource ? const_cast<std::uint8_t *>(resource->bytes.data()) : nullptr;
}
int Resources::Size() const { return resource ? int(resource->bytes.size()) : 0; }
Resources Resources::Find(const ECBase::ECString &name, unsigned)
{
    if (!bound) return {};
    const ECBase::ECString base(bound->name.c_str());
    if (!name.EqualsNoCase(base + ECBase::ECString(L".ncs"))) return {};
    return Resources(bound);
}
Resources Resources::FindNoWait(const ECBase::ECString &name, unsigned priority)
{
    return Find(name, priority);
}

void *ECMemory::AllocateInPool(unsigned bytes, int, const wchar_t *, int)
{
    // StringAllocator releases with ::operator delete.
    return ::operator new(bytes);
}

namespace ECBase {
ECString::ECString() = default;
ECString::ECString(const ECString &) = default;
ECString::~ECString() = default;
ECString &ECString::operator=(const ECString &) = default;
ECString::ECString(const wchar_t *text) : BaseString(text ? text : L"") {}
ECString::ECString(const char *text)
{
    // Script resource names, item rule constants and object tags are ASCII.
    if (text) for (; *text; ++text) {
        if (static_cast<unsigned char>(*text) > 127) throw std::runtime_error("Non-ASCII script text");
        push_back(*text);
    }
}
bool ECString::EqualsNoCase(const ECString &other) const
{
    return size() == other.size() && std::equal(begin(), end(), other.begin(),
        [](wchar_t a, wchar_t b) { return lower(a) == lower(b); });
}
ECString ECString::operator+(const ECString &other) const
{
    ECString out(*this);
    out.BaseString::append(other);
    return out;
}
void ECString::Format(ECString *out, const wchar_t *format, ...)
{
    // The engine uses Microsoft's wide %s. Normalize the VM's wide-string
    // calls and stage output separately for aliased source/destination.
    std::wstring fmt(format);
    for (size_t i = 0; (i = fmt.find(L"%s", i)) != std::wstring::npos; i += 3)
        fmt.insert(i + 1, 1, L'l');
    wchar_t buffer[512];
    va_list args;
    va_start(args, format);
    const int size = std::vswprintf(buffer, 512, fmt.c_str(), args);
    va_end(args);
    if (size < 0 || size >= 512) throw std::runtime_error("Script text exceeds format limit");
    out->assign(buffer, static_cast<size_t>(size));
}
} // namespace ECBase

// These definitions directly follow VectorMath.cpp and CClientExoApp.cpp.
// Those translation units also require x86 intrinsics and the desktop game.
template Math::Vector4f *Vector3::Scale3(Math::Vector4f *, const Math::Vector4f *, float);
Math::Vector4f *Vector3::DivideScalar(Math::Vector4f *out, const Math::Vector4f *v, float s)
{
    return Scale3(out, v, 1.f / s);
}
int CVirtualMachineCmdImplementer::GetWaitUntilDelay() { return 500; }
int CVirtualMachineCmdImplementer::GetWaitUntilTimeout() { return 30000; }

void ProfileLoadTag(int) noexcept {} // Optional desktop profiler annotation.
unsigned long long Clock::Microseconds()
{
#ifdef __vita__
    return sceKernelGetProcessTimeWide();
#else
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}
