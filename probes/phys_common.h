#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>
#include <stdexcept>
#include <memory>
#include <string>
#include <NxPhysics.h>
#include <NxStream.h>
#include <NxCooking.h>
#include <NxControllerManager.h>
#include <NxCapsuleController.h>
#include <PhysXLoader.h>

namespace physics_test {
inline void check(bool ok, const char *what)
{
    if (!ok) throw std::runtime_error(what);
}
struct Diagnostics : NxUserOutputStream
{
    unsigned messages = 0;
    void reportError(NxErrorCode code, const char *message, const char *, int) override
    {
        if (messages++ < 20) std::fprintf(stderr, "PhysX %d %s\n", int(code), message);
    }
    NxAssertResponse reportAssertViolation(const char *message, const char *, int) override
    {
        std::fprintf(stderr, "PhysX assertion %s\n", message);
        std::abort();
    }
    void print(const char *message) override { std::fprintf(stderr, "%s\n", message); }
};
struct Engine
{
    Diagnostics diagnostics;
    NxPhysicsSDK *sdk = nullptr;
    bool cooking = false;
    Engine()
    {
        NxPhysicsSDKDesc desc;
        desc.flags = 1; // CPU path used by the game.
        NxSDKCreateError error;
        sdk = NxCreatePhysicsSDK(NX_PHYSICS_SDK_VERSION, nullptr, &diagnostics, desc, &error);
        if (!sdk) std::fprintf(stderr, "NxCreatePhysicsSDK error %d\n", int(error));
        check(sdk != nullptr, "SDK startup");
        sdk->setParameter(NX_SKIN_WIDTH, 0.05f);
        check(NxGetFoundationSDK() && NxGetCookingLib(NX_PHYSICS_SDK_VERSION), "SDK components");
        cooking = NxInitCooking(nullptr, &diagnostics);
        check(cooking, "cooking init");
        std::printf("SDK %d, pointer %zu bytes, scene descriptor %zu bytes\n",
                    NX_SDK_VERSION_NUMBER, sizeof(void*), sizeof(NxSceneDesc));
    }
    ~Engine()
    {
        if (cooking) NxCloseCooking();
        if (sdk) sdk->release();
    }
};

class Stream : public NxStream
{
    template<class T> T read() const { T v; readBuffer(&v, sizeof(v)); return v; }
public:
    std::vector<unsigned char> data;
    mutable size_t pos = 0;
    NxU8 readByte() const override { return read<NxU8>(); }
    NxU16 readWord() const override { return read<NxU16>(); }
    NxU32 readDword() const override { return read<NxU32>(); }
    NxF32 readFloat() const override { return read<NxF32>(); }
    NxF64 readDouble() const override { return read<NxF64>(); }
    void readBuffer(void *dst, NxU32 n) const override
    {
        if (n > data.size() - pos) {
            std::fprintf(stderr, "Short stream at %zu of %zu, requested %u\n", pos, data.size(), n);
            std::abort();
        }
        if (n) std::memcpy(dst, data.data() + pos, n);
        pos += n;
    }
    NxStream &storeByte(NxU8 x) override { return storeBuffer(&x, sizeof(x)); }
    NxStream &storeWord(NxU16 x) override { return storeBuffer(&x, sizeof(x)); }
    NxStream &storeDword(NxU32 x) override { return storeBuffer(&x, sizeof(x)); }
    NxStream &storeFloat(NxF32 x) override { return storeBuffer(&x, sizeof(x)); }
    NxStream &storeDouble(NxF64 x) override { return storeBuffer(&x, sizeof(x)); }
    NxStream &storeBuffer(const void *p, NxU32 n) override
    {
        const auto *b = static_cast<const unsigned char *>(p);
        if (n) data.insert(data.end(), b, b + n);
        return *this;
    }
};

struct Geometry
{
    unsigned vertices = 0, triangles = 0;
    uint64_t points = 14695981039346656037ull, topology = 14695981039346656037ull;

    static void add(uint64_t &tag, unsigned word)
    {
        for (int i=0; i<4; ++i) {
            tag = (tag ^ (word & 255u)) * 1099511628211ull;
            word >>= 8;
        }
    }

    template<class Descriptor>
    void verify(const Descriptor &d, bool small)
    {
        vertices = d.numVertices;
        triangles = d.numTriangles;
        check(vertices && triangles && d.points && d.triangles, "mesh buffers");
        const unsigned stride = small ? 2 : 4;
        check(d.pointStrideBytes >= 12 && d.triangleStrideBytes >= 3*stride, "invalid stride");
        for (unsigned i = 0; i < vertices; ++i) {
            auto *v = static_cast<const unsigned char *>(d.points) + i*d.pointStrideBytes;
            for (unsigned j = 0; j < 3; ++j) {
                float x;
                unsigned bits;
                std::memcpy(&x, v + j*4, 4);
                check(std::isfinite(x), "non-finite vertex");
                std::memcpy(&bits, &x, 4);
                add(points, bits);
            }
        }
        for (unsigned i = 0; i < triangles; ++i) {
            auto *t = static_cast<const unsigned char *>(d.triangles) + i*d.triangleStrideBytes;
            for (unsigned j = 0; j < 3; ++j) {
                unsigned index = 0;
                std::memcpy(&index, t + j*stride, stride);
                check(index < vertices, "triangle refers to a missing vertex");
                add(topology, index);
            }
        }
    }
};
} // namespace physics_test
