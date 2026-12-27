#pragma once

#include "Port/FileProvider.h"
#ifdef CreateDirectory
#undef CreateDirectory
#endif

namespace ECBase
{
class ECString;
}

namespace ECFileAccess
{
class FileAccess : public ::dao::port::files::Storage
{
  public:
    virtual ~FileAccess(); // slot 0, 0x004C8E10
    unsigned int Tell();
    unsigned long Seek(unsigned char origin, long distance, long distanceHigh);
    unsigned int Size();
    int Truncate();
    ::dao::port::files::ByteCount Read(void *buf, unsigned int size, unsigned int count);
    unsigned int Write(const void *buffer, unsigned int elementSize, unsigned int count);
    bool WriteUtf16Bom();
    bool Flush();
    bool BeginDirectoryWatch(unsigned int bufferSize);
    void *PollDirectoryChanges(unsigned int *sizeInOut);
    void EndDirectoryWatch();
    FileAccess(const ECBase::ECString &path, unsigned int access, unsigned int disposition,
               int accessHint); // 0x004C9170
    unsigned int WriteWString(const ECBase::ECString &s,
                              unsigned int count); // 0x004C9300
};
} // namespace ECFileAccess
