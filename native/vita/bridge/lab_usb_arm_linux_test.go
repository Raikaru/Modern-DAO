//go:build lab

package main

import (
	"bytes"
	"context"
	"net/netip"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
	"time"
)

// Two pipes stand in for the native USB serial adapter. No TCP endpoint,
// hardware, owner profile or real removable drive participates.
type usbTestPipe struct{ reader, writer *os.File }

func (p usbTestPipe) Read(b []byte) (int, error)  { return p.reader.Read(b[:min(127, len(b))]) }
func (p usbTestPipe) Write(b []byte) (int, error) { return p.writer.Write(b[:min(149, len(b))]) }
func (p usbTestPipe) Close() error                { return nil } // The test owns both pipes for all opens.
func (p usbTestPipe) SetDeadline(t time.Time) error {
	if err := p.reader.SetReadDeadline(t); err != nil {
		return err
	}
	return p.writer.SetWriteDeadline(t)
}

func (l *fixtureLab) usbNote(stage string) {
	l.Helper()
	end := time.Now().Add(5 * time.Second)
	for {
		b, _ := os.ReadFile(l.file(box + "/link-state.txt"))
		if string(b) == "DAO-USB-01 "+stage+"\n" {
			return
		}
		if time.Now().After(end) {
			l.Fatalf("wanted %s, observed %q", stage, b)
		}
		time.Sleep(10 * time.Millisecond)
	}
}

func (l *fixtureLab) startTestUSB() {
	l.Helper()
	l.put(box+"/usb-enabled.txt", []byte(usbEnabledText))
	l.runUSBWorker()
	l.usbNote("READY 00000000")
}

func (l *fixtureLab) runUSBWorker() {
	l.Helper()
	cmd := exec.Command(filepath.Join(l.root, "vc-host", "trailcompanion"))
	cmd.Dir = l.dir
	cmd.Stderr = os.Stderr
	stdin, e := cmd.StdinPipe()
	mustLab(l.T, e)
	stdout, e := cmd.StdoutPipe()
	mustLab(l.T, e)
	mustLab(l.T, cmd.Start())
	l.Cleanup(func() {
		os.WriteFile(l.file("stop-worker"), nil, 0600)
		stdin.Close()
		timeout := time.AfterFunc(5*time.Second, func() { cmd.Process.Kill() })
		defer timeout.Stop()
		if err := cmd.Wait(); err != nil && !l.Failed() {
			l.Error("fixture stop", err)
		}
		if l.exists("usb-started") {
			l.Error("fixture did not release USB on shutdown")
		}
	})
	l.d.endpoint = netip.MustParseAddrPort("127.0.0.1:0") // host report label only
	l.d.usb = &usbBus{open: func(ctx context.Context) (usbPort, error) {
		return usbTestPipe{stdout.(*os.File), stdin.(*os.File)}, nil
	}}
	l.m.usb = true
	l.m.dev = l.d
}

// A module installed on internal storage may see the card only after
// startup. A missing diagnostics directory must neither start the USB
// provider nor permanently suppress the first note when the card appears.
func TestLoopbackUSBLateCard(t *testing.T) {
	root := os.Getenv("TRAIL_LAB_FIXTURES")
	if os.Getenv("TRAIL_LAB_USB") != "1" || !filepath.IsAbs(root) {
		t.Skip("requires the ARM USB shell simulator")
	}
	l := &fixtureLab{T: t, dir: t.TempDir(), root: root, m: &labMachine{}}
	l.put("loopback-only", nil)
	l.runUSBWorker()
	until := time.Now().Add(5 * time.Second)
	for !l.exists("note-before-card") {
		if time.Now().After(until) {
			t.Fatal("worker did not try writing a note before card availability")
		}
		time.Sleep(10 * time.Millisecond)
	}
	if l.exists("usb-started") || l.exists(box+"/link-state.txt") {
		t.Fatal("opened USB or created a note without the test volume")
	}
	l.put(box+"/usb-enabled.txt", []byte(usbEnabledText))
	l.usbNote("PAIR-FILE 00000000")
	if l.exists("usb-started") {
		t.Fatal("provider started without a pairing")
	}
	l.d.key[0] = 1
	l.put(box+"/pair.bin", l.d.key[:])
	l.usbNote("READY 00000000")
	if _, err := l.d.check(t.Context()); err != nil {
		t.Fatal(err)
	}
	l.usbNote("VERIFIED 00000000")
}

