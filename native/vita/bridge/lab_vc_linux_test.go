//go:build lab && linux

package main

import (
	"bytes"
	"context"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
	"time"
)

func TestCardConfigRejectsLinks(t *testing.T) {
	root := t.TempDir()
	drive, err := os.OpenRoot(root)
	mustLab(t, err)
	defer drive.Close()
	mustLab(t, os.Mkdir(filepath.Join(root, "unrelated"), 0700))
	mustLab(t, os.Symlink("unrelated", filepath.Join(root, "tai")))
	if vcCardConfig(drive) != "unknown" {
		t.Fatal("followed a linked directory")
	}
	mustLab(t, os.Remove(filepath.Join(root, "tai")))
	mustLab(t, os.Mkdir(filepath.Join(root, "tai"), 0700))
	mustLab(t, os.Symlink("unrelated", filepath.Join(root, "tai", "config.txt")))
	if vcCardConfig(drive) != "unknown" {
		t.Fatal("followed a linked file")
	}
}

func (l *fixtureLab) startStock() {
	l.Helper()
	label := []byte("DAQ stock simulation fixture 00000001\n")
	l.put(vcFiles[vcStation].path, label)
	command := exec.Command(filepath.Join(l.root, "harness", "start"))
	command.Dir = l.dir
	command.Stderr = os.Stderr
	in, err := command.StdinPipe()
	mustLab(l.T, err)
	out, err := command.StdoutPipe()
	mustLab(l.T, err)
	mustLab(l.T, command.Start())
	l.Cleanup(func() {
		in.Close()
		guard := time.AfterFunc(5*time.Second, func() { command.Process.Kill() })
		defer guard.Stop()
		if err := command.Wait(); err != nil && !l.Failed() {
			l.Error("reference fixture", err)
		}
	})
	bus := &usbBus{open: func(context.Context) (usbPort, error) {
		return usbTestPipe{out.(*os.File), in.(*os.File)}, nil
	}}
	l.m.usb, l.m.areaChecked = true, true
	l.m.dev = &vcDevice{bus: bus, pub: l.m.pub, station: label, platform: "host",
		known: map[string]bool{hexDigest(l.a.Self): true, hexDigest(l.b.Self): true}}
}

func TestStockReference(t *testing.T) {
	if os.Getenv("TRAIL_LAB_STOCK") != "1" {
		t.Skip("needs unmodified stock USB source and test harness")
	}
	l := newFixture(t)
	d := l.m.dev.(*vcDevice)
	ctx := t.Context()
	flags, err := d.check(ctx)
	mustLab(t, err)
	if flags != hasTitle|hasPacks|checksPowerInApp || flags.ready() != nil {
		t.Fatal("unexpected stock flags", flags)
	}
	l.put("bad-version", nil)
	if _, err = d.check(ctx); err != errVCVersion {
		t.Fatal("different version", err)
	}
	l.remove("bad-version")
	l.put(vcFiles[vcStation].path, []byte("unrelated"))
	if _, err = d.check(ctx); err != errVCStation {
		t.Fatal("other card accepted", err)
	}
	l.put(vcFiles[vcStation].path, d.station)
	l.put(vcFiles[vcPaused].path, []byte("PAUSED\n"))
	if err = d.ensure(ctx, l.a); err != ownerPaused {
		t.Fatal("ignored pause", err)
	}
	mustLab(t, d.unpause(ctx))
	original := l.get(appSFO)
	l.put(appSFO, []byte("unrelated"))
	if err = d.ensure(ctx, l.b); err != errVCBlocked {
		t.Fatal("unknown metadata accepted", err)
	}
	l.put(appSFO, original)
	l.put(appSelf, bytes.Repeat([]byte{1}, 8192))
	if err = d.ensure(ctx, l.b); err != errVCBlocked || l.exists(vcFiles[vcCandidate].path) {
		t.Fatal("unknown program accepted", err)
	}
	l.put(appSelf, l.a.Self)
	incoming := vcFiles[vcCandidate].path
	l.put(incoming, []byte("unknown"))
	if err = d.ensure(ctx, l.b); err != errVCBlocked || string(l.get(incoming)) != "unknown" {
		t.Fatal("overwrote unrecognized incoming data", err)
	}
	l.remove(incoming)
	changed := *l.b
	changed.Self = bytes.Clone(changed.Self)
	changed.Self[4096] ^= 1
	if err = d.ensure(ctx, &changed); err != rejected {
		t.Fatal("unsigned change accepted")
	}
	l.put("reject-swap", nil)
	if err = d.ensure(ctx, l.b); err != ioFailure || !bytes.Equal(l.get(appSelf), l.a.Self) {
		t.Fatal("did not restore on rename refusal", err)
	}
	l.remove("reject-swap")
	mustLab(t, os.Rename(l.file(appSelf), l.file(vcFiles[vcBackup].path)))
	mustLab(t, d.ensure(ctx, l.b))
	if !bytes.Equal(l.get(appSelf), l.b.Self) || !bytes.Equal(l.get(vcFiles[vcBackup].path), l.a.Self) {
		t.Fatal("interrupted replacement not recovered")
	}
	mustLab(t, d.ensure(ctx, l.a))
	t.Log("upstream USB loop confirmed version, card selection, guard, two swaps and interrupted rename recovery")
}

