#pragma once

#include "campaign/inventory.h"

#include <algorithm>
#include <cmath>

namespace dao::vita::adventure {

// MoveToMultiLocations stores its cursor and projected goals on the
// subaction. The owning command must keep its original script arguments.
struct PathStep {
    static constexpr int subaction=0x34;
    enum Status { invalid, moving, reached, complete } status=invalid;
    campaign::ScriptVector goal{};
    float gap{};
    int index{}, count{};
};

template<class Project>
PathStep updatePath(campaign::SavedSubAction &step,campaign::ScriptVector feet,Project project)
{
    if (step.type!=PathStep::subaction || step.integers.size()<6) return {};
    const int count=step.integers[4], index=step.integers[5];
    if (count<1 || count>4096 || index<0 || index>=count ||
        step.vectors.size()<5+unsigned(count)) return {};
    if (step.flags.size()<16) step.flags.resize(16);
    if (step.integers.size()<7) step.integers.resize(7);
    if (step.floats.size()<3) step.floats.resize(3);
    if (!step.flags[0]) {
        const float minimum=step.floats[1], maximum=step.floats[0];
        if (!std::isfinite(minimum) || !std::isfinite(maximum)) return {};
        const float band=std::max(0.f,maximum-minimum);
        if (!std::isfinite(band)) return {};
        // PlainApproachGoal offsets all points from the actor's original
        // position, then searches nearby reachable ground once.
        for (int i=0;i<count;++i) {
            auto &point=step.vectors[5+i];
            const float dx=feet.x-point.x,dy=feet.y-point.y;
            const float length=std::hypot(dx,dy);
            if (!std::isfinite(length) || !std::isfinite(point.z)) return {};
            if (length>0) {
                point.x+=dx/length*minimum;
                point.y+=dy/length*minimum;
            }
            point=project(point,std::max(.5f,band));
        }
        step.vectors[2]=feet;
        step.floats[2]=band;
        step.flags[0]=step.flags[3]=step.flags[4]=step.flags[14]=1;
    }
    const auto goal=step.vectors[1]=step.vectors[5+index];
    const float distance=std::hypot(feet.x-goal.x,feet.y-goal.y),band=step.floats[2];
    if (!std::isfinite(distance) || !std::isfinite(goal.z) || !std::isfinite(band) || band<0)
        return {};
    const bool last=!step.flags[15] && index==count-1;
    // WithinBand ignores elevation. Intermediate points use a wider
    // threshold, and the last non-looping point signals completion only.
    if (distance>(last ? band : std::max(1.5f,band))+.05f) {
        step.flags[3]=step.flags[4]=0;
        return {PathStep::moving,goal,distance-band,index,count};
    }
    if (last) return {PathStep::complete,goal,0,index,count};
    step.integers[5]=step.integers[6]=(index+1)%count;
    step.flags[3]=step.flags[4]=1;
    return {PathStep::reached,goal,0,index,count};
}

} // namespace dao::vita::adventure
