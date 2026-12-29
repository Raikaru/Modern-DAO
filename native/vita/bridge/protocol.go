package main

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net"
	"net/netip"
	"regexp"
	"strconv"
	"strings"
	"time"
)

var validID = regexp.MustCompile("^[a-f0-9]{32}$")
var validRevision = regexp.MustCompile("^([a-f0-9]{40}|unversioned)$")
var requestFile = regexp.MustCompile("^request-([a-f0-9]{32})-(standard|crowd|cloth|queries)\\.txt$")

func freshID() (string, error) {
	var buf [16]byte
	if _, err := rand.Read(buf[:]); err != nil {
		return "", err
	}
	return hex.EncodeToString(buf[:]), nil
}

const csvHeader = "run_id,pass,platform,box3d_revision,disable_simd,workload,iterations,items_per_iteration,finite,correct,elapsed_us,status"
const maxResponse = 65536

func validate(data []byte, id, preset, platform string) (int, error) {
	bad := errors.New("unexpected or incomplete device report")
	if len(data) > maxResponse || !validID.MatchString(id) {
		return 0, bad
	}
	lines := strings.Split(strings.TrimSuffix(string(data), "\n"), "\n")
	if len(lines) != 19 || lines[0] != csvHeader {
		return 0, bad
	}
	names := [6]string{"rays", "sweeps", "walking", "active", "sleeping", "cloth"}
	counts := [6]uint64{1024, 384, 384, 120, 120, 90}
	items := [6]uint64{1, 1, 1, 32, 32, 64}
	switch preset {
	case "queries":
		counts[0] = 4096
		counts[1] = 1536
		counts[2] = 1536
	case "crowd":
		items[3] = 128
		items[4] = 128
	case "cloth":
		items[5] = 256
	case "standard":
	default:
		return 0, bad
	}
	failed := 0
	revision, mode := "", ""
	for i, line := range lines[1:] {
		v := strings.Split(line, ",")
		if len(v) != 12 || v[0] != id || v[1] != strconv.Itoa(1+i/6) || v[2] != platform || v[5] != names[i%6] {
			return 0, bad
		}
		if i == 0 {
			revision = v[3]
			mode = v[4]
		}
		if !validRevision.MatchString(v[3]) || v[3] != revision || (mode != "0" && mode != "1") || v[4] != mode {
			return 0, bad
		}
		var n [5]uint64
		for j, val := range v[6:11] {
			x, err := strconv.ParseUint(val, 10, 52)
			if err != nil || len(val) > 15 || strconv.FormatUint(x, 10) != val {
				return 0, bad
			}
			n[j] = x
		}
		ok := n[0] > 0 && n[1] > 0 && n[2] == n[0] && n[3] == n[0] && n[4] > 0
		if ok {
			if v[11] != "PASS" || n[0] != counts[i%6] || n[1] != items[i%6] {
				return 0, bad
			}
		} else {
			if v[11] != "FAIL" {
				return 0, bad
			}
			failed++
		}
	}
	return failed, nil
}

type device struct {
	host netip.Addr
	pair string
}

func (d device) sample(id, preset string) ([]byte, error) {
	if !validID.MatchString(id) || !validID.MatchString(d.pair) || id == d.pair {
		return nil, errors.New("invalid test identifiers")
	}
	switch preset {
	case "queries", "standard", "cloth", "crowd", "ping":
	default:
		return nil, errors.New("unknown preset")
	}
	c, err := net.DialTimeout("tcp4", netip.AddrPortFrom(d.host, 32187).String(), 2500*time.Millisecond)
	if err != nil {
		return nil, err
	}
	defer c.Close()
	c.SetWriteDeadline(time.Now().Add(3 * time.Second))
	if _, err = fmt.Fprintf(c, "DAOB1 %s %s %s\n", d.pair, id, preset); err != nil {
		return nil, err
	}
	wait := 95 * time.Second
	if preset == "ping" {
		wait = 4 * time.Second
	}
	c.SetReadDeadline(time.Now().Add(wait))
	data, err := io.ReadAll(io.LimitReader(c, maxResponse+1))
	if err != nil {
		return nil, err
	}
	if len(data) == 0 || len(data) > maxResponse {
		return nil, errors.New("missing or oversized device response")
	}
	return data, nil
}

func (d device) ready(session string) bool {
	data, err := d.sample(session, "ping")
	return err == nil && string(data) == "READY DAOB1\n"
}
