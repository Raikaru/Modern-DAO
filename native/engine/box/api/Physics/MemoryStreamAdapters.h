#pragma once
#include "Graphics/IMemoryFootprint.h"
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace Physics {

// The game embeds collision data as length-delimited byte strings. The
// portable reader needs only a borrowed view for the duration of a conversion.
struct MemoryReadStream {
    const unsigned char *data;
    unsigned length;
    MemoryReadStream(const unsigned char *p, unsigned size) : data(p), length(size) {}
};

class MemoryWriteStream : public Graphics::IMemoryFootprint {
    std::vector<unsigned char> bytes;

  public:
    const unsigned char *buffer = nullptr;
    unsigned length = 0;

    void storeBuffer(const void *src, unsigned count) {
        if (!count)
            return;
        if (!src || count > UINT32_MAX - length)
            throw std::length_error("Invalid collision buffer length");
        auto *p = static_cast<const unsigned char *>(src);
        bytes.insert(bytes.end(), p, p + count);
        buffer = bytes.data();
        length = static_cast<unsigned>(bytes.size());
    }
    void storeByte(unsigned char v) { storeBuffer(&v, sizeof(v)); }
    void storeWord(unsigned short v) { storeBuffer(&v, sizeof(v)); }
    void storeDword(unsigned v) { storeBuffer(&v, sizeof(v)); }
    void storeFloat(float v) { storeBuffer(&v, sizeof(v)); }
    void storeDouble(double v) { storeBuffer(&v, sizeof(v)); }
    MemoryWriteStream *Clone() const {
        auto *copy = new MemoryWriteStream;
        copy->storeBuffer(buffer, length);
        return copy;
    }
    void GetMemoryFootprint(int *size, int *other) override {
        *size = sizeof(*this);
        *other = static_cast<int>(bytes.capacity());
    }
};
} // namespace Physics
