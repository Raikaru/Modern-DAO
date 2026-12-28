#pragma once

// EnvStatPhysData in PC area files uses four-byte offsets and stores zero
// instead of runtime actor pointers. Native object sizes cannot be used here.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>

namespace Physics
{
namespace StaticStream
{
using Byte = unsigned char;
using Word = std::uint32_t;

inline Word Read(const void *start)
{
    Word value;
    std::memcpy(&value, start, 4);
    return value;
}

inline void Write(void *start, Word value)
{
    std::memcpy(start, &value, 4);
}

struct Data
{
    const Byte *collection = nullptr;
    const Byte *actors = nullptr;
    const Byte *shapes = nullptr;
    Word collectionSize = 0;
    Word actorCount = 0;
    Word shapeCount = 0;
};

constexpr size_t ActorStride = 16;
constexpr size_t ShapeStride = 12;

inline bool Parse(const void *payload, size_t size, Data &out)
{
    if (!payload || size < 16 || Read(payload) != size)
        return false;
    const Byte *p = static_cast<const Byte *>(payload);
    Data result;
    result.collectionSize = Read(p + 4);
    if (!result.collectionSize || result.collectionSize > size - 16 || result.collectionSize > INT32_MAX)
        return false;
    result.collection = p + 8;
    result.actorCount = Read(result.collection + result.collectionSize);
    result.actors = result.collection + result.collectionSize + 4;
    size_t remaining = size - 16 - result.collectionSize;
    if (result.actorCount > remaining / ActorStride)
        return false;
    const size_t actorBytes = result.actorCount * ActorStride;
    remaining -= actorBytes;
    result.shapeCount = Read(result.actors + actorBytes);
    result.shapes = result.actors + actorBytes + 4;
    if (remaining % ShapeStride || result.shapeCount != remaining / ShapeStride)
        return false;
    out = result;
    return true;
}

template<class Actor> void DecodeActor(Actor &a, const Byte *src)
{
    std::memcpy(&a.objectId, src, 4);
    a.owner = nullptr;
    std::memcpy(&a.roomId, src + 8, 4);
    std::memcpy(&a.soundMaterial, src + 12, 4);
}

template<class Shape> void DecodeShape(Shape &s, const Byte *src)
{
    s.owner = nullptr;
    std::memcpy(&s.volume, src + 4, 4);
    s.allowEmitterSpawn = src[8];
}

template<class Actor> void EncodeActor(Byte *dest, const Actor &a)
{
    std::memcpy(dest, &a.objectId, 4);
    Write(dest + 4, 0);
    std::memcpy(dest + 8, &a.roomId, 4);
    std::memcpy(dest + 12, &a.soundMaterial, 4);
}

template<class Shape> void EncodeShape(Byte *dest, const Shape &s)
{
    Write(dest, 0);
    std::memcpy(dest + 4, &s.volume, 4);
    Write(dest + 8, s.allowEmitterSpawn); // zero the three padding bytes
}

// A statically instantiated scene owns contiguous record arrays. Actor
// properties refer to these arrays with decimal indices or -1 for no data.
struct Bindings
{
    Word actors = 0, shapes = 0;
    bool valid = true;

    static bool Index(const char *&p, Word &index)
    {
        if (!p)
            return false;
        if (p[0] == '-' && p[1] == '1') {
            index = UINT32_MAX;
            p += 2;
        } else {
            if (*p < '0' || *p > '9')
                return false;
            index = 0;
            do {
                unsigned digit = *p++ - '0';
                if (index > (INT32_MAX - digit) / 10)
                    return false;
                index = index * 10 + digit;
            } while (*p >= '0' && *p <= '9');
        }
        return !*p || *p == ',';
    }

