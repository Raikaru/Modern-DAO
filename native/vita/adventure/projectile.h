#pragma once
#include "campaign/area.h"
#include <cstdint>
#include <optional>

namespace dao::vita::adventure {

// The PC uses a second random stream for visual missile scatter. Keep
// those calls separate from combat rolls and script random functions.
struct VisualRandom {
    std::uint32_t state=1;
    unsigned next()
    {
        state=state*214013u+2531011u;
        return (state>>16)&0x7fffu;
    }
};

struct ArrowProfile {
    int ammunition=0;
    unsigned row=0;
    float initial=0,acceleration=0,minimum=0,maximum=0;
    bool staticCollision=false;
    static ArrowProfile load(const campaign::AreaContext &ctx,unsigned id,const campaign::AttackSetup &setup);
    static ArrowProfile forAbility(const campaign::Worksheets &rules,int ability);
    static ArrowProfile scripted(const campaign::Worksheets &rules,unsigned row)
    {
        return fromRow(rules,row,0);
    }
private:
    static ArrowProfile fromRow(const campaign::Worksheets &rules,unsigned row,int ammunition);
};

struct Arrow {
    using Vector=campaign::ScriptVector;
    enum class Phase { held, flying, arrived };
    ArrowProfile profile;
    campaign::AttackHand record;
    std::optional<campaign::CastRecord> cast;
    unsigned targetId() const { return cast ? cast->target : record.target; }
    unsigned owner=~0u;
    float speed=0,distance=0,clearance=0;
    Vector position{},direction{},destination{};
    Phase phase=Phase::held;
    bool tracking=true;
    static constexpr unsigned staticMask=0x1024;

    void fire(Vector from,Vector target,float space,VisualRandom &visual);
    // Advance the velocity vector, then hand the proposed segment to
    // Box3D. Resolve its hit before making a script signal visible.
    Vector segment(std::optional<Vector> target);
    void advance(Vector end,bool obstructed);
    campaign::Signal impact(unsigned projectileId) const;
};
} // namespace dao::vita::adventure
