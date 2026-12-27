// Report the declarations actually used by the port. Only a real SDK supplies
// definitive ABI information, especially for C++ classes and opaque handles.
#define WIN32 1
#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <list>
#include <algorithm>
#include <functional>
#include "BINK.h"
#include "CSpeedTreeRT.h"
#include "CSpeedWind.h"
#include "Umbra/Commander.h"
#include "Gff4/BlockRef.h"
#include "Gff4/Template.h"
#include "Gff4/Field.h"
#include "ECPrivate/Block.h"
#include "CreaturePropertyDepletable.h"
#include <fmod.h>
#include <fmod_event.h>
#include <NxPhysics.h>
#include <NxCooking.h>

#define SIZE(T) std::printf("%s,%zu,%zu\n", #T, sizeof(T), alignof(T))
#define OFFSET(T,field) std::printf("%s.%s offset,%zu,\n",#T,#field,offsetof(T,field))
int main()
{
    std::puts("declaration,bytes,alignment");
    SIZE(void *);
    SIZE(long);
    SIZE(size_t);
    SIZE(CreaturePropertyDepletable);
    SIZE(ECPrivate::Block);
    SIZE(Gff4::BlockRef);
    SIZE(Gff4::Field);
    SIZE(Gff4::TypeWord);
    SIZE(BINKPLANE);
    SIZE(BINKFRAMEPLANESET);
    SIZE(BINKFRAMEBUFFERS);
    SIZE(BINKSUMMARY);
    OFFSET(BINK,soundTrackCount);
    OFFSET(BINK,soundTrackIds);
    SIZE(CSpeedTreeRT::SGeometry);
    SIZE(CSpeedTreeRT::SGeometry::IndexedGeometry);
    SIZE(CSpeedTreeRT::SMapBank);
    SIZE(CSpeedTreeRT::SLodValues);
    SIZE(CSpeedWind);
    SIZE(Umbra::Commander);
    SIZE(FMOD_VECTOR);
    SIZE(FMOD_CREATESOUNDEXINFO);
    SIZE(FMOD_EVENT_INFO);
    SIZE(NxVec3);
    SIZE(NxPhysicsSDKDesc);
    SIZE(NxSceneDesc);
    SIZE(NxTriangleMeshDesc);
    SIZE(NxCookingParams);
    return 0;
}
