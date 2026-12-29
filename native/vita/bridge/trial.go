package main

import (
	"hash/crc32"
	"strconv"
	"strings"
)

const trialLineLimit = 1536 // exclusive, including the final LF

// Only the original request line contains the movement sequence. Keep the
// exact numeric fields needed to check every row of a returned tour.
type trialPlan struct {
	release                string
	width, height, budget  string
	kernel, cadence, limit string
	crc                    string
}

func requiresPlan(preset string) bool {
	return preset == "campaign-check" || strings.HasSuffix(preset, "-tour") || strings.HasSuffix(preset, "-photo")
}

func decimal(s string, low, high int) (int, bool) {
	n, err := strconv.Atoi(s)
	return n, err == nil && n >= low && n <= high && strconv.Itoa(n) == s
}

func parseTrial(raw string) (*trialPlan, bool) {
	if len(raw) >= trialLineLimit {
		return nil, false
	}
	fields := strings.Split(raw, " ")
	if len(fields) < 6 || len(fields) > 5+32 {
		return nil, false
	}
	height := ""
	switch fields[0] {
	case "960":
		height = "544"
	case "720":
		height = "408"
	case "480":
		height = "272"
	default:
		return nil, false
	}
	pool, ok := decimal(fields[1], 0, 16)
	if !ok || pool%4 != 0 {
		return nil, false
	}
	if _, ok := decimal(fields[2], 0, 1); !ok {
		return nil, false
	}
	if _, ok := decimal(fields[3], 0, 1); !ok {
		return nil, false
	}
	if _, ok := decimal(fields[4], 0, 12); !ok {
		return nil, false
	}
	remaining := 1800
	for _, segment := range fields[5:] {
		parts := strings.Split(segment, ",")
		if len(parts) != 6 {
			return nil, false
		}
		ticks, ok := decimal(parts[0], 1, remaining)
		if !ok {
			return nil, false
		}
		remaining -= ticks
		for _, axis := range parts[1:] {
			if _, ok := decimal(axis, -1000, 1000); !ok {
				return nil, false
			}
		}
	}
	return &trialPlan{
		width: fields[0], height: height, budget: strconv.Itoa(pool << 20),
		kernel: fields[2], cadence: fields[3], limit: fields[4],
		crc: strconv.FormatUint(uint64(crc32.ChecksumIEEE([]byte(raw))), 10),
	}, true
}

// Return the filename-safe preset separately from the validated plan.
// Validate the same bytes at selection, transmission and reply matching.
func trailCommand(id, command string) (string, *trialPlan, bool) {
	preset, raw, extra := strings.Cut(command, " ")
	if !trailPreset(id, preset) {
		return "", nil, false
	}
	if !requiresPlan(preset) {
		return preset, nil, !extra
	}
	if strings.HasPrefix(preset, "campaign-") {
		release, tail, hasPlan := strings.Cut(raw, " ")
		if !validID.MatchString(release) {
			return "", nil, false
		}
		if preset == "campaign-check" {
			return preset, &trialPlan{release: release}, !hasPlan
		}
		plan, ok := parseTrial(tail)
		if !ok {
			return "", nil, false
		}
		plan.release = release
		return preset, plan, true
	}
	plan, ok := parseTrial(raw)
	return preset, plan, ok
}

func localCommand(data []byte, id, preset string) (string, bool) {
	if !trailPreset(id, preset) {
		return "", false
	}
	prefix := "DAOV1 " + id + " "
	if !requiresPlan(preset) {
		// Preserve the 1.00 and 1.01 preset size and line-ending rules.
		return preset, len(data) <= 96 && strings.TrimSpace(string(data)) == prefix+preset
	}
	if len(data) == 0 || len(data) >= trialLineLimit || data[len(data)-1] != '\n' {
		return "", false
	}
	command, found := strings.CutPrefix(string(data[:len(data)-1]), prefix)
	name, _, ok := trailCommand(id, command)
	return command, found && ok && name == preset
}

func (p *trialPlan) matches(row []string, platform string) bool {
	kernel := "scalar"
	if platform == "vita" && p.kernel == "1" {
		kernel = "neon"
	}
	const budgetColumn = 56
	// The host dry run can omit texture allocation entirely.
	budget := row[budgetColumn]
	extra := row[len(row)-9:] // Eight additional columns followed by status.
	return row[7] == kernel && row[9] == p.width && row[10] == p.height &&
		(budget == p.budget || (platform == "host" && budget == "0")) &&
		extra[0] == p.crc && extra[1] == p.cadence && extra[2] == p.limit && extra[7] == "102"
}
