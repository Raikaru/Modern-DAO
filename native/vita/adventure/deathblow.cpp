#include "session.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>
#include <utility>

namespace dao::vita::adventure {
namespace {
using namespace ScriptConst;
using campaign::Worksheets;
constexpr int paired=0x66;
constexpr unsigned piercingType=0x97f088c1;

float scalar(const Worksheets &rules,int table,int row,unsigned column)
{
    const auto raw=rules.number(table,row,column).value_or(0);
    float value;
    static_assert(sizeof(value)==sizeof(raw));
    std::memcpy(&value,&raw,sizeof(value));
    if (!std::isfinite(value)) throw campaign::UnsupportedScript("Invalid deathblow placement");
    return value;
}

// Match the PC placement search in world space. The source angle is
// in degrees, measured clockwise from the target's forward direction.
int nearestPlacement(const Worksheets &rules,int appearance,Vec3 origin,float radius,
                     Vec3 target,float yaw)
{
    float best=1.5f*1.5f;
    int choice=1;
    for (int i=1;i<=5;++i) {
        const int sheet=0x75+i;
        if (scalar(rules,sheet,appearance,0x414a699c)<=0) break;
        const float angle=yaw-scalar(rules,sheet,appearance,0x85ffd766)*.0174532925199433f;
        const float distance=scalar(rules,sheet,appearance,0x909085da);
        const float dx=target.x+distance*std::sin(angle)-origin.x;
        const float dy=target.y+distance*std::cos(angle)-origin.y;
        const float dz=target.z-origin.z;
        const float d=dx*dx+dy*dy+dz*dz;
        if (d<best) {
            best=d;
            choice=i;
            if (d<radius*radius) break;
        }
    }
    return choice;
}

// CombatAnimTable groups rows by required masks before drawing a row.
// Zero means no restriction for weapon and special, but the placement,
// creature kind and weapon style must match exactly.
int pickRow(const Worksheets &rules,int weapon,int placement,int kind,int style,
            bool special,VisualRandom &random)
{
    std::vector<std::tuple<unsigned,unsigned,int>> candidates;
    for (int row : rules.rowIds(paired)) {
        if (row<=0) continue;
        const auto cell=[&](unsigned column) { return rules.number(paired,row,column).value_or(~0u); };
        if (cell(0x0868dfa9)!=unsigned(placement) || cell(0x052bea01)!=unsigned(kind) ||
            cell(0x1de44006)!=unsigned(style)) continue;
        const unsigned mask=cell(piercingType), extra=cell(0x79d3e5b1);
        if ((unsigned(weapon==1)&mask)!=mask || (extra && !(extra&unsigned(special)))) continue;
        candidates.emplace_back(mask,extra,row);
    }
    if (candidates.empty()) return 0;
    std::sort(candidates.begin(),candidates.end());
    const auto index=candidates.size()==1 ? 0u : random.next()%candidates.size();
    return std::get<2>(candidates[index]);
}
} // namespace

void Session::advanceDeathblow(unsigned id,RunningOrder &action,Input &input)
{
    const auto source=body(id);
    if (!source || !files.tables || !files.effects)
        return deferOrder(id,"Missing deathblow actor or rules");
    if (!action.subactions.empty()) {
        if (action.subactions.front().type!=0x25)
            return deferOrder(id,"Unexpected deathblow subaction");
        return advanceAnimation(id,action,source->rig);
    }
    auto ctx=context(id);
    const auto *owner=lookup(id);
    if (!owner) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
    ctx.owner=*owner;
    const auto setup=campaign::AttackSetup::load(ctx,id);
    if (!setup.humanoid) return finishOrder(id,COMMAND_FAILED);
    const auto &rules=*files.tables;
    const auto &command=action.command;
    int row=command.integers.empty()?0:command.integers.front();
    if (row<0) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
    const unsigned victim=command.objects.empty()?world::unknown:command.objects.front();
    auto target=victim==id ? std::optional<Body>{} : body(victim);
    int placement=row>=19 && row<=23 ? row-18 : 0;
    auto random=visual;
    if (!row) {
        if (setup.mainHand==~0u) return finishOrder(id,COMMAND_FAILED);
        const int base=ctx.inventoryOf(id)->items.at(setup.mainHand).base;
        const int weapon=int(rules.number(6,base,piercingType).value_or(0));
        if (weapon!=1 && weapon!=2) return finishOrder(id,COMMAND_FAILED);
        bool choose=true,special=false;
        int kind=0;
        if (target) {
            const auto other=commands.actors.find(victim);
            const auto *order=other!=commands.actors.end() && other->second.action ?
                &*other->second.action : nullptr;
            const auto *effect=files.effects->topAnimation(victim);
            if (order && order->command.isStatic && order->command.type!=0x20)
                choose=false;
            else if (effect && effect->durationType==EFFECT_DURATION_TYPE_DEATH) {
                target.reset();
                choose=false;
            } else if (order && rules.number(0,order->playing,0xe991bd51)==1u)
                choose=false;
            else {
                const int appearance=int(ctx.appearance(victim));
                special=ctx.showGore && !rules.text(2,appearance,0xdc9c928d).empty();
                if (rules.text(2,appearance,0xde80b418).find("combat_humanoid")==std::string::npos) {
                    kind=int(rules.number(2,appearance,0x8a442afe).value_or(0));
                    if (kind==2) {
                        kind=1;
                        placement=nearestPlacement(rules,appearance,source->feet,source->radius,
                                                   target->feet,target->yaw);
                    }
                    if (kind<0) choose=false;
                }
            }
        }
        if (choose) row=pickRow(rules,weapon,placement,kind,placement?0:setup.style,special,random);
    }
    const auto clip=row ? rules.number(paired,row,0xf95409f5).value_or(0) : 107u;
    const auto other=target?ctx.appearance(victim):~0u;
    const unsigned animation=clip?clip:250u;
    if (!resolveAnimation(source->rig,animation,other))
        return deferOrder(id,"Missing finishing attack animation");
    std::optional<campaign::AreaEffects> effects;
    if (target) {
        effects=files.rules.scripts.deathblow(ctx,victim,row,placement!=0);
        const float dx=target->feet.x-source->feet.x,dy=target->feet.y-source->feet.y;
        if (dx || dy) turnActor(*source,std::atan2(dx,dy),input);
    }
    // Retain command 38 for the original completion event. Only its child
    // animation is uninterruptible. The victim's own effect posts death.
    auto &stage=action.subactions.emplace_back();
    stage.type=0x25;
    stage.integers={int(animation)};
    stage.uninterruptible=true;
    action.manual=bool(target);
    visual=random;
    advanceAnimation(id,action,source->rig);
    if (effects) dispatch(world::unknown,std::move(*effects));
}
} // namespace dao::vita::adventure
