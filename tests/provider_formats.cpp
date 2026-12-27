// SDK-independent format and metadata tests. This file contains synthetic
// data only. Build with C++17 and the project's source/include directory.
#include "Physics/StaticPhysicsStream.h"
#include <cstdio>
#include <stdexcept>

namespace F = Physics::StaticStream;
using F::Byte;
using F::Word;
using Bytes = std::vector<Byte>;

static void expect(bool success, const char *context)
{
    if (!success) throw std::runtime_error(context);
}

// Minimal static v103 scene with one box, one actor and no triangle meshes.
struct Scene
{
    Bytes bytes;
    void word(Word v)
    {
        bytes.resize(bytes.size() + 4);
        F::Write(bytes.data() + bytes.size() - 4, v);
    }
    void zeros(size_t n) { bytes.resize(bytes.size() + n); }
    size_t open(Word type)
    {
        size_t offset = bytes.size();
        word(0x00abcdef);
        word(type);
        word(0);
        word(0x01234567);
        return offset;
    }
    void close(size_t start) { F::Write(bytes.data() + start + 8, Word(bytes.size() - start)); }
    void mask()
    {
        auto node = open(17);
        zeros(16);
        close(node);
    }
    explicit Scene(Word version)
    {
        const bool old = version == 272;
        const char header[] = "NXUSTREAM";
        bytes.assign(header, header + sizeof(header));
        zeros(1);
        word(version);
        word(103);
        auto root = open(0);
        auto objects = open(old ? 99 : 106);
        zeros(8);
        word(version);
        word(103);
        auto settings = open(old ? 98 : 105);
        zeros(12);
        close(settings);
        auto scene = open(old ? 95 : 102);
        zeros(36);
        mask();
        mask();
        zeros(48);
        auto limits = open(19);
        zeros(20);
        close(limits);
        if (old) {
            zeros(64);
        } else {
            zeros(52);
            word(2);
            zeros(16);
            word(100);
            zeros(12);
            word(32);
        }
        auto actor = open(old ? 41 : 42);
        zeros(4);
        word(3);
        bytes.insert(bytes.end(), {'0', ',', '0', 0});
        zeros(86);
        auto box = open(old ? 32 : 33);
        zeros(12);
        auto shape = open(old ? 31 : 32);
        zeros(96);
        mask();
        if (!old) word(0);
        close(shape);
        close(box);
        zeros(old ? 2 : 8);
        close(actor);
        close(scene);
        close(objects);
        close(root);
        close(open(old ? 101 : 108));
    }
};

struct Actor { int objectId; void *owner; int roomId, soundMaterial; };
struct Shape { void *owner; float volume; unsigned char allowEmitterSpawn; };
struct ShapeObject
{
    Shape *userData = nullptr;
    int group = 0;
    void setGroup(int n) { group = n; }
};
struct Instance
{
    Actor *userData = nullptr;
    ShapeObject shape;
    ShapeObject *shapes[1] = {&shape};
    unsigned getNbShapes() const { return 1; }
    ShapeObject **getShapes() { return shapes; }
};

static void binding()
{
    Actor a{};
    Shape s{};
    for (const char *bad : {"", "0", "1,0", "0,1", "-2,0", "0,", ",0", "0,0,", "0,0,0",
                            "0, 0", "2147483648,0", "0,4294967297", "-10,0", "-1,-", "0,0tail"}) {
        Instance obj;
        Word actors = 0, shapes = 0;
        F::Bindings b{1, 1};
        expect(!b.Attach(&obj, bad, &a, &s, actors, shapes) && !b.valid, "Bad binding accepted");
    }
    Instance obj;
    Word na = 0, ns = 0;
    F::Bindings b{1, 1};
    expect(b.Attach(&obj, "-1,-1", &a, &s, na, ns) && !na && !ns && !obj.userData &&
           !obj.shape.userData && !obj.shape.group, "Sentinel binding");
    expect(b.Attach(&obj, "0,0", &a, &s, na, ns) && na == 1 && ns == 1 && obj.userData == &a &&
           obj.shape.userData == &s && obj.shape.group == 5, "Binding targets");
    expect(!b.Attach(&obj, "0,0", &a, &s, na, ns), "Duplicate binding");
}

