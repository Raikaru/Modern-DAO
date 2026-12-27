// The original translation unit of the object 0x004BFF10..0x004C0950 (tools/tu_map.py), functions in exe order
// (tools/tu_restore.py).

#include "ECLog.h"
#include "EngineServices.h"
#include "ECFileAccess/Aliases.h"
#include "BuildVersion.h"
#include "RandomGenerator.h"
#include "Clock.h"
#include "NameSlot.h"
#include "Multithreading/Mutex.h"
#include "ScriptVariableNames.h"
#include "Port/Time.h"
#include "Port/ApplicationProvider.h"

EngineServices *g_services;

ECFileAccess::Aliases *__fastcall GetServiceAliases(EngineServices *services)
{
    return services->aliases;
}

// FUNCTION: 0x004BFF10
void EngineServices::InitPerformanceFrequency()
{
    performanceFrequency = 1000000;
}

// FUNCTION: 0x004BFF40
__int64 EngineServices::GetMicroseconds()
{
    return ::dao::port::Time::microseconds();
}

// FUNCTION: 0x004BFF90
bool EngineServices::GetByte_0xE4()
{
    return unkE4;
}

BuildVersion *EngineServices::GetBuildVersionInstance() const
{
    return buildVersion;
}

ECLog *EngineServices::GetLogInstance() const
{
    return log;
}

RandomGenerator *EngineServices::GetRandomGeneratorInstance() const
{
    return random;
}

// FUNCTION: 0x004BFFA0
BuildVersion *EngineServices::GetBuildVersion()
{
    if (g_services != 0)
    {
        return g_services->GetBuildVersionInstance();
    }
    return 0;
}

// FUNCTION: 0x004BFFC0
EngineServices *EngineServices::Get()
{
    return g_services;
}

// FUNCTION: 0x004BFFD0
ECLog *EngineServices::GetLog()
{
    if (g_services != 0)
    {
        return g_services->GetLogInstance();
    }
    return 0;
}

// FUNCTION: 0x004BFFF0
unsigned __int64 Clock::Microseconds()
{
    if (g_services != 0)
        return g_services->GetMicroseconds();
    return 0;
}

// FUNCTION: 0x004C0010
ECFileAccess::Aliases *ECFileAccess::Aliases::Get()
{
    EngineServices *services = g_services;
    if (services != 0)
    {
        return GetServiceAliases(services);
    }
    return 0;
}

// FUNCTION: 0x004C0030
RandomGenerator *EngineServices::GetRandomGenerator()
{
    if (g_services != 0)
        return g_services->GetRandomGeneratorInstance();
    return 0;
}

// FUNCTION: 0x004C0050
EngineServices::EngineServices()
{
    EngineServices::InitHooks();
    unkE4 = 0;
    log = new ECLog();
    buildVersion = new BuildVersion();
    InitPerformanceFrequency();
    aliases = new ECFileAccess::Aliases();
    for (int i = 0; i < 0x31; ++i)
    {
        names[i] = 0;
    }
    random = new RandomGenerator();
    mutex = new Multithreading::Mutex(true, 0);
}

// FUNCTION: 0x004C01A0
EngineServices::~EngineServices()
{
    if (buildVersion != 0)
    {
        delete buildVersion;
        buildVersion = 0;
    }
    ECLog *l = log;
    if (l != 0)
    {
        delete l;
        log = 0;
    }
    ECFileAccess::Aliases *a = aliases;
    if (a != 0)
    {
        delete a;
        aliases = 0;
    }
    for (int i = 0; i < 0x31; ++i)
    {
        NameSlot *w = names[i];
        if (w != 0)
        {
            delete w;
            names[i] = 0;
        }
    }
    RandomGenerator *r = random;
    if (r != 0)
    {
        delete r;
        random = 0;
    }
    Multithreading::Mutex *m = mutex;
    if (m != 0)
    {
        delete m;
        mutex = 0;
    }
}

// FUNCTION: 0x004C0260
void EngineServices::LaunchProcess(const ECBase::ECString &app, const ECBase::ECString &cmd, bool postQuit)
{
    ::dao::port::launch(::dao::port::application(), app.c_str(), cmd.c_str(), postQuit);
}

extern const unsigned int g_crc32Table[256];

// The script variable name entry registered under key in a name table (the global table when table is null),
// or the default entry.
// FUNCTION: 0x004C08D0
ScriptVariableNames::Entry *ScriptVariableNames::GetEntryAt(ScriptVariableNames *table, unsigned int key)
{
    if (table)
        return *table->entries.GetOrDefault(key);
    return *ScriptVariableNames::s_instance.entries.GetOrDefault(key);
}
