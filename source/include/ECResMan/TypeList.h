#pragma once
// Extension strings are stored by value. Modern std::vector requires a
// non-const value type. Readers can still take a const view of the list.
#include "ECBase/ECDynArray.h"
#include "ECBase/ECString.h"

namespace ECResMan
{
typedef ECBase::ECDynArray<ECBase::ECString> TypeList;
} // namespace ECResMan
