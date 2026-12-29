// Physics project precompiled header (compiled once per (flags, bucket) via
// src/Physics/PhysicsPCH.cpp and tools/pch_build.py).
#pragma once

// /Yu resumes compilation after the include. Keep the conditional in the
// header so MSVC never sees an unmatched #endif in MemoryReadStream.cpp.
#if !defined(DAO_PHYSICS_STREAMS_ONLY)
#if defined(_WIN32) && !defined(WIN32)
#define WIN32
#endif

#include <new>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <functional>
#include <utility>
#include <string>
#include <vector>
#include <map>
#include <list>
#include <hash_map>

#ifndef DAO_ENGINE_BOX3D
#include <NxPhysics.h>
#endif

#include "ECBase/ECString.h"
#include "ECBase/ECDynArray.h"
#include "ECBase/ECHashParams.h"
#include "ECBase/ECHashMap.h"
#include "WStringMap.h"
#include "Math/Vector3.h"
#include "Math/Vector3f.h"
#include "Math/Matrix4x4f.h"
#include "Math/Float4.h"
#include "Math/VectorUA4f.h"
#include "Graphics/IMemoryFootprint.h"
#include "Physics/Contact.h"
#endif
