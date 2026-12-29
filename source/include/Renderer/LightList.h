#pragma once
#include "General/SafePointer.h"
#include "ECBase/ECDynArray.h"
#if defined(DAO_LINUX_ENGINE)
#include "Port/StableReferences.h"
#endif
namespace GraphicsStructures
{
class ObjectNodeLight;
}
namespace Math
{
class Vector4f;
}
template <class T> class FixedArray;

namespace Renderer
{
class ObjectNodeLightReference;
class LightGroup;
} // namespace Renderer

namespace Renderer
{
class LightList
{
  public:
    typedef bool(__cdecl *Comparator)(General::SafePointer<ObjectNodeLightReference> *,
                                      General::SafePointer<ObjectNodeLightReference> *);
    Comparator comparator;
    unsigned int capacity;
#if defined(DAO_LINUX_ENGINE)
    dao::port::StableReferences<General::SafePointer<ObjectNodeLightReference>> references;
#else
    ECBase::ECDynArray<General::SafePointer<ObjectNodeLightReference> > references;
#endif

    LightList();  // 0x00464A30
    ~LightList(); // 0x004632D0
    static bool __cdecl LightBefore(const GraphicsStructures::ObjectNodeLight *,
                                    const GraphicsStructures::ObjectNodeLight *); // 0x00461EB0
    static bool __cdecl ScoreGreater(General::SafePointer<ObjectNodeLightReference> *,
                                     General::SafePointer<ObjectNodeLightReference> *); // 0x004621D0
    struct LightBefore
    {
        bool operator()(General::SafePointer<ObjectNodeLightReference> &left,
                        General::SafePointer<ObjectNodeLightReference> &right) const;
    };
    void SetLimits(int, Comparator); // 0x00461F10
    void RefreshBrightness();        // 0x00462790
    void ChooseFor(const Math::Vector4f *, float, LightGroup *, bool, bool, int, int, unsigned,
                   const FixedArray<int> *);               // 0x00463E40
    int AdvanceGroupFades(LightGroup &group, bool atOnce); // 0x00461F20
    void Insert(GraphicsStructures::ObjectNodeLight *);    // 0x00464A50
    void Erase(GraphicsStructures::ObjectNodeLight *);     // 0x00464B50
};
} // namespace Renderer