    template<class Instance, class Actor, class Shape>
    bool Attach(Instance *actor, const char *p, Actor *a, Shape *s, Word &actorIndex, Word &shapeIndex)
    {
        Word id;
        if (!valid || !actor || !Index(p, id))
            return valid = false;
        if (id != UINT32_MAX) {
            if (id != actorIndex || id >= actors || !a)
                return valid = false;
            actor->userData = &a[actorIndex++];
        }
        for (Word i = 0; i < actor->getNbShapes(); ++i) {
            if (*p != ',' || !Index(++p, id))
                return valid = false;
            if (id != UINT32_MAX) {
                if (id != shapeIndex || id >= shapes || !s)
                    return valid = false;
                auto *shape = actor->getShapes()[i];
                shape->userData = &s[shapeIndex++];
                shape->setGroup(5);
            }
        }
        if (*p)
            valid = false;
        return valid;
    }
};

template<class Actors, class Shapes>
bool Serialize(const void *nxu, size_t nxuSize, Actors &actors, Word na, Shapes &shapes, Word ns,
               void **out, int *size)
{
    if (!out || !size || !nxu || !nxuSize || nxuSize > INT32_MAX || na > actors.size() || ns > shapes.size())
        return false;
    const std::uint64_t total = 16ull + nxuSize + 16ull * na + 12ull * ns;
    if (total > INT32_MAX)
        return false;
    auto *p = static_cast<Byte *>(::operator new(size_t(total)));
    *out = p;
    *size = int(total);
    Write(p, Word(total));
    Write(p + 4, Word(nxuSize));
    std::memcpy(p + 8, nxu, nxuSize);
    p += 8 + nxuSize;
    Write(p, na);
    p += 4;
    for (Word i = 0; i < na; ++i, p += ActorStride)
        EncodeActor(p, actors[i]);
    Write(p, ns);
    p += 4;
    for (Word i = 0; i < ns; ++i, p += ShapeStride)
        EncodeShape(p, shapes[i]);
    return true;
}

// Byte offsets into the converted buffer. Consumers can use the validated
// records without linking the original scene loader or looking for sentinels
// in strings or vertex buffers.
struct RecordIndex
{
    std::vector<size_t> meshes;
    std::vector<size_t> actors;
};

// Only the subset of binary NXU v103 used for PC static scenes is accepted.
// A loader can return success with zero actors if it sees the 2.7.2 tags
// inside a newer collection. Walk the record boundaries, convert the old
// layout, and recompute lengths including the nested records.
class SceneConverter
{
    enum Type : Word {
        Root = 0, SimpleMesh = 7, TriangleMesh = 9, Mask = 17, Limits = 19,
        Shape = 32, Box = 33, Sphere = 35, Capsule = 36, MeshShape = 39,
        Actor = 42, Scene = 102, Settings = 105, CollectionNode = 106, End = 108
    };

    const Byte *pos;
    const Byte *end;
    std::vector<Byte> &dest;
    const Word producer;
    const Word target;
    RecordIndex *index;
    unsigned actorCount = 0;
    unsigned shapeCount = 0;

    bool Has(size_t bytes) const { return bytes <= size_t(end - pos); }

    void Append(Word n)
    {
        size_t start = dest.size();
        dest.resize(start + 4);
        Write(dest.data() + start, n);
    }

    bool Copy(size_t n)
    {
        if (!Has(n))
            return false;
        dest.insert(dest.end(), pos, pos + n);
        pos += n;
        return true;
    }

    bool String()
    {
        if (!Has(4))
            return false;
        const Word length = Read(pos);
        if (!Copy(4) || length > INT32_MAX)
            return false;
        return !length || (Has(length + 1) && pos[length] == 0 && Copy(length + 1));
    }

    bool IdAndProperties() { return String() && String(); }

    // Translate only known record identifiers. In particular, never search
    // vertex data or strings for a byte pattern that resembles a header.
    Word Peek() const
    {
        if (!Has(16) || Read(pos) != 0x00abcdef || Read(pos + 12) != 0x01234567)
            return UINT32_MAX;
        Word tag = Read(pos + 4);
        if (producer != 272 || tag < 31)
            return tag;
        switch (tag) {
        case 31: case 32: case 34: case 35: case 38: case 41: return tag + 1;
        case 95: case 98: case 99: case 101: return tag + 7;
        default: return UINT32_MAX;
        }
    }

    bool Node(Type type)
    {
        if (Peek() != type)
            return false;
        const Word length = Read(pos + 8);
        if (length < 16 || !Has(length))
            return false;
        const Byte *parentEnd = end;
        end = pos + length;
        size_t header = dest.size();
        pos += 16;
        Append(0x00abcdef);
        Append(type);
        Append(0);
        Append(0x01234567);
        if (!Body(type) || pos != end || dest.size() > INT32_MAX)
            return false;
        Write(dest.data() + header + 8, Word(dest.size() - header));
        if (index && type == TriangleMesh)
            index->meshes.push_back(header);
        if (index && type == Actor)
            index->actors.push_back(header);
        end = parentEnd;
        return true;
    }

    bool Mesh()
    {
        if (!Has(4))
            return false;
        const Word vertices = Read(pos);
        if (!vertices || vertices > INT32_MAX / 12 || !Copy(4 + 12 * vertices) || !Has(4))
            return false;
        const Word triangles = Read(pos);
        if (!triangles || triangles > INT32_MAX / 12 || !Copy(4) || !Has(triangles * 12))
            return false;
        for (Word i = 0; i < triangles * 3; ++i)
            if (Read(pos + 4 * i) >= vertices)
                return false;
        return Copy(12 * triangles + 4);
    }

