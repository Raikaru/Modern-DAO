package main

import (
	"bytes"
	"errors"
	"image"
	"image/png"
	"io"
	"net"
	"net/netip"
	"regexp"
	"strconv"
	"strings"
	"time"
)

const areaHeader = "run_id,platform,box3d_revision,area,collision_crc,dav_bytes,workload,kernel,controllers," +
	"width,height,samples,mean_us,median_us,p95_us,p99_us,worst_us,fps,low1_fps,over_33333," +
	"movement_us,rays_us,rigid_us,cloth_us,simulation_us,prepare_us,submit_us,wait_us,gpu_us," +
	"draws,triangles,actors,shapes,bodies,particles,moves,grounded,blocked,rays,hits,contacts," +
	"triggers,finite,correct,digest,neon_calls,elapsed_us,thread_ticks," +
	"arm_mhz,gpu_mhz,bus_mhz,xbar_mhz,dram_mhz,battery_centi_c,battery_pct," +
	"end_arm_mhz,end_gpu_mhz,end_bus_mhz,end_xbar_mhz,end_battery_centi_c,end_battery_pct," +
	"peak_heap,heap_used,heap_free,free_blocks,largest_free,fragmentation_pct," +
	"user_free,cdram_free,phycont_free,allocations,requested_bytes," +
	"geometry_bytes,texture_bytes,target_bytes,staging_bytes,instance_bytes,status"

var trailNumber = regexp.MustCompile("^(?:-1(?:\\.000)?|[0-9]{1,19}(?:\\.[0-9]{3})?)$")
var trailStatus = regexp.MustCompile("^status (?:[0-9]|10) (?:forest|ruins|denerim) (?:[0-9]{1,2}|100)(?: (?:-1|[0-9]{1,12})){4}\n$")
var trailFailure = regexp.MustCompile("^failed [789]\n$")

func trailPreset(id, preset string) bool {
	return validID.MatchString(id) && areaRequest.MatchString("area-request-"+id+"-"+preset+".txt")
}

func (d device) trailLine(id, command string) (string, string, bool) {
	if id == d.pair || !validID.MatchString(id) || !validID.MatchString(d.pair) {
		return "", "", false
	}
	preset, _, ok := trailCommand(id, command)
	if command == "ping" {
		preset = command
	} else if !ok {
		return "", "", false
	}
	line := "DAOV1 " + d.pair + " " + id + " " + command + "\n"
	return line, preset, len(line) < trialLineLimit
}

func (d device) trail(id, command string) ([]byte, error) {
	line, preset, ok := d.trailLine(id, command)
	if !ok {
		return nil, errors.New("invalid area request")
	}
	c, err := net.DialTimeout("tcp4", netip.AddrPortFrom(d.host, 32187).String(), 2500*time.Millisecond)
	if err != nil {
		return nil, err
	}
	defer c.Close()
	c.SetWriteDeadline(time.Now().Add(3 * time.Second))
	if _, err = io.WriteString(c, line); err != nil {
		return nil, err
	}
	wait := 6 * time.Minute
	limit := int64(maxResponse)
	if trailImage(preset) {
		limit = maxImage
	}
	if preset == "ping" {
		wait = 4 * time.Second
		limit = 32
	}
	c.SetReadDeadline(time.Now().Add(wait))
	data, err := io.ReadAll(io.LimitReader(c, limit+1))
	if err != nil {
		return nil, err
	}
	if len(data) == 0 || int64(len(data)) > limit {
		return nil, errors.New("missing or oversized area response")
	}
	return data, nil
}

func (d device) areaReady(session string) bool {
	data, err := d.trail(session, "ping")
	return err == nil && string(data) == "READY DAOV1\n"
}

