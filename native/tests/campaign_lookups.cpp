// Exercise the campaign's real database, proxy, and archive implementations
// without a save, game data, or a graphics device.
#include "PCH/WorldPCH.h"
#include "CGameObject.h"
#include "CGameObjectArray.h"
#include "EC/GameObjectProxy.h"
#include "ECResMan/ErfSource.h"
#include "WorldDatabase.h"
#include <cstdio>

namespace
{
class ObservedProxy final : public EC::GameObjectProxy
{
public:
    explicit ObservedProxy(int id) : EC::GameObjectProxy(id) {}
    EC::GameObjectProxy *AsGameObjectProxy() override
    {
        ++reads;
        observedRefs = GetRefCount();
        return this;
    }
    unsigned reads = 0, observedRefs = 0;
};

bool objectReads(WorldDatabase &db)
{
    CGameObjectArray objects;
    CGameObject first(7, 1), other(7, 2);
    auto check = [&](unsigned id, CGameObject *expected) {
        CGameObject *result = &first;
        const bool missing = objects.GetGameObject(id, &result);
        return missing == !expected && result == expected;
    };
    if (!check(~0u, nullptr) || !check(1, nullptr))
        return false;
    if (db.AddObject(1, &first) != 1 || db.CachedGameObject(1) != &first || !check(1, &first))
        return false;
    auto *held = db.FindObject(1, true);
    if (!held || held->GetRefCount() != 2 || !check(1, &first) || held->GetRefCount() != 2)
        return false;
    auto *proxy = held->AsGameObjectProxy();
    proxy->SetObject(&other);
    if (!check(1, &other))
        return false;
    CGameObject *removed = nullptr;
    objects.RemoveObject(1, &removed);
    if (removed != &other || held->GetRefCount() != 1 || !check(1, nullptr))
        return false;
    db.ReleaseObjectPtr(&held);
    if (held || !check(1, nullptr))
        return false;

    // Two IDs collide in the same 8,192-entry index. Removing either
    // one must leave the other reachable through the database.
    if (db.AddObject(1, &first) != 1 || db.AddObject(8193, &other) != 8193 ||
        !check(1, &first) || !check(8193, &other))
        return false;
    db.ReleaseObjectById(8193);
    if (!check(1, &first) || !check(8193, nullptr))
        return false;
    auto *custom = new ObservedProxy(2);
    custom->SetObject(&other);
    if (db.AddObjectWithId(custom, 2) != 2 || db.CachedGameObject(2) || !check(2, &other) ||
        custom->reads != 1 || custom->observedRefs != 2 || custom->GetRefCount() != 1)
        return false;
    db.DeleteAllObjects();
    return check(1, nullptr) && check(2, nullptr);
}

bool archiveSweeps()
{
    ECBase::ECString name(L"test.mesh");
    ECResMan::ErfSource source;
    source.file = nullptr;
    source.open = true;
    source.closed = false;
    source.map[&name] = nullptr;
    if (!source.Empty(true, false) || !source.Empty(true, true) || source.map.size() != 1)
        return false;
    source.closed = true;
    source.open = false;
    if (!source.Empty(true, false) || source.map.size() != 1)
        return false;
    source.open = true;
    return source.Empty(true, false) && source.map.empty();
}
}

namespace dao::bench
{
int campaignLookupCheck()
{
    auto *db = WorldDatabase::CreateInstance();
    const bool objects = objectReads(*db);
    WorldDatabase::DestroyInstance();
    delete db;
    if (!objects)
        return 1;
    if (!archiveSweeps())
        return 2;
    std::puts("campaign lookup checks passed");
    return 0;
}
}
