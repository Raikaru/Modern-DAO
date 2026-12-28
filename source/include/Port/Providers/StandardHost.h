#pragma once

// Forced into every C++ translation unit, including PCH creators. This
// profile is for a separate AMD64 test build. Keep the Win32 control on
// native providers since the layout of synchronization objects can change.
#define DAO_TIME_PROVIDER_HEADER "Port/Providers/StandardTime.h"
#define DAO_CALENDAR_PROVIDER_HEADER "Port/Providers/StandardCalendar.h"
#define DAO_MACHINE_PROVIDER_HEADER "Port/Providers/StandardMachine.h"
#define DAO_POOL_PROVIDER_HEADER "Port/Providers/StandardPool.h"
#define DAO_SYNC_PROVIDER_HEADER "Port/Providers/StandardSync.h"
#define DAO_THREAD_PROVIDER_HEADER "Port/Providers/StandardThreads.h"
#define DAO_TEXT_PROVIDER_HEADER "Port/Providers/StandardText.h"
#define DAO_DISABLE_UPDATER
