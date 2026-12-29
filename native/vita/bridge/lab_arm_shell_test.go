//go:build lab && linux

package main

import (
	"bufio"
	"context"
	"crypto/rand"
	"net/netip"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// Opt in only with the ARM Linux adapter. These cases exercise module.c
// on a simulated shell. They cannot establish firmware compatibility.
func TestLoopbackARMStartup(t *testing.T) {
	root := os.Getenv("TRAIL_LAB_FIXTURES")
	if os.Getenv("TRAIL_LAB_ARM_SHELL") != "1" || !filepath.IsAbs(root) {
		t.Skip("requires the ARM Linux shell simulator")
	}
	adapter := filepath.Join(root, "vc-host", "trailcompanion")
	for _, test := range []struct{ name, want string }{
		{"fail-create", "THREAD-CREATE fffffffe"},
		{"fail-start", "THREAD-START fffffffd"},
	} {
		t.Run(test.name, func(t *testing.T) {
			dir := t.TempDir()
			putLab(t, filepath.Join(dir, "loopback-only"), nil)
			putLab(t, filepath.Join(dir, test.name), nil)
			putLab(t, filepath.Join(dir, box, "pair.bin"), make([]byte, 32))
			ctx, cancel := context.WithTimeout(t.Context(), 5*time.Second)
			defer cancel()
			cmd := exec.CommandContext(ctx, adapter)
			cmd.Dir = dir
			if err := cmd.Run(); err == nil || cmd.ProcessState == nil || cmd.ProcessState.ExitCode() != 2 {
				t.Fatal("worker failed to report startup error", err)
			}
			if string(getLab(t, filepath.Join(dir, box, "link-state.txt"))) != "DAO-LINK-02 "+test.want+"\n" {
				t.Fatal("incorrect startup note")
			}
		})
	}
	ctx, cancel := context.WithTimeout(t.Context(), 40*time.Second)
	defer cancel()
	l := fixtureLab{T: t, dir: t.TempDir()}
	l.put("loopback-only", nil)
	l.put(box+"/pair.bin", nil)
	rand.Read(l.d.key[:])
	cmd := exec.CommandContext(ctx, adapter)
	cmd.Dir = l.dir
	pipe, err := cmd.StdoutPipe()
	mustLab(t, err)
	cmd.Stderr = os.Stderr
	mustLab(t, cmd.Start())
	defer func() {
		if cmd.ProcessState == nil {
			cmd.Process.Kill()
			cmd.Wait()
		}
	}()
	waitNote := func(want string) {
		t.Helper()
		until := time.Now().Add(4 * time.Second)
		for {
			data, _ := os.ReadFile(l.file(box + "/link-state.txt"))
			if string(data) == "DAO-LINK-02 "+want+"\n" {
				return
			}
			if time.Now().After(until) {
				t.Fatalf("waiting for %s, latest %q", want, data)
			}
			time.Sleep(10 * time.Millisecond)
		}
	}
	waitNote("PAIR-FILE 00000000")
	// Each step clears just one obstacle, so a startup that permanently
	// stops retrying or silently accepts invalid addresses fails here.
	var last string
	for _, stage := range []struct{ file, want string }{
		{"netctl-pending", "NETCTL fffffffb"},
		{"wifi-off", "WIFI 00000000"},
		{"no-ip", "IP-INFO fffffffa"},
		{"public-ip", "PRIVATE-LAN 00000001"},
		{"no-socket", "SOCKET fffffff9"},
		{"block-mode", "NONBLOCK 00000000"},
		{"fail-bind", "BIND fffffff8"},
		{"fail-listen", "LISTEN fffffff7"},
	} {
		l.put(stage.file, nil)
		if last == "" {
			l.put(box+"/pair.bin", l.d.key[:])
		} else {
			l.remove(last)
		}
		waitNote(stage.want)
		last = stage.file
	}
	l.remove(last)
	waitNote("READY 00000000")
	line, err := bufio.NewReader(pipe).ReadString('\n')
	mustLab(t, err)
	l.d.endpoint = netip.MustParseAddrPort("127.0.0.1:" + strings.TrimSpace(line))
	l.put("public-client", nil)
	if _, err := l.d.check(ctx); err == nil {
		t.Fatal("unexpected public peer accepted")
	}
	l.remove("public-client")
	l.put("rng-busy", nil)
	if _, err := l.d.check(ctx); err == nil {
		t.Fatal("unexpected receipt without random bytes")
	}
	waitNote("RANDOM 00000000")
	l.remove("rng-busy")
	flags, err := l.d.check(ctx)
	mustLab(t, err)
	if flags != hasPower {
		t.Fatal("unexpected fixture state", flags)
	}
	waitNote("VERIFIED 00000000")
	l.put("wifi-off", nil)
	waitNote("WIFI 00000000")
	l.put("numeric-errno", nil)
	l.remove("wifi-off")
	waitNote("READY 00000000")
	l.put("app-query-failed", nil)
	flags, err = l.d.check(ctx)
	mustLab(t, err)
	if flags != hasPower|isBusy {
		t.Fatal("app query must block launch", flags)
	}
	waitNote("VERIFIED 00000000")
	l.put("stop-worker", nil)
	mustLab(t, cmd.Wait())
}
