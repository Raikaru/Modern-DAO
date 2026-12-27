#pragma once
#include "Port/Files.h"
#include <cstdio>
#include <windows.h>
#include <cwchar>
#include <new>

namespace dao { namespace port { namespace files {
inline std::FILE *openStream(const wchar_t *name, Mode mode)
{
    if (!name || !*name)
        return nullptr;
    std::FILE *stream = nullptr;
    return ::_wfopen_s(&stream, name, mode == Mode::Read ? L"rb" : L"wb") ? nullptr : stream;
}

using ByteCount = DWORD;

// Keep the existing field order for the Windows build. A non-null hEvent in
// the active OVERLAPPED marks a submitted watch that must be retired.
struct Storage
{
    HANDLE handle = INVALID_HANDLE_VALUE;
    OVERLAPPED ov[2]{};
    HANDLE events[2] = {INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE};
    void *bufs[2]{};
    unsigned bufferSize = 0;
    int index = 0;

    bool isOpen() const { return handle != INVALID_HANDLE_VALUE; }

    void openFile(const wchar_t *path, Open request)
    {
        if (!path || !*path)
            return;
        if (request.access == watchAccess)
        {
            handle = ::CreateFileW(path, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (!isOpen())
                return;
            for (int i = 0; i < 2; ++i)
            {
                auto event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
                if (!event)
                {
                    closeFile();
                    return;
                }
                events[i] = event;
            }
            return;
        }
        DWORD share = FILE_SHARE_READ;
        DWORD flags = FILE_ATTRIBUTE_NORMAL;
        if (request.access == readAccess)
        {
            if (request.hint == 0)
                flags |= FILE_FLAG_SEQUENTIAL_SCAN;
            else if (request.hint == 1)
                flags |= FILE_FLAG_RANDOM_ACCESS;
        }
        else
            share |= FILE_SHARE_WRITE;
        handle = ::CreateFileW(path, request.access, share, nullptr, request.disposition, flags, nullptr);
    }

    std::uint32_t seekFile(unsigned char origin, std::int64_t delta)
    {
        LARGE_INTEGER distance{}, position{};
        distance.QuadPart = delta;
        if (!isOpen() || !::SetFilePointerEx(handle, distance, &position, origin))
            return invalidPosition;
        return position.LowPart;
    }
    std::uint32_t fileSize() const
    {
        LARGE_INTEGER size{};
        return isOpen() && ::GetFileSizeEx(handle, &size) ? size.LowPart : invalidPosition;
    }
    int truncateFile() { return isOpen() ? int(::SetEndOfFile(handle)) : -1; }
    bool flushFile() { return isOpen() && ::FlushFileBuffers(handle) != FALSE; }
    ByteCount readBytes(void *data, std::uint32_t count)
    {
        DWORD read = 0;
        if (isOpen() && count)
            ::ReadFile(handle, data, count, &read, nullptr);
        return read;
    }
    ByteCount writeBytes(const void *data, std::uint32_t count)
    {
        DWORD written = 0;
        if (isOpen() && count)
            ::WriteFile(handle, data, count, &written, nullptr);
        return written;
    }

    bool startWatch(unsigned capacity)
    {
        if (!isOpen() || events[index] == INVALID_HANDLE_VALUE || ov[index].hEvent)
            return false;
        if (!bufferSize)
            bufferSize = capacity;
        if (!bufferSize)
            return false;
        for (auto &buffer : bufs)
            if (!buffer)
                buffer = ::operator new(bufferSize);
        const DWORD changes = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                              FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
        ::ResetEvent(events[index]);
        ov[index] = {};
        ov[index].hEvent = events[index];
        if (::ReadDirectoryChangesW(handle, bufs[index], bufferSize, FALSE, changes,
                                    nullptr, &ov[index], nullptr))
            return true;
        ov[index].hEvent = nullptr;
        return false;
    }

    void *pollWatch(unsigned *size)
    {
        const int done = index;
        if (!size || !ov[done].hEvent || events[done] == INVALID_HANDLE_VALUE ||
            ::WaitForSingleObject(events[done], 0) != WAIT_OBJECT_0)
            return nullptr;
        DWORD transferred = 0;
        const bool received = ::GetOverlappedResult(handle, &ov[done], &transferred, FALSE) != FALSE;
        ov[done].hEvent = nullptr;
        ::ResetEvent(events[done]);
        index = 1 - done;
        if (!startWatch(bufferSize) || !received)
            return nullptr;
        *size = transferred;
        return bufs[done];
    }

    void stopWatch()
    {
        if (isOpen() && ov[index].hEvent)
        {
            // Retire pending writes before closing the events or freeing the buffers.
#if defined(_WIN32_WINNT) && _WIN32_WINNT >= 0x0600
            ::CancelIoEx(handle, &ov[index]);
#else
            using Cancel = BOOL (WINAPI *)(HANDLE, LPOVERLAPPED);
            const auto kernel = ::GetModuleHandleW(L"kernel32.dll");
            auto cancel = kernel ? reinterpret_cast<Cancel>(::GetProcAddress(kernel, "CancelIoEx")) : nullptr;
            if (cancel)
                cancel(handle, &ov[index]);
            else
                ::CancelIo(handle); // Legacy same-thread fallback on pre-Vista hosts.
#endif
            DWORD transferred = 0;
            ::GetOverlappedResult(handle, &ov[index], &transferred, TRUE);
            ov[index].hEvent = nullptr;
        }
        for (auto &event : events)
        {
            if (event != INVALID_HANDLE_VALUE)
                ::CloseHandle(event);
            event = INVALID_HANDLE_VALUE;
        }
    }
    void closeFile()
    {
        stopWatch();
        if (isOpen())
        {
            flushFile();
            ::CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
        for (auto &buffer : bufs)
        {
            ::operator delete(buffer);
            buffer = nullptr;
        }
        bufferSize = 0;
    }
};

inline bool setWorkingDirectory(const wchar_t *name)
{
    return name && *name && ::SetCurrentDirectoryW(name) != FALSE;
}

inline bool removeFile(const wchar_t *name) { return ::DeleteFileW(name) != FALSE; }
inline bool removeFolder(const wchar_t *name) { return ::RemoveDirectoryW(name) != FALSE; }
inline bool copyFile(const wchar_t *source, const wchar_t *target, bool exclusive)
{
    return ::CopyFileW(source, target, exclusive) != FALSE;
}
inline bool createFolder(const wchar_t *path)
{
    return ::CreateDirectoryW(path, nullptr) || ::GetLastError() == ERROR_ALREADY_EXISTS;
}

template <class Visit>
bool find(const wchar_t *search, Visit visit)
{
    WIN32_FIND_DATAW info{};
    struct Search
    {
        HANDLE handle;
        ~Search()
        {
            if (handle != INVALID_HANDLE_VALUE)
                ::FindClose(handle);
        }
    } cursor{::FindFirstFileW(search, &info)};
    if (cursor.handle == INVALID_HANDLE_VALUE)
        return false;
    do
    {
        if (std::wcscmp(info.cFileName, L".") && std::wcscmp(info.cFileName, L".."))
        {
            const auto &time = info.ftLastWriteTime;
            const auto ticks = (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
            visit(Entry{info.cFileName, (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
                        static_cast<std::uint32_t>(info.nFileSizeLow),
                        (ticks - 116444736000000000ULL) / 10000000});
        }
    } while (::FindNextFileW(cursor.handle, &info));
    return ::GetLastError() == ERROR_NO_MORE_FILES;
}
}}} // namespace dao::port::files
