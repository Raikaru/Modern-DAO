package main

import (
	"strings"
	"testing"
)

func TestCampaignEvidence(t *testing.T) {
	id, release := strings.Repeat("7", 32), strings.Repeat("a", 32)
	command := "campaign-check " + release
	good := checkHeader + "\n" + id + ",host," + release + ",0,motion,4,11.640,PASS\n" + id + ",host," + release + ",1,script,712,1,FAIL\n"
	if b, bad, err := areaResponse([]byte(good), id, command, "host"); err != nil || bad || string(b) != good {
		t.Fatal("lost diagnostics", err)
	}
	for _, bad := range []string{
		strings.ReplaceAll(good, release, id), strings.ReplaceAll(good, ",host,", ",vita,"),
		strings.Replace(good, ",1,script,", ",0,script,", 1), strings.Replace(good, ",script,", ",user data,", 1),
		strings.Replace(good, ",712,", ",-1,", 1), strings.TrimSpace(good), good + "\n",
		strings.Replace(good, ",11.640,", ",NaN,", 1), strings.Replace(good, ",PASS", ",ok", 1),
	} {
		if _, _, err := areaResponse([]byte(bad), id, command, "host"); err == nil {
			t.Fatal("unverified campaign evidence")
		}
	}
	plan := "960 0 1 0 0 30,0,0,0,0,0"
	for _, cmd := range []string{command, "campaign-tour " + release + " " + plan, "campaign-photo " + release + " " + plan} {
		preset, p, ok := trailCommand(id, cmd)
		if !ok || p == nil || p.release != release {
			t.Fatal("missing release")
		}
		if got, ok := localCommand([]byte("DAOV1 "+id+" "+cmd+"\n"), id, preset); !ok || got != cmd {
			t.Fatal("replay command mismatch")
		}
	}
	for _, cmd := range []string{"campaign-check", command + " 1", "campaign-check " + strings.ToUpper(release),
		"campaign-check ../private", "campaign-tour " + plan, "campaign-photo " + release, "campaign-shot", "campaign-physics"} {
		if _, _, ok := trailCommand(id, cmd); ok {
			t.Fatal("unexpected preset", cmd)
		}
	}
}
