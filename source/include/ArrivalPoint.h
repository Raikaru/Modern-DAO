#pragma once
#include "Math/Vector4f.h"
#include "Math/VectorXYZ4f.h"

#pragma push_macro("std")
#undef std
#pragma push_macro("wstring")
#undef wstring
#include "CResRef.h"
#include "ResRef.h"
#include <xmmintrin.h>
#include "ECBase/ECString.h"
// Loading records embed the 0xa0-byte arrival point at +0x30.
#if !defined(DAO_LINUX_ENGINE)
#pragma pack(push, 4)
#endif
class ArrivalPoint
{
  public:
    ResRef areaResRef;
    ECBase::ECString areaTag; // assigned through ECString::operator= 0x004C2AB0
    ECBase::ECString waypointTag;
    int flags7C;
    Math::VectorXYZ4f position; // assigned with a bare movaps (operator= 0x006C52B0)
    Math::VectorXYZ4f facing;
    ~ArrivalPoint();
    ArrivalPoint();
    ArrivalPoint &operator=(const ArrivalPoint &src);
};
#if defined(DAO_LINUX_ENGINE)
static_assert(alignof(ArrivalPoint) >= alignof(Math::VectorXYZ4f), "SIMD alignment");
static_assert(offsetof(ArrivalPoint, position) % 16 == 0 && offsetof(ArrivalPoint, facing) % 16 == 0, "SIMD members");
#else
#pragma pack(pop)
#endif
#pragma pop_macro("wstring")
#pragma pop_macro("std")
