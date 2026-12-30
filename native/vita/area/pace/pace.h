#pragma once

#include "../bench.h"

namespace dao::vita::pace {
inline constexpr unsigned warmupFrames = 60, blocks = 10;
inline constexpr unsigned measuredFrames = blocks * graphicsSamples;
// The short benchmark turns for almost half the run. This longer walk
// travels far enough that a trailing companion must keep moving on each
// reversal. The unpaced comparison still uses its original route.
inline Input input(unsigned frame)
{
    Input in;
    if (frame < 72) in.forward = .625f;
    else if (frame < 144) in.forward = -.625f;
    else in.lookX = frame < 162 ? .8f : -.8f;
    return in;
}
inline constexpr const char columns[] =
    "run_id,platform,source,box3d_revision,area,collision_crc,dav_bytes,kernel,mode,width,height,"
    "block,samples,elapsed_us,thread_ticks,mean_us,median_us,p95_us,p99_us,worst_us,fps,low1_fps,"
    "over_33333,process_us,process_p99_us,work_us,movement_us,simulation_us,prepare_us,submit_us,"
    "wait_us,pace_us,gpu_us,draws,triangles,moves,distance,player_draws,blocked,companion,"
    "companion_moves,companion_distance,companion_draws,companion_blocked,neon_calls,presentations,"
    "intervals,missing,dropped,ready_us,ready_p95_us,presented_us,display_us,display_p99_us,vblanks,"
    "lost_vblanks,budget_bytes,pool_bytes,tail_bytes,worker_bytes,visible,full,full_pct,pending_max,"
    "read_bytes,loads,evictions,errors,arm_mhz,gpu_mhz,bus_mhz,xbar_mhz,battery_centi_c,battery_pct,"
    "end_arm_mhz,end_gpu_mhz,end_bus_mhz,end_xbar_mhz,end_battery_centi_c,end_battery_pct,peak_heap,"
    "heap_used,heap_free,free_blocks,largest_free,fragmentation_pct,user_free,cdram_free,phycont_free,"
    "allocations,requested_bytes,geometry_bytes,texture_bytes,target_bytes,staging_bytes,"
    "instance_bytes,status";

// The caller releases the previous scene first. The returned CSV includes
// the warm-up row, each block, and a summary of the measured frames only.
std::string benchmark(const Benchmark &, Renderer &, bool paced = true);

// A measured campaign run has a single live scene. The caller owns the
// simulation, area scripts and animation state for the entire sample.
struct LiveRun {
    const Scene &scene;
    std::function<void(Input)> tick;
    std::function<void(Frame &,float)> prepare;
};
std::string campaign(const Benchmark &, Renderer &, const LiveRun &);
} // namespace dao::vita::pace
