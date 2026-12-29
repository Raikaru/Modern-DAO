// Called once per game update from the Linux message pump in benchmark builds only.
#include "PCH/AppPCH.h"
#include "ArrivalPoint.h"
#include "CCArea.h"
#include "CCCreature.h"
#include "CCModule.h"
#include "CCParty.h"
#include "CClientExoApp.h"
#include "Game/ScriptConstants.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

namespace dao::bench
{
namespace
{
using Clock = std::chrono::steady_clock;

struct Scene
{
    const char *name;
    const wchar_t *area;
    const wchar_t *waypoint;
};

const Scene *selected()
{
    static constexpr Scene scenes[] = {
        {"market", L"den200ar_market", L"den200wp_market_center"},
        {"gates", L"cli400ar_city_gates", L"cli400wp_riordan_wait"},
        {"palace", L"cli800ar_palace_district", L"cli_wp_ds_moveto1"},
    };
    const char *name = std::getenv("DAO_SCENARIO");
    if (name && std::getenv("DAO_BENCH_DIR"))
        for (const auto &scene : scenes)
            if (std::strcmp(name, scene.name) == 0)
                return &scene;
    return nullptr;
}

// Area population includes creatures outside the camera frustum. Count active,
// living combatants separately, including how many are within 35 horizontal
// world units of the controlled character. Campaign areas can start with corpses.
void sample(CClientExoApp &app, CCArea &area, CCCreature &player, long long ns)
{
    unsigned live = 0, dead = 0, enemies = 0, fighting = 0, nearby = 0, closeFighting = 0;
    long long health = 0;
    const auto id = app.GetControlledCreatureId();
    for (unsigned i = 0; i < area.creatures.size(); ++i)
    {
        auto *actor = app.GetCreatureById(area.creatures[i]);
        if (!actor || !actor->IsActive())
            continue;
        const int hp = actor->GetHealth();
        if (hp <= 0)
        {
            ++dead;
            continue;
        }
        const float x = actor->position.x - player.position.x;
        const float y = actor->position.y - player.position.y;
        const bool close = x * x + y * y <= 35.0f * 35.0f;
        const bool engaged = actor->IsInCombat();
        ++live;
        health += hp;
        enemies += actor->IsHostileTo(id) != 0;
        fighting += engaged;
        nearby += close;
        closeFighting += close && engaged;
    }
    std::fprintf(stderr, "scene sample %lld %d %d %u %u %u %u %u %u %lld %d %.3f %.3f\n", ns,
                 app.GetGameMode(), int(app.pausedFlag.Get()), live, enemies, fighting, nearby,
                 closeFighting, dead, health, player.GetHealth(), player.position.x, player.position.y);
}
} // namespace

void updateScenario()
{
    static const Scene *scene = selected();
    if (!scene || !g_clientExoApp)
        return;

    static Clock::time_point next, resume;
    static bool requested = false, arrived = false;
    static int previousMode = ScriptConst::GM_INVALID;
    const auto now = Clock::now();
    auto &app = *g_clientExoApp;
    const int mode = app.GetGameMode();
    if (now < next && mode == previousMode)
        return;

    next = now + std::chrono::milliseconds(250);
    const long long ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    if (mode != previousMode)
        std::fprintf(stderr, "scene mode %lld %d\n", ns, mode);
    previousMode = mode;
    if (mode != ScriptConst::GM_EXPLORE && mode != ScriptConst::GM_COMBAT)
        return;

    auto *player = app.GetControlledCreature();
    auto *area = app.GetControlledCreatureArea();
    if (!player || !area || !app.GetModule())
        return;

    if (std::wcscmp(area->tag.c_str(), scene->area) == 0)
    {
        if (!arrived)
            std::fprintf(stderr, "scene entered %s %lld\n", scene->name, ns);
        // Long, explicitly labelled stress runs keep the starting party alive
        // after lethal hits. Ordinary timed fights use the unmodified rules.
        const char *protect = std::getenv("DAO_BENCH_PARTY_FLOOR");
        if (!arrived && std::strcmp(scene->name, "market") != 0 && protect && std::strcmp(protect, "1") == 0)
        {
            unsigned count = 0;
            auto *party = app.GetParty();
            for (unsigned i = 0; party && i < area->creatures.size(); ++i)
            {
                const auto id = area->creatures[i];
                auto *actor = app.GetCreatureById(id);
                if (actor && actor->IsActive() && actor->GetHealth() > 0 && party->IsInParty(id))
                {
                    actor->ForScript_Engine_SetImmortal(1);
                    ++count;
                }
            }
            std::fprintf(stderr, "scene protection %u\n", count);
        }
        arrived = true;
        sample(app, *area, *player, ns);
    }
    else if (!requested && !arrived && mode == ScriptConst::GM_EXPLORE && !app.pausedFlag.Get())
    {
        // Issue a single standard campaign transition from a quiet, resumed save.
        if (resume == Clock::time_point{})
            resume = now;
        if (now - resume < std::chrono::milliseconds(1500))
            return;
        requested = true;
        ArrivalPoint target;
        target.areaTag.Assign(scene->area);
        target.waypointTag.Assign(scene->waypoint);
        target.flags7C = app.GetControlledCreatureId();
        const bool ok = app.GetModule()->ForScript_DoAreaTransition(&target);
        std::fprintf(stderr, "scene transition %s %d\n", scene->name, int(ok));
    }
}
} // namespace dao::bench
