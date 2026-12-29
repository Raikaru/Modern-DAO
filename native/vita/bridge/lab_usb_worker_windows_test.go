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

	"golang.org/x/sys/windows"
)

// The Python test creates a dedicated, previously absent Wine mapping
// to an isolated pseudo-terminal. This fixture never calls SetupAPI.
// It is compiled in a test binary only.
func TestLabWindowsUSB(t *testing.T) {
	root := os.Getenv("TRAIL_LAB_WINDOWS_USB")
	if root == "" {
		t.Skip("isolated Wine serial rehearsal")
	}
	file := func(name string) string { return filepath.Join(root, name) }
	markerFile, err := readSmall(file("loopback-only"), 64)
	if !filepath.IsAbs(root) || err != nil || string(markerFile) != "DAO Trail isolated USB test\n" ||
		os.Getenv("TRAIL_LAB_WINE_PTY") != "simulated COM71" {
		t.Fatal("missing USB simulation fixture")
	}
	open := openKit
	if stockEdition {
		open = openStockKit
	}
	kit, err := open(file("local-kit"))
	if err != nil {
		t.Fatal("invalid test kit")
	}
	mount, profile := file("mount"), file("profile")
	for _, d := range []string{mount, profile} {
		if os.Mkdir(d, 0700) != nil {
			t.Fatal("need a new USB test directory")
		}
	}
	if saveFile(file("mount/DAO-VITA-1.txt"), []byte(marker+"\n")) != nil {
		t.Fatal("marker")
	}
	pair := labPair{Folder: mount, USB: true}
	rand.Read(pair.Key[:])
	name := file("profile/pair-usb.dpapi")
	if err = storePair(name, pair); err != nil {
		t.Fatal(err)
	}
	restored, err := loadPair(name)
	if err != nil || restored != pair {
		t.Fatal("USB pending profile")
	}
	fixture := pair.Key[:]
	if stockEdition {
		fixture = vcLabel(pair)
	}
	if err = saveFile(file("test-label.bin"), fixture); err != nil {
		t.Fatal("local fixture pairing")
	}
	pair.USBReady = true
	pair.USBAreaChecked = true
	if stockEdition {
		pair.CardConfig = "absent"
	}
	if err = storePair(name, pair); err != nil {
		t.Fatal(err)
	}
	saved, err := loadPair(name)
	if err != nil || saved != pair {
		t.Fatal("USB ready profile")
	}

	exists := func(name string) bool { _, e := os.Stat(file(name)); return e == nil }
	opens := 0
	bus := &usbBus{open: func(ctx context.Context) (usbPort, error) {
		if !exists("port-attached") {
			return nil, errUSBAbsent
		}
		handle, e := windows.CreateFile(windows.StringToUTF16Ptr("\\\\.\\COM71"), windows.GENERIC_READ|windows.GENERIC_WRITE, 0, nil, windows.OPEN_EXISTING, windows.FILE_FLAG_OVERLAPPED, 0)
		if e != nil {
			return nil, errUSBDriver
		}
		if configureVitaCOM(handle) != nil {
			windows.CloseHandle(handle)
			return nil, errUSBDriver
		}
		opens++
		return newUSBHandle(handle)
	}}
	defer bus.close()
	var waiting, verified, lost atomic.Bool
	observed := func(message string) {
		if strings.HasPrefix(message, errUSBAbsent.Error()) && !waiting.Swap(true) {
			if saveFile(file("observed-absence"), []byte("waiting\n")) != nil {
				t.Error("record initial wait")
			}
		}
		if strings.HasPrefix(message, errUSBLost.Error()) && !lost.Swap(true) {
			if saveFile(file("observed-interruption"), []byte("reopen\n")) != nil {
				t.Error("record replug")
			}
		}
	}
	// The loopback label makes this fixture demand host receipts. The USB
	// bus has no network fallback and no listening socket.
	d := companion{key: saved.Key, usb: bus, endpoint: netip.MustParseAddrPort("127.0.0.1:0")}
	m := &labMachine{root: profile, mount: mount, pub: kit.pub, factory: kit.base, probe: kit.probe,
		dev: d, platform: "host", now: time.Now, progress: observed, usb: true, areaChecked: saved.USBAreaChecked,
		contact: func(ok bool) {
			if ok {
				verified.Store(true)
			}
		}}
	if stockEdition {
		m.dev, err = m.stockDevice(bus, saved)
		if err != nil {
			t.Fatal(err)
		}
	}
	ctx, cancel := context.WithTimeout(t.Context(), 7*time.Minute)
	done := make(chan struct{})
	go func() { defer close(done); m.run(ctx) }()
	defer func() { cancel(); <-done }()
	for !exists("verified-results") {
		select {
		case <-ctx.Done():
			t.Fatal("USB rehearsal timed out")
		case <-time.After(100 * time.Millisecond):
		}
	}
	cancel()
	<-done
	s, err := m.load()
	if err != nil || !s.USBLinked || !s.USBStaged || !s.USBAreaChecked || !s.Linked || !s.Ready || s.Current != nil || s.Hold ||
		!waiting.Load() || !verified.Load() || !lost.Load() || opens < 2 ||
		len(s.Completed) != 3 || s.Completed[kit.base.ID] != "pass" || s.Completed[kit.probe.ID] != "pass" ||
		s.Good == kit.base.ID || s.Good == kit.probe.ID || s.Completed[s.Good] != "pass" {
		t.Fatal("unexpected final USB state")
	}
	t.Log("Windows serial worker recovered after a dropped reply and verified all three batches")
}
