//go:build lab && amd64

package main

import (
	"context"
	"crypto/rand"
	"net/netip"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

// An opt-in test for the Windows worker under Wine. There is no access to
// the owner's stored pairing or machine. All files are disposable, and
// this test client can only contact the local simulated ARM services.
func TestLabWindowsPolling(t *testing.T) {
	root := os.Getenv("TRAIL_LAB_WINDOWS_FIXTURE")
	if root == "" {
		t.Skip("start the local ARM and Windows rehearsal")
	}
	if !filepath.IsAbs(root) {
		t.Fatal("expected an absolute test path")
	}
	markerFile, err := readSmall(filepath.Join(root, "loopback-only"), 64)
	if err != nil || string(markerFile) != "DAO Trail local test\n" {
		t.Fatal("missing test marker")
	}
	endpoint, err := netip.ParseAddrPort(os.Getenv("TRAIL_LAB_WINDOWS_ENDPOINT"))
	if err != nil || endpoint.Addr() != netip.MustParseAddr("127.0.0.1") || endpoint.Port() == 0 {
		t.Fatal("expected an ephemeral loopback endpoint")
	}
	kit, err := openKit(filepath.Join(root, "local-kit"))
	if err != nil {
		t.Fatal("kit validation failed")
	}
	mount, profile := filepath.Join(root, "mount"), filepath.Join(root, "profile")
	for _, dir := range []string{mount, profile} {
		if err = os.Mkdir(dir, 0700); err != nil {
			t.Fatal("use new test directories")
		}
	}
	if err = saveFile(filepath.Join(mount, "DAO-VITA-1.txt"), []byte(marker+"\n")); err != nil {
		t.Fatal("test marker")
	}
	// The DPAPI record requires a private address. Its placeholder address
	// is never used in a dial. The test talks to loopback exclusively.
	pair := labPair{Folder: mount, Address: netip.MustParseAddr("10.0.0.2")}
	rand.Read(pair.Key[:])
	name := filepath.Join(profile, "pair.dpapi")
	if err = storePair(name, pair); err != nil {
		t.Fatal(err)
	}
	saved, err := loadPair(name)
	if err != nil || saved != pair {
		t.Fatal("DPAPI round trip failed")
	}
	if err = saveFile(filepath.Join(root, "test-key.bin"), saved.Key[:]); err != nil {
		t.Fatal("test pairing")
	}
	var refused, interrupted atomic.Bool
	m := &labMachine{root: profile, mount: saved.Folder, pub: kit.pub, factory: kit.base, probe: kit.probe,
		dev: companion{endpoint: endpoint, key: saved.Key}, platform: "host", now: time.Now,
		progress: func(text string) {
			if !strings.HasPrefix(text, linkRefused.message()) {
				return
			}
			stage, observed := "observed-refusal", &refused
			if _, err := os.Stat(filepath.Join(root, "first-launch")); err == nil {
				stage, observed = "observed-interruption", &interrupted
			}
			if !observed.Swap(true) {
				if err := saveFile(filepath.Join(root, stage), []byte("refused\n")); err != nil {
					t.Error("could not record connection state")
				}
			}
		}}
	ctx, cancel := context.WithTimeout(t.Context(), 3*time.Minute)
	done := make(chan struct{})
	go func() { defer close(done); m.run(ctx) }()
	defer func() { cancel(); <-done }()
	watch := time.NewTicker(100 * time.Millisecond)
	defer watch.Stop()
	for {
		select {
		case <-ctx.Done():
			t.Fatal("worker did not complete the local rehearsal")
		case <-watch.C:
		}
		if _, err := os.Stat(filepath.Join(root, "verified-results")); err == nil {
			break
		}
	}
	cancel()
	<-done
	s, err := m.load()
	if err != nil || !refused.Load() || !interrupted.Load() || !s.Linked || !s.Ready || s.Hold || s.Current != nil ||
		len(s.Completed) != 3 || s.Completed[kit.base.ID] != "pass" || s.Completed[kit.probe.ID] != "pass" ||
		s.Good == kit.base.ID || s.Good == kit.probe.ID || s.Completed[s.Good] != "pass" {
		t.Fatal("unexpected final Windows state")
	}
	t.Log("Windows recovered from two loopback refusals and completed three verified batches without restarting")
}
