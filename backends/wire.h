#pragma once
// Private, bounded request/response streams for child processes of this game.
// Both ends are Windows builds. No ABI-dependent objects or addresses go over
// the wire. A second pair of pipes is optional for asynchronous SDK callbacks.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <stdexcept>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <type_traits>
#include <cstdio>

namespace wire
{
using Byte = unsigned char;
using Word = std::uint32_t;
using Bytes = std::vector<Byte>;
constexpr Word Limit = 64u * 1024 * 1024;
constexpr Word MaxString = 1024 * 1024;
constexpr Word Failure = 0xffffffff;
constexpr Word Magic = 0x44414f03;

inline void Check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

inline Word Count(size_t n, Word bound = Limit)
{
    Check(n <= bound, "Data exceeds protocol limit");
    return Word(n);
}

struct Data
{
    Bytes bytes;
    size_t offset = 0;
    size_t Left() const { return bytes.size() - offset; }
    void End() const { Check(!Left(), "Unexpected packet suffix"); }
    const Byte *Take(size_t n)
    {
        Check(n <= Left(), "Incomplete packet");
        offset += n;
        return n ? bytes.data() + offset - n : nullptr;
    }
    void Read(void *dst, size_t n)
    {
        if (n) {
            Check(dst != nullptr, "Missing output buffer");
            std::memcpy(dst, Take(n), n);
        }
    }
    void Put(const void *p, size_t n)
    {
        if (!n) return;
        Check(p && n <= Limit - bytes.size(), "Bad buffer size");
        auto *src = static_cast<const Byte *>(p);
        bytes.insert(bytes.end(), src, src + n);
    }
    template<class T> void Store(const T &value)
    {
        static_assert(!std::is_pointer_v<T> && std::is_trivially_copyable_v<T>);
        Put(&value, sizeof(T));
    }
    template<class T> T Get()
    {
        static_assert(!std::is_pointer_v<T> && std::is_trivially_copyable_v<T>);
        T result;
        Read(&result, sizeof(T));
        return result;
    }
    void U(Word n) { Store(n); }
    Word U() { return Get<Word>(); }
    Word Size(Word bound = Limit) { return Count(U(), bound); }
    void I(int v) { Store(v); }
    int I() { return Get<int>(); }
    void F(float v) { Store(v); }
    float F() { return Get<float>(); }
    void Flag(bool ok) { U(ok ? 1u : 0u); }
    bool Flag() { return Size(1) != 0; }
    void Text(const char *s)
    {
        Word n = s ? Count(strnlen(s, MaxString + 1), MaxString) : 0;
        U(n);
        Put(s, n);
    }
    std::string Text()
    {
        size_t n = Size(MaxString);
        return n ? std::string(reinterpret_cast<const char *>(Take(n)), n) : std::string();
    }
    void Blob(const void *p, size_t n) { U(Count(n)); Put(p, n); }
    Bytes Blob()
    {
        auto size = Size();
        auto p = Take(size);
        return size ? Bytes(p, p + size) : Bytes{};
    }
};

struct Packet : Data
{
    Word op;
    Word id;
    explicit Packet(Word action = 0, Word object = 0) : op(action), id(object) {}
};

class Handle
{
    HANDLE h = nullptr;
public:
    Handle() = default;
    ~Handle() { Reset(); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    Handle(Handle &&v) noexcept : h(v.h) { v.h = nullptr; }
    Handle &operator=(Handle &&v) noexcept
    {
        if (&v != this) { Reset(v.h); v.h = nullptr; }
        return *this;
    }
    void Reset(HANDLE newHandle = nullptr)
    {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = newHandle;
    }
    HANDLE Get() const { return h; }
    HANDLE *Out() { Reset(); return &h; }
};

struct Stream
{
    HANDLE input, output;
    static Stream Standard() { return {GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE)}; }
    void Write(const void *p, Word n) const
    {
        auto *cursor = static_cast<const Byte *>(p);
        while (n) {
            DWORD part = 0;
            Check(WriteFile(output, cursor, n, &part, nullptr) && part, "Worker pipe write failed");
            cursor += part;
            n -= part;
        }
    }
    bool Read(void *p, Word n, bool allowEnd = false) const
    {
        auto *cursor = static_cast<Byte *>(p);
        while (n) {
            DWORD part = 0;
            if (!ReadFile(input, cursor, n, &part, nullptr) || !part) {
                if (allowEnd && cursor == p) return false;
                throw std::runtime_error("Worker pipe read failed");
            }
            cursor += part;
            n -= part;
        }
        return true;
    }
    void Send(const Packet &p) const
    {
        Word head[4] = {Magic, p.op, p.id, Count(p.bytes.size())};
        Write(head, sizeof(head));
        Write(p.bytes.data(), head[3]);
    }
    bool Receive(Packet &p) const
    {
        Word head[4];
        if (!Read(head, sizeof(head), true)) return false;
        Check(head[0] == Magic, "Mismatched worker protocol");
        p.op = head[1];
        p.id = head[2];
        p.offset = 0;
        p.bytes.resize(Count(head[3]));
        return Read(p.bytes.data(), head[3]);
    }
    Packet Call(const Packet &p) const
    {
        Packet result;
        Send(p);
        Check(Receive(result), "Worker disconnected. Check the installed x86 DLLs.");
        if (result.op == Failure) throw std::runtime_error(result.Text());
        Check(result.op == p.op && result.id == p.id, "Unexpected worker response");
        return result;
    }
    template<class F> void Serve(F dispatch) const
    {
        Packet in;
        while (Receive(in)) {
            Packet out(in.op, in.id);
            try {
                dispatch(in, out);
                in.End();
            } catch (const std::exception &e) {
                out = Packet(Failure, in.id);
                out.Text(e.what());
            }
            Send(out);
        }
    }
};

#ifdef _WIN64
struct Pair
{
    Handle read, write;
    Stream Port() const { return {read.Get(), write.Get()}; }
};
class Child
{
    Handle process;
    Pair primary, reverse;

