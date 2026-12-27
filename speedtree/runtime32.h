#pragma once
#include "protocol.h"

namespace dao_tree
{
static_assert(sizeof(void *) == 4, "The original SpeedTree 4.1 runtime requires x86");
static_assert(sizeof(Geometry) == 0x198 && sizeof(Bank) == 0x20 && sizeof(CSpeedWind) == 4);
static_assert(sizeof(Indexed) == 0x60 && sizeof(LeafLod) == 0x48 &&
              sizeof(LeafCard) == 0x24 && sizeof(LeafMesh) == 0x20);

// The reconstructed headers describe the public fields read by DAO. The DLL
// also writes private state. Reserve the whole area, zero it BEFORE running
// the constructor and never default-initialize trailing padding afterwards.
template<class T, size_t Capacity>
class RuntimeObject
{
    alignas(16) Byte storage[Capacity + 16]{};
    T *value;
public:
    RuntimeObject()
    {
        static_assert(sizeof(T) <= Capacity);
        std::memset(storage + Capacity, 0x5a, 16);
        value = ::new (storage) T();
        Check();
    }
    RuntimeObject(const RuntimeObject &) = delete;
    RuntimeObject &operator=(const RuntimeObject &) = delete;
    ~RuntimeObject()
    {
        value->~T();
        Check();
    }
    T &Get() { return *value; }
    void Check() const noexcept
    {
        for (size_t i = Capacity; i < sizeof(storage); ++i)
            if (storage[i] != 0x5a)
                std::terminate();
    }
};
using RuntimeTree = RuntimeObject<Tree, 0xf8>; // SpeedTreeModel's first game field is at +0xf8.
using RuntimeWind = RuntimeObject<CSpeedWind, 4>;
using RuntimeBillboard = RuntimeObject<Billboard, 64>; // The DLL's full billboard is 52 bytes.
using RuntimeGeometry = RuntimeObject<Geometry, 0x198>;
using RuntimeBank = RuntimeObject<Bank, 0x20>;
} // namespace dao_tree
