#include "PCH/ResourcesPCH.h"
#if defined(DAO_LINUX_ENGINE)
#include "Port/Utf16.h"
#endif
// The original translation unit of the object 0x004C89D0..0x004C9E30 (tools/tu_map.py), functions in exe order
// (tools/tu_restore.py).

#include "ECFileAccess/FileAccess.h"
#include "ECBase/ECString.h"
#include "Clock.h"
#include "EngineServices.h"
#include "ECFileAccess/Directory.h"
#include <new>
#include <wchar.h>
#undef RemoveDirectory
#undef DeleteFile
#undef CopyFile

extern EngineServices *g_services;

unsigned __int64 g_FileReadBytes;

unsigned __int64 g_FileReadMicroseconds;

unsigned __int64 g_FileWriteBytes;

unsigned __int64 g_FileWriteMicroseconds;

// FUNCTION: 0x004C89D0
unsigned int ECFileAccess::FileAccess::Tell()
{
    return seekFile(::dao::port::files::current, 0);
}

// FUNCTION: 0x004C89F0
unsigned long ECFileAccess::FileAccess::Seek(unsigned char origin, long distance, long distanceHigh)
{
    return seekFile(origin, ::dao::port::files::offset(distance, distanceHigh));
}

// FUNCTION: 0x004C8A30
unsigned int ECFileAccess::FileAccess::Size()
{
    return fileSize();
}

// FUNCTION: 0x004C8A50
int ECFileAccess::FileAccess::Truncate()
{
    return truncateFile();
}

// FUNCTION: 0x004C8A70
::dao::port::files::ByteCount ECFileAccess::FileAccess::Read(void *buf, unsigned int size, unsigned int count)
{
    if (!isOpen())
        return 0;
    const auto start = g_services ? Clock::Microseconds() : 0;
    const auto read = readBytes(buf, ::dao::port::files::bytes(size, count));
    if (start)
        g_FileReadMicroseconds += Clock::Microseconds() - start;
    g_FileReadBytes += read;
    return read;
}

// FUNCTION: 0x004C8AF0
unsigned int ECFileAccess::FileAccess::Write(const void *buffer, unsigned int elementSize, unsigned int count)
{
    if (!isOpen())
        return 0;
    const auto start = g_services ? Clock::Microseconds() : 0;
    const auto written = writeBytes(buffer, ::dao::port::files::bytes(elementSize, count));
    if (start)
        g_FileWriteMicroseconds += Clock::Microseconds() - start;
    g_FileWriteBytes += written;
    return written;
}

// FUNCTION: 0x004C8B70
bool ECFileAccess::FileAccess::WriteUtf16Bom()
{
    const unsigned char mark[] = {0xff, 0xfe};
    return isOpen() && Tell() == 0 && Write(mark, 1, sizeof(mark)) == sizeof(mark);
}

// FUNCTION: 0x004C8BB0
bool ECFileAccess::FileAccess::Flush()
{
    return flushFile();
}

// FUNCTION: 0x004C8BD0
bool ECFileAccess::FileAccess::BeginDirectoryWatch(unsigned int bufferSize)
{
    return startWatch(bufferSize);
}

// From
// src/Resources/0x004C8C40_ECFileAccess_FileAccess_PollDirectoryChanges.cpp
// FUNCTION: 0x004C8C40
void *ECFileAccess::FileAccess::PollDirectoryChanges(unsigned int *sizeInOut)
{
    return pollWatch(sizeInOut);
}

// FUNCTION: 0x004C8CC0
void ECFileAccess::FileAccess::EndDirectoryWatch()
{
    stopWatch();
}

// FUNCTION: 0x004C8D40 std::_Construct<ECFileAccess::DirectoryEntry,ECFileAccess::DirectoryEntry>

// FUNCTION: 0x004C8DC0
ECFileAccess::FileAccess::~FileAccess()
{
    closeFile();
}