    struct Attributes
    {
        std::vector<Byte> storage;
        PPROC_THREAD_ATTRIBUTE_LIST list;
        Attributes()
        {
            SIZE_T size = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
            Check(size != 0, "Cannot size worker attributes");
            storage.resize(size);
            list = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
            Check(InitializeProcThreadAttributeList(list, 1, 0, &size) != FALSE,
                  "Cannot initialize worker attributes");
        }
        ~Attributes() { DeleteProcThreadAttributeList(list); }
    };
public:
    explicit Child(const wchar_t *name, bool callbacks = false, HANDLE mapping = nullptr)
    {
        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        auto pipe = [&](Pair &parent, Pair &child) {
            Check(CreatePipe(child.read.Out(), parent.write.Out(), &sa, 65536) &&
                  SetHandleInformation(parent.write.Get(), HANDLE_FLAG_INHERIT, 0) &&
                  CreatePipe(parent.read.Out(), child.write.Out(), &sa, 65536) &&
                  SetHandleInformation(parent.read.Get(), HANDLE_FLAG_INHERIT, 0), "Cannot create pipes");
        };
        Pair client, listener;
        pipe(primary, client);
        Handle errors;
        errors.Reset(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        Check(errors.Get() != INVALID_HANDLE_VALUE, "Cannot create error stream");
        std::vector<HANDLE> inherited{client.read.Get(), client.write.Get(), errors.Get()};
        wchar_t exe[32768];
        DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
        Check(n && n < std::size(exe), "Application directory unavailable");
        std::wstring path(exe, n);
        auto split = path.find_last_of(L"\\/");
        Check(split != std::wstring::npos, "No application directory");
        path.resize(split + 1);
        path += name;
        std::wstring cmd = L"\"" + path + L"\" --stdio";
        if (callbacks) {
            pipe(reverse, listener);
            for (HANDLE h : {listener.read.Get(), listener.write.Get()}) {
                auto value = reinterpret_cast<UINT_PTR>(h);
                Check(value <= UINT32_MAX, "Unexpected Windows pipe handle");
                inherited.push_back(h);
                cmd += L" " + std::to_wstring(value);
            }
        }
        if (mapping) {
            auto value = reinterpret_cast<UINT_PTR>(mapping);
            Check(value <= UINT32_MAX, "Unexpected file mapping handle");
            inherited.push_back(mapping);
            cmd += L" " + std::to_wstring(value);
        }
        auto cwd = path.substr(0, split + 1);
        Attributes attr;
        Check(UpdateProcThreadAttribute(attr.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                inherited.data(), sizeof(HANDLE) * inherited.size(), nullptr, nullptr) != FALSE,
              "Cannot restrict inherited handles");
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = client.read.Get();
        si.StartupInfo.hStdOutput = client.write.Get();
        si.StartupInfo.hStdError = errors.Get();
        si.lpAttributeList = attr.list;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                            EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                            nullptr, cwd.c_str(), &si.StartupInfo, &pi)) {
            throw std::runtime_error("Cannot start x86 middleware worker, Windows error " +
                                     std::to_string(GetLastError()));
        }
        process.Reset(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    Child(const Child &) = delete;
    Child &operator=(const Child &) = delete;
    Stream Pipe() const { return primary.Port(); }
    Pair TakeCallbacks() { return std::move(reverse); }
    void Close() { primary.write.Reset(); primary.read.Reset(); }
    bool Wait(DWORD ms) const { return WaitForSingleObject(process.Get(), ms) == WAIT_OBJECT_0; }
};
#endif
} // namespace wire