func areaCSV(data []byte, id, area, platform string, video bool) bool {
	if len(data) > maxResponse || !bytes.HasSuffix(data, []byte{'\n'}) {
		return false
	}
	rows := strings.Split(strings.TrimSuffix(string(data), "\n"), "\n")
	variants := 1
	if platform == "vita" {
		variants = 2
	}
	expected := 10 * variants
	if video {
		expected = 3
	}
	if len(rows) != expected+1 || rows[0] != areaHeader {
		return false
	}
	count := strings.Count(areaHeader, ",") + 1
	identity := ""
	for i, line := range rows[1:] {
		fields := strings.Split(line, ",")
		if len(fields) != count || fields[0] != id || fields[1] != platform ||
			!validRevision.MatchString(fields[2]) || fields[3] != area {
			return false
		}
		key := strings.Join(fields[2:6], ",")
		if i == 0 {
			identity = key
		}
		if key != identity {
			return false
		}
		end := fields[count-1]
		if end != "PASS" && end != "FAIL" {
			return false
		}
		for j := 4; j < count-1; j++ {
			if j != 6 && j != 7 && !trailNumber.MatchString(fields[j]) {
				return false
			}
		}
		kernel := "scalar"
		if variants == 2 && (video || i%2 == 1) {
			kernel = "neon"
		}
		if fields[7] != kernel {
			return false
		}
		if video {
			widths := [...]string{"960", "720", "480"}
			heights := [...]string{"544", "408", "272"}
			if fields[6] != "render" || fields[8] != "1" || fields[9] != widths[i] ||
				fields[10] != heights[i] || fields[11] != "180" {
				return false
			}
		} else {
			mode := "motion"
			if i/variants >= 5 {
				mode = "mixed"
			}
			controllers := [...]int{1, 4, 16, 32, 64}
			n := controllers[(i/variants)%5]
			if fields[6] != mode || fields[8] != strconv.Itoa(n) || fields[9] != "0" || fields[10] != "0" ||
				fields[11] != "96" {
				return false
			}
		}
	}
	return true
}

func areaResponse(data []byte, id, command, platform string) ([]byte, bool, error) {
	bad := errors.New("invalid or incomplete DAO Trail response")
	preset, plan, ok := trailCommand(id, command)
	if !ok || (platform != "vita" && platform != "host") {
		return nil, false, bad
	}
	prefix := []byte("DAOV1 " + id + " " + platform + " ")
	if bytes.HasPrefix(data, prefix) {
		body := data[len(prefix):]
		if trailFailure.Match(body) {
			return data, true, nil
		}
		if preset == "status" && trailStatus.Match(body) {
			return data, false, nil
		}
		if trailImage(preset) {
			header := []byte(preset + " 960 544\n")
			if !bytes.HasPrefix(body, header) || len(body) != len(header)+960*544*4 {
				return nil, false, bad
			}
			pix := body[len(header):]
			for i := 3; i < len(pix); i += 4 {
				pix[i] = 255
			}
			screen := &image.RGBA{Pix: pix, Stride: 960 * 4, Rect: image.Rect(0, 0, 960, 544)}
			var buffer bytes.Buffer
			if err := png.Encode(&buffer, screen); err != nil {
				return nil, false, err
			}
			return buffer.Bytes(), false, nil
		}
		return nil, false, bad
	}
	area, action, _ := strings.Cut(preset, "-")
	if preset == "campaign-check" && checkCSV(data, id, plan.release, platform) {
		return data, false, nil
	}
	if (action == "pace" || action == "tour") && paceCSV(data, id, area, platform, plan) {
		return data, false, nil
	}
	if (action == "render" || action == "physics") && areaCSV(data, id, area, platform, action == "render") {
		return data, false, nil
	}
	return nil, false, bad
}

// Campaign diagnostics carry numeric observations only. Reject free-form
// strings, save contents, duplicate rows, and another release's report.
const checkHeader = "run_id,platform,release,sequence,kind,code,value,status"

func checkCSV(data []byte, id, release, platform string) bool {
	if len(data) > maxResponse || !bytes.HasSuffix(data, []byte{'\n'}) {
		return false
	}
	rows := strings.Split(string(data[:len(data)-1]), "\n")
	if len(rows) < 2 || len(rows) > 513 || rows[0] != checkHeader {
		return false
	}
	for i, row := range rows[1:] {
		f := strings.Split(row, ",")
		if len(f) != 8 || f[0] != id || f[1] != platform || f[2] != release || f[3] != strconv.Itoa(i) ||
			!trailNumber.MatchString(f[6]) || (f[7] != "PASS" && f[7] != "FAIL") {
			return false
		}
		switch f[4] {
		case "world", "party", "script", "dialog", "motion", "render", "memory", "clock", "timing", "error":
		default:
			return false
		}
		if _, ok := decimal(f[5], 0, 65535); !ok {
			return false
		}
	}
	return true
}