func TestStockRestart(t *testing.T) {
	if os.Getenv("TRAIL_LAB_STOCK") != "1" {
		t.Skip("needs reference fixture")
	}
	l := newFixture(t)
	d := l.m.dev.(*vcDevice)
	d.proofs = t.TempDir()
	defer clear(d.known)
	delete(d.known, hexDigest(l.b.Self))
	mustLab(t, d.ensure(t.Context(), l.b))
	mustLab(t, d.ensure(t.Context(), l.a))
	// Reopen after pruning the full job. The only remaining proof for B
	// is its detached signature on the PC. Never trust just the file name.
	delete(d.known, hexDigest(l.b.Self))
	if !d.trusted(l.b.Self) {
		t.Fatal("could not verify previous image after cache prune")
	}
	path := filepath.Join(d.proofs, hexDigest(l.b.Self)+".sig")
	proof, err := os.ReadFile(path)
	mustLab(t, err)
	proof[len(proof)-1] ^= 1
	mustLab(t, saveFile(path, proof))
	if d.trusted(l.b.Self) {
		t.Fatal("accepted a changed signature")
	}
	if err := d.session(t.Context(), func(w *vcWire) error {
		_, err := d.knownFile(w, vcBackup)
		return err
	}); err != errVCBlocked {
		t.Fatal("accepted changed backup authorization", err)
	}
	mustLab(t, d.remember(l.b))
	delete(d.known, hexDigest(l.b.Self))
	if !d.trusted(l.b.Self) {
		t.Fatal("failed to refresh a signed proof")
	}
}

func TestStockStartup(t *testing.T) {
	if os.Getenv("TRAIL_LAB_STOCK") != "1" {
		t.Skip("needs reference fixture")
	}
	l := newFixture(t)
	l.m.probe = l.b
	l.complete(l.a)
	l.complete(l.b)
	mustLab(t, checkSetup(io.Discard, l.m.mount, "host", l.a, l.b, "", "", false))
	if err := checkSetup(io.Discard, l.m.mount, "host", l.a, l.b, "", "", true); err == nil {
		t.Fatal("stock USB evidence incorrectly passed an authenticated link check")
	}
	t.Log("two signed QA programs, six host launches, two images and two verified summaries")
}

func TestStockFrames(t *testing.T) {
	if os.Getenv("TRAIL_LAB_STOCK") != "1" {
		t.Skip("needs reference fixture")
	}
	l := newFixture(t)
	d := l.m.dev.(*vcDevice)
	err := d.session(t.Context(), func(w *vcWire) error {
		for _, n := range []int{1, 511, 512, 513, 5120, 10240, 61440, 65536, 65537, 2050176} {
			body := bytes.Repeat([]byte{byte(n + 1)}, n)
			if err := w.put(vcCandidate, body); err != nil {
				return err
			}
		}
		return w.remove(vcCandidate)
	})
	mustLab(t, err)
}

// Exercise an otherwise valid host scheduling gap after the provider
// has accepted the transfer. Its data timeout is five seconds.
type delayedVCWrite struct {
	usbPort
	delayed bool
}

func (p *delayedVCWrite) Write(data []byte) (int, error) {
	if !p.delayed && bytes.HasPrefix(data, []byte("delayed-test-data")) {
		p.delayed = true
		time.Sleep(200 * time.Millisecond)
	}
	return p.usbPort.Write(data)
}

func TestStockDelayedTransfer(t *testing.T) {
	if os.Getenv("TRAIL_LAB_STOCK") != "1" {
		t.Skip("needs reference fixture")
	}
	l := newFixture(t)
	d := l.m.dev.(*vcDevice)
	mustLab(t, d.session(t.Context(), func(w *vcWire) error {
		slow := &delayedVCWrite{usbPort: w.port}
		w.port = slow
		if err := w.put(vcCandidate, []byte("delayed-test-data")); err != nil {
			return err
		}
		if !slow.delayed {
			t.Fatal("missing scheduling gap")
		}
		return w.remove(vcCandidate)
	}))
}
