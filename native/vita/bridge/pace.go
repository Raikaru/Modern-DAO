package main

import (
	"bytes"
	"strconv"
	"strings"
)

// Preserve telemetry for incomplete presentations and incorrect workloads.
// Scoring is separate from checking that the device sent the requested data.
const paceColumns = "run_id,platform,source,box3d_revision,area,collision_crc,dav_bytes,kernel,mode,width,height," +
	"block,samples,elapsed_us,thread_ticks,mean_us,median_us,p95_us,p99_us,worst_us,fps,low1_fps," +
	"over_33333,process_us,process_p99_us,work_us,movement_us,simulation_us,prepare_us,submit_us," +
	"wait_us,pace_us,gpu_us,draws,triangles,moves,distance,player_draws,blocked,companion," +
	"companion_moves,companion_distance,companion_draws,companion_blocked,neon_calls,presentations," +
	"intervals,missing,dropped,ready_us,ready_p95_us,presented_us,display_us,display_p99_us,vblanks," +
	"lost_vblanks,budget_bytes,pool_bytes,tail_bytes,worker_bytes,visible,full,full_pct,pending_max," +
	"read_bytes,loads,evictions,errors,arm_mhz,gpu_mhz,bus_mhz,xbar_mhz,battery_centi_c,battery_pct," +
	"end_arm_mhz,end_gpu_mhz,end_bus_mhz,end_xbar_mhz,end_battery_centi_c,end_battery_pct,peak_heap," +
	"heap_used,heap_free,free_blocks,largest_free,fragmentation_pct,user_free,cdram_free,phycont_free," +
	"allocations,requested_bytes,geometry_bytes,texture_bytes,target_bytes,staging_bytes," +
	"instance_bytes,"

const paceHeader = paceColumns + "status"
const tourHeader = paceColumns + "plan_crc,display_pacer,actor_limit,residents,resident_draws," +
	"resident_updates,contacts_drawn,revision,status"

func paceCSV(data []byte, id, area, platform string, plan *trialPlan) bool {
	if len(data) > maxResponse || !bytes.HasSuffix(data, []byte{'\n'}) {
		return false
	}
	rows := strings.Split(strings.TrimSuffix(string(data), "\n"), "\n")
	header := paceHeader
	if plan != nil {
		header = tourHeader
	}
	if len(rows) != 13 || rows[0] != header {
		return false
	}
	count := strings.Count(header, ",") + 1
	identity := ""
	for i, line := range rows[1:] {
		v := strings.Split(line, ",")
		if len(v) != count || v[0] != id || v[1] != platform || (v[2] != "display" && v[2] != "process") ||
			!validRevision.MatchString(v[3]) || v[4] != area ||
			(v[7] != "neon" && v[7] != "scalar") || v[8] != "paced" {
			return false
		}
		if platform == "host" && v[2] != "process" {
			return false
		}
		if plan != nil {
			if !plan.matches(v, platform) {
				return false
			}
		} else if v[9] != "960" || v[10] != "544" || (platform == "vita" && v[7] != "neon") {
			return false
		}
		key := strings.Join(v[3:8], ",")
		if i == 0 {
			identity = key
		}
		if key != identity {
			return false
		}
		label, frames := strconv.Itoa(i), "180"
		switch i {
		case 0:
			label, frames = "warmup", "60"
		case 11:
			label, frames = "total", "1800"
		}
		if v[11] != label || v[12] != frames || (v[count-1] != "PASS" && v[count-1] != "FAIL") {
			return false
		}
		for j := 5; j < count-1; j++ {
			if j == 7 || j == 8 || j == 11 {
				continue
			}
			if !trailNumber.MatchString(v[j]) {
				return false
			}
		}
	}
	return true
}