    bool SceneFields()
    {
        if (!IdAndProperties() || !Copy(28) || !Node(Mask) || !Node(Mask) ||
            !Copy(48) || !Node(Limits))
            return false;
        if (producer != 272)
            return Copy(92);

        // The 2.7.2 static scenes share a single worker layout. Supply the
        // newer simulation thread mask and normal background thread priority.
        if (!Copy(40))
            return false;
        Append(0);
        if (!Copy(8))
            return false;
        Append(2);
        if (!Copy(16))
            return false;
        Append(100); // dynamic tree rebuild rate
        Append(0);   // single-axis sweep and prune
        Append(0);   // grid X
        Append(0);   // grid Y
        Append(32);  // solver batch size
        return true;
    }

    bool ActorFields()
    {
        ++actorCount;
        // Static actors have no body descriptor. The name precedes the
        // 4x4 pose, density, flags, group and null compartment reference.
        if (!IdAndProperties() || !Has(4) || Read(pos) != 0 || !Copy(4) ||
            !String() || !Copy(74) || !Has(4) || Read(pos) != 0 || !Copy(4))
            return false;
        const Word before = shapeCount;
        while (Has(16)) {
            const Word tag = Peek();
            if (tag != Box && tag != Sphere && tag != Capsule && tag != MeshShape)
                return false;
            if (!Node(Type(tag)))
                return false;
            ++shapeCount;
        }
        if (before == shapeCount || !Copy(2))
            return false;
        if (producer != 272)
            return Copy(6);
        Append(0); // contact report flags
        dest.insert(dest.end(), 2, Byte(0)); // force-field material
        return true;
    }

    bool Body(Type type)
    {
        switch (type) {
        case Root: return Node(CollectionNode);
        case CollectionNode:
            if (!IdAndProperties() || !Has(8) || Read(pos) != producer || Read(pos + 4) != 103)
                return false;
            pos += 8;
            Append(target);
            Append(103);
            if (!Node(Settings))
                return false;
            while (Peek() == TriangleMesh)
                if (!Node(TriangleMesh))
                    return false;
            return Node(Scene);
        case Settings: return Copy(12);
        case SimpleMesh: return Mesh();
        case TriangleMesh:
            // No separate material, pmap, or pre-cooked arrays in these scenes.
            return IdAndProperties() && Has(36) && Read(pos) == 0 && Read(pos + 20) == 0 &&
                   Read(pos + 28) == 0 && Read(pos + 32) == 0 && Copy(36) && Node(SimpleMesh);
        case Mask: return Copy(16);
        case Limits: return Copy(20);
        case Scene:
            if (!SceneFields())
                return false;
            while (Peek() == Actor)
                if (!Node(Actor))
                    return false;
            return true;
        case Actor: return ActorFields();
        case Box: case Capsule: return Copy(12) && Node(Shape);
        case Sphere: return Copy(4) && Node(Shape);
        case MeshShape: return String() && Copy(8) && Node(Shape);
        case Shape:
            if (!IdAndProperties() || !Has(88) || Read(pos + 72) != 0 || !Copy(88) || !Node(Mask))
                return false;
            if (producer != 272)
                return Copy(4);
            Append(0); // non-interacting compartment types
            return true;
        case End: return true;
        }
        return false;
    }

public:
    SceneConverter(const Data &data, Word sdk, std::vector<Byte> &output, RecordIndex *records = nullptr)
        : pos(data.collection), end(pos + data.collectionSize), dest(output),
          producer(Read(pos + 11)), target(sdk), index(records) {}

    bool Convert(const Data &data)
    {
        dest.clear();
        dest.reserve(data.collectionSize);
        if (!Copy(19))
            return false;
        Write(dest.data() + 11, target);
        return Node(Root) && Node(End) && pos == end &&
               actorCount >= data.actorCount && shapeCount >= data.shapeCount;
    }
};

inline bool Collection(const Data &source, Word target, std::vector<Byte> &out, RecordIndex *index = nullptr)
{
    const Byte *p = source.collection;
    if (!p || source.collectionSize < 51 || std::memcmp(p, "NXUSTREAM\0", 10) ||
        p[10] != 0 || Read(p + 15) != 103 || (target != 281 && target != 283 && target != 284))
        return false;
    const Word producer = Read(p + 11);
    if (producer != 272 && producer != 281 && producer != 283 && producer != 284)
        return false;
    std::vector<Byte> temp;
    RecordIndex records;
    if (!SceneConverter(source, target, temp, index ? &records : nullptr).Convert(source))
        return false;
    out.swap(temp);
    if (index) {
        index->meshes.swap(records.meshes);
        index->actors.swap(records.actors);
    }
    return true;
}
} // namespace StaticStream
} // namespace Physics