// FUNCTION: 0x004C8E10 ECFileAccess::FileAccess::`scalar deleting destructor'

// FUNCTION: 0x004C8E30
bool ECFileAccess::DirectoryEntry::operator<(const DirectoryEntry &other) const
{
    unsigned a = other.name.size();
    unsigned b = name.size();
    unsigned maxCount = b > a ? b : a;
    const wchar_t *s2 = other.name.c_str();
    const wchar_t *s1 = name.c_str();
    int r = _wcsnicmp(s1, s2, maxCount);
    if (r != 0)
    {
        return r < 0;
    }
    if (fileSize != other.fileSize)
    {
        return fileSize < other.fileSize;
    }
    return lastWriteTime < other.lastWriteTime;
}

// FUNCTION: 0x004C8EC0 std::list<ECFileAccess::DirectoryEntry>::_Buynode

namespace ECFileAccess
{
// FUNCTION: 0x004C8F60
bool DeleteFile(const ECBase::ECString &path)
{
    return ::dao::port::files::removeFile(path.c_str());
}

// FUNCTION: 0x004C8F90
bool RemoveDirectory(const ECBase::ECString *path)
{
    return ::dao::port::files::removeFolder(path->c_str());
}

// FUNCTION: 0x004C8FC0
bool CopyFile(const ECBase::ECString &source, const ECBase::ECString &destination, bool failIfExists)
{
    return ::dao::port::files::copyFile(source.c_str(), destination.c_str(), failIfExists);
}

// FUNCTION: 0x004C9010
bool __cdecl CreateDirectory(const ECBase::ECString &path, bool recursive)
{
    if (path == L".\\")
    {
        return false;
    }
    bool success = true;
    if (!recursive)
    {
        success = ::dao::port::files::createFolder(path.c_str());
    }
    else
    {
        int idx = path.Find(L"\\", 0);
        if (idx == -1)
        {
            success = CreateDirectory(path, false);
        }
        else
        {
            if (idx == 0)
            {
                idx = path.Find(L"\\", 2);
            }
            while (idx != -1)
            {
                idx = path.Find(L"\\", idx + 1);
                success = CreateDirectory(path.CheckedSubstring(0, idx), false);
            }
        }
    }
    return success;
}
} // namespace ECFileAccess

// FUNCTION: 0x004C9170
ECFileAccess::FileAccess::FileAccess(const ECBase::ECString &path, unsigned int access, unsigned int disposition,
                                     int accessHint)
{
    const ::dao::port::files::Open request{access, disposition, accessHint};
    if (request.writing())
    {
        const auto pos = path.rfind(L"\\");
        if (pos < path.size())
            ECFileAccess::CreateDirectory(path.CheckedSubstring(0, pos + 1), true);
    }
    openFile(path.c_str(), request);
}

// FUNCTION: 0x004C9300
unsigned int ECFileAccess::FileAccess::WriteWString(const ECBase::ECString &s, unsigned int count)
{
#if defined(DAO_LINUX_ENGINE)
    const auto encoded = dao::port::text::toUtf16(s.c_str(), std::min(count, unsigned(s.size())));
    return Write(encoded.data(), sizeof(char16_t), unsigned(encoded.size())) / sizeof(char16_t);
#else
    return Write(s.c_str(), sizeof(wchar_t), count) / sizeof(wchar_t);
#endif
}

// FUNCTION: 0x004C9390 std::list<ECFileAccess::DirectoryEntry>::_Splice

// FUNCTION: 0x004C93E0 std::list<ECFileAccess::DirectoryEntry>::push_back

// FUNCTION: 0x004C9420 std::list<ECFileAccess::DirectoryEntry>::merge

// FUNCTION: 0x004C9550 std::list<ECFileAccess::DirectoryEntry>::sort