static void test(Word version)
{
    Scene source(version);
    int owner = 0;
    std::vector<Actor> actors{{1234, &owner, -42, 99}};
    std::vector<Shape> shapes{{&owner, 1.25f, 1}};
    void *ptr = nullptr;
    int size = -1;
    expect(!F::Serialize(nullptr, 0, actors, 1, shapes, 1, &ptr, &size), "Empty collection");
    expect(!F::Serialize(source.bytes.data(), source.bytes.size(), actors, 2, shapes, 1, &ptr, &size),
           "Invalid actor count");
    expect(F::Serialize(source.bytes.data(), source.bytes.size(), actors, 1, shapes, 1, &ptr, &size),
           "Serializing PC scene");
    Bytes envelope(static_cast<Byte *>(ptr), static_cast<Byte *>(ptr) + size);
    ::operator delete(ptr);
    expect(envelope.size() == 44 + source.bytes.size(), "Packed size");
    F::Data data;
    expect(F::Parse(envelope.data(), envelope.size(), data), "Reading PC scene");
    expect(data.actorCount == 1 && data.shapeCount == 1 && data.collectionSize == source.bytes.size(),
           "Record counts");
    expect(!F::Read(data.actors + 4) && !F::Read(data.shapes) && F::Read(data.shapes + 8) == 1,
           "Pointer or padding serialized");
    Actor a = actors.front();
    Shape s = shapes.front();
    a.objectId = a.roomId = a.soundMaterial = 0;
    s.volume = 0;
    s.allowEmitterSpawn = 0;
    F::DecodeActor(a, data.actors);
    F::DecodeShape(s, data.shapes);
    expect(!a.owner && a.objectId == 1234 && a.roomId == -42 && a.soundMaterial == 99, "Actor fields");
    expect(!s.owner && s.volume == 1.25f && s.allowEmitterSpawn == 1, "Shape fields");

    F::Data ignored;
    for (size_t n = 0; n < envelope.size(); ++n) {
        Bytes truncated = envelope;
        F::Write(truncated.data(), Word(n));
        expect(!F::Parse(truncated.data(), n, ignored), "Accepted short PC scene");
    }
    for (size_t offset : {size_t(0), size_t(4), size_t(8) + data.collectionSize,
                           size_t(28) + data.collectionSize}) {
        auto corrupt = envelope;
        F::Write(corrupt.data() + offset, UINT32_MAX);
        expect(!F::Parse(corrupt.data(), corrupt.size(), ignored), "Bad envelope length");
    }
    for (Word target : {281u, 284u}) {
        Bytes converted;
        expect(F::Collection(data, target, converted) && converted == Scene(target).bytes,
               "Incorrect scene translation");
        for (Word len = 0; len < data.collectionSize; ++len) {
            F::Data part = data;
            part.collectionSize = len;
            expect(!F::Collection(part, target, converted), "Accepted incomplete collection");
        }
        for (size_t at : {0, 10, 11, 15, 19, 23, 27, 31, 39, 43, 55, 59, 63}) {
            Bytes invalid = source.bytes;
            invalid[at] ^= 0x80;
            F::Data wrong = data;
            wrong.collection = invalid.data();
            expect(!F::Collection(wrong, target, converted), "Invalid collection header accepted");
        }
        F::Data incorrect = data;
        ++incorrect.shapeCount;
        expect(!F::Collection(incorrect, target, converted), "Missing shape");
        expect(!F::Collection(data, 272, converted), "Unsupported target SDK");
        expect(converted == Scene(target).bytes, "Failure changed caller output");
    }
}

int main()
{
    try {
        binding();
        for (Word version : {272u, 281u, 284u}) test(version);
        std::puts("Static physics formats and bindings passed");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