// Hold each initial call separately. Without the pre-call notes a
// stalled provider would be indistinguishable from a missing worker.
func TestLoopbackUSBStartup(t *testing.T) {
	root := os.Getenv("TRAIL_LAB_FIXTURES")
	if os.Getenv("TRAIL_LAB_USB") != "1" || !filepath.IsAbs(root) {
		t.Skip("requires the ARM USB shell simulator")
	}
	l := &fixtureLab{T: t, dir: t.TempDir(), root: root, m: &labMachine{}}
	l.d.key[0] = 1
	l.put("loopback-only", nil)
	l.put(box+"/usb-enabled.txt", []byte(usbEnabledText))
	l.put(box+"/pair.bin", l.d.key[:])
	l.put("hold-warmup", nil)
	l.put("hold-query", nil)
	l.put("hold-start", nil)
	l.runUSBWorker()
	l.usbNote("THREAD 00000000")
	l.remove("hold-warmup")
	l.usbNote("QUERY 00000000")
	l.remove("hold-query")
	l.usbNote("STARTING 00000000")
	if l.exists("usb-started") {
		t.Fatal("claimed USB before the provider replied")
	}
	l.remove("hold-start")
	l.usbNote("READY 00000000")
	_, err := l.d.check(t.Context())
	mustLab(t, err)
	l.usbNote("VERIFIED 00000000")
}

func TestLoopbackUSB(t *testing.T) {
	if os.Getenv("TRAIL_LAB_USB") != "1" {
		t.Skip("opt-in USB simulation")
	}
	l := newFixture(t)
	ctx := t.Context()
	flags, err := l.d.check(ctx)
	mustLab(t, err)
	if flags != hasTitle|hasPacks|hasPower {
		t.Fatal("USB initial state", flags)
	}
	l.usbNote("VERIFIED 00000000")
	l.put("on-battery", nil)
	flags, err = l.d.check(ctx)
	mustLab(t, err)
	if flags != hasTitle|hasPacks|hasUSBReserve || flags.ready() != nil {
		t.Fatal("battery reserve", flags)
	}
	for _, marker := range []string{"battery-error", "battery-low"} {
		l.put(marker, nil)
		flags, err = l.d.check(ctx)
		mustLab(t, err)
		if flags.ready() != powerRequired || l.d.ensure(ctx, l.b) != powerRequired || l.exists("launch") {
			t.Fatal("a USB cable must not imply charging")
		}
		l.remove(marker)
	}
	l.remove("on-battery")
	l.remove(box + "/usb-enabled.txt")
	l.usbNote("DISABLED 00000000")
	if l.exists("usb-started") {
		t.Fatal("USB still owned without consent")
	}
	l.put("usb-occupied", nil)
	l.put(box+"/usb-enabled.txt", []byte(usbEnabledText))
	l.usbNote("PROVIDER 00000001")
	if l.exists("usb-started") {
		t.Fatal("claimed another provider's active session")
	}
	l.put("usb-unavailable", nil)
	l.remove("usb-occupied")
	l.usbNote("PROVIDER fffffffc")
	l.put("usb-start-failure", nil)
	l.remove("usb-unavailable")
	l.usbNote("START fffffffe")
	l.put("usb-disconnected", nil)
	l.remove("usb-start-failure")
	l.usbNote("CABLE 00000000")
	l.remove("usb-disconnected")
	l.usbNote("READY 00000000")
	l.put("usb-stop-failure", nil)
	l.remove(box + "/usb-enabled.txt")
	l.usbNote("STOP fffffffb")
	l.remove("usb-stop-failure")
	l.usbNote("DISABLED 00000000")
	if l.exists("usb-started") {
		t.Fatal("failed to retry USB release after a transient error")
	}
	l.put(box+"/usb-enabled.txt", []byte(usbEnabledText))
	l.usbNote("READY 00000000")
	// Stop sending in the middle of a record. A fresh OPEN must select a
	// new session, even with the same physical serial handle.
	raw, err := l.d.usb.connect(ctx)
	mustLab(t, err)
	if _, err = raw.Write([]byte("DAO")); err != nil {
		t.Fatal(err)
	}
	mustLab(t, raw.Close())
	_, err = l.d.check(ctx)
	mustLab(t, err)
	wrong := l.d
	wrong.key[0] ^= 7
	if _, err = wrong.check(ctx); err == nil {
		t.Fatal("wrong USB pairing accepted")
	}
	l.usbNote("RECORD 00000000")
	_, err = l.d.check(ctx)
	mustLab(t, err)
	// Interrupt a transfer and verify the installed copy before retrying.
	c, err := l.d.call(ctx, ensureLab, certificate(l.b))
	mustLab(t, err)
	if c.result() != sendBuild {
		t.Fatal("expected an incoming build")
	}
	mustLab(t, c.send(l.b.Self[:1024]))
	c.close()
	_, err = l.d.check(ctx)
	mustLab(t, err)
	if !bytes.Equal(l.get(appSelf), l.a.Self) || l.exists(appRoot+"/qa-incoming.bin") {
		t.Fatal("interruption left a partial candidate")
	}
	mustLab(t, l.d.ensure(ctx, l.b))
	if !bytes.Equal(l.get(appSelf), l.b.Self) {
		t.Fatal("retry did not install exact signed bytes")
	}
	t.Log("USB simulator verified consent, battery policy, replug, interrupted record, authentication and recovery")
}