namespace ECFileAccess
{
// FUNCTION: 0x004C97C0
bool FindFiles(const ECBase::ECString &path, const ECBase::ECString &pattern, ECBase::ECList<DirectoryEntry> &files,
               bool sort)
{
    ECBase::ECString search(path);
    DirectoryEntry entry;
    const unsigned int length = search.size();
    const unsigned int last = length - 1;
    // For an empty path the unsigned index wraps, so use the terminator.
    const wchar_t &suffix = last <= length ? search.c_str()[last] : search.c_str()[length];
    if (suffix != L'\\')
    {
        search.append(1, L'\\');
    }
    search.append(pattern);

    bool found = false;
    const bool result = ::dao::port::files::find(search.c_str(), [&](const ::dao::port::files::Entry &item) {
        found = true;
        entry.name.Assign(item.name);
        entry.fileSize = item.size;
        entry.lastWriteTime = item.modified;
        entry.isDirectory = item.directory;
        files.push_back(entry);
    });
    if (sort && (result || found))
        files.sort();
    return result;
}

// FUNCTION: 0x004C9A90
bool FindAllFiles(const ECBase::ECString *path, ECBase::ECList<DirectoryEntry> *files, bool sort)
{
    return FindFiles(*path, ECBase::ECString(L"*"), *files, sort);
}

// FUNCTION: 0x004C9B10
bool __cdecl DeleteTree(const ECBase::ECString &path, bool deleteFiles, bool removeRoot, bool deleteChildFiles,
                        bool removeSubdirectories)
{
    ECBase::ECString unused;
    bool ok = true;
    ECBase::ECList<DirectoryEntry> list((DirectoryEntry()));
    ECBase::ECList<DirectoryEntry>::Cursor it;
    DirectoryEntry entry;
    ECBase::ECString dir(path);
    if (dir.Right(1) != L"\\")
        dir.append(L"\\");
    FindAllFiles(&dir, &list, false);
    entry = *list.GetFirst(&it);
    while (it.second == true && ok == true)
    {
        if (entry.isDirectory == 1)
        {
            if (deleteChildFiles || removeSubdirectories)
                ok = DeleteTree(dir + entry.name, deleteChildFiles, removeSubdirectories, deleteChildFiles,
                                removeSubdirectories);
        }
        else if (deleteFiles)
        {
            ok = DeleteFile(dir + entry.name);
        }
        entry = *list.GetNext(&it);
    }
    if (removeRoot && ok == true)
        ok = RemoveDirectory(&dir);
    return ok;
}
} // namespace ECFileAccess

// File access modes, open dispositions, seek origins and resource read priorities (0x00AF0440..0x00AF046C, immediately
// before ECFileAccess::FileAccess::vftable at 0x00AF0474).
extern const unsigned int kFileAccessWrite = ::dao::port::files::writeAccess;
extern const unsigned int kFileAccessRead = ::dao::port::files::readAccess;
extern const unsigned int kFileAccessReadWrite = ::dao::port::files::readAccess | ::dao::port::files::writeAccess;
extern const unsigned int kFileAccessListDirectory = ::dao::port::files::watchAccess;
extern const unsigned int kFileCreateNew = ::dao::port::files::createNew;
extern const int kFileCreateAlways = ::dao::port::files::createAlways;
extern const unsigned int kFileOpenExisting = ::dao::port::files::openExisting;
extern const unsigned int kFileOpenAlways = ::dao::port::files::openAlways;
extern const unsigned char kFileSeekBegin = ::dao::port::files::begin;
extern const unsigned char kFileSeekCurrent = ::dao::port::files::current;
extern const unsigned char kFileSeekEnd = ::dao::port::files::end;
// The read request's task queue priority (Resources::Find / FindNoWait -> ResMan::FindResource -> Resource::StartLoad
// -> RequestRead -> ReadRequestTask::queuePriority); the task queues run the highest key first (std::greater).
extern const int kReadPriorityLow = 1;
extern const unsigned int kReadPriorityMedium = 2U;
extern const unsigned int kReadPriorityHigh = 3U;
