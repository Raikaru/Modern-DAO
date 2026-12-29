//go:build lab

package main

import (
	"bytes"
	"encoding/hex"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"

	"dao.local/vita/bridge/qapack"
)

type usbFixture struct {
	root, dir string
	kit       *labKit
	key       [32]byte
	wifi      [2][]byte
	previous  []string
	paired    bool
}

func usbTestAreas(t *testing.T, root string) {
	t.Helper()
	area := filepath.Join(root, "data", "dao-area")
	if err := os.Mkdir(area, 0700); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"forest", "ruins", "denerim"} {
		for _, suffix := range []string{".bin", ".dav"} {
			if err := os.WriteFile(filepath.Join(area, name+suffix), make([]byte, 32), 0600); err != nil {
				t.Fatal(err)
			}
		}
	}
}

func newUSBFixture(t *testing.T) *usbFixture {
	t.Helper()
	oldPub, oldID, oldModule := publisherHex, baseID, companionSHA
	t.Cleanup(func() { publisherHex, baseID, companionSHA = oldPub, oldID, oldModule })
	pub := bytes.Repeat([]byte{55}, 32)
	publisherHex, baseID = hex.EncodeToString(pub), strings.Repeat("3", 32)
	base := &qapack.Job{ID: baseID, Commands: []string{"status"}, VPK: bytes.Repeat([]byte("fixture"), 10000)}
	module := bytes.Repeat([]byte("usb"), 1800)
	companionSHA = hexDigest(module)
	s := &usbFixture{
		root: t.TempDir(),
		kit:  &labKit{pub: pub, base: base, module: module, baseVPKSHA: hexDigest(base.VPK)},
		key:  [32]byte{11, 15, 42},
		wifi: [2][]byte{bytes.Repeat([]byte{1}, 4100), bytes.Repeat([]byte{2}, 5000)},
	}
	s.previous = []string{hexDigest(s.wifi[0]), hexDigest(s.wifi[1])}
	s.dir = filepath.Join(s.root, "data", usbStageFolder)
	for _, dir := range []string{filepath.Join(s.root, "app"), filepath.Dir(s.dir)} {
		if err := os.Mkdir(dir, 0700); err != nil {
			t.Fatal(err)
		}
	}
	usbTestAreas(t, s.root)
	return s
}

func (s *usbFixture) stage(t *testing.T) (usbStageResult, error) {
	t.Helper()
	if runtime.GOOS != "windows" {
		return stageUSBDrive(s.root, s.kit, s.key, s.previous, s.paired)
	}
	// Windows tests must never select a real drive. The exact same layout
	// and transfer logic runs beneath a handle to a temporary directory.
	drive, err := os.OpenRoot(s.root)
	if err != nil {
		t.Fatal(err)
	}
	defer drive.Close()
	return stageUSBVolume(drive, s.kit, s.key, s.previous, s.paired)
}

func (s *usbFixture) put(t *testing.T, name string, data []byte) {
	t.Helper()
	if err := os.MkdirAll(s.dir, 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(s.dir, name), data, 0600); err != nil {
		t.Fatal(err)
	}
}

func (s *usbFixture) check(t *testing.T, name string, want []byte) {
	t.Helper()
	got, err := os.ReadFile(filepath.Join(s.dir, name))
	if want == nil {
		if !os.IsNotExist(err) {
			t.Fatal("unexpected file", name)
		}
	} else if err != nil || !bytes.Equal(want, got) {
		t.Fatal("wrong file", name)
	}
}

func (s *usbFixture) complete(t *testing.T, want usbStageResult, backup []byte) {
	t.Helper()
	if got, err := s.stage(t); err != nil || got != want {
		t.Fatal("staging result", got, err)
	}
	s.check(t, "dao-qa.vpk", s.kit.base.VPK)
	s.check(t, "trailcompanion.suprx", s.kit.module)
	s.check(t, "pair.bin", s.key[:])
	s.check(t, "trail-wifi.bak", backup)
	s.check(t, "usb-enabled.txt", []byte("DAO Trail USB 1\n"))
	for _, temp := range []string{"title", "pair", "module", "backup", "enabled"} {
		s.check(t, "trail-usb-"+temp+".tmp", nil)
	}
}

func TestUSBStageFresh(t *testing.T) {
	s := newUSBFixture(t)
	if err := os.Rename(filepath.Join(s.root, "app"), filepath.Join(s.root, "user")); err != nil {
		t.Fatal(err)
	}
	s.complete(t, usbStageResult{TitleStaged: true, ModuleChanged: true}, nil)
	s.complete(t, usbStageResult{}, nil)
	// Renaming the marker disables USB. A new owner-selected setup can
	// restore it without changing the pairing, module or original marker.
	if err := os.Rename(filepath.Join(s.dir, usbEnabledName), filepath.Join(s.dir, "disabled.txt")); err != nil {
		t.Fatal(err)
	}
	s.complete(t, usbStageResult{}, nil)
	s.check(t, "disabled.txt", []byte("DAO Trail USB 1\n"))
}

func TestUSBStageUpgrade(t *testing.T) {
	for _, i := range []int{0, 1} {
		s := newUSBFixture(t)
		s.put(t, usbModuleName, s.wifi[i])
		s.put(t, "trail-link-v1.bak", s.wifi[0])
		s.put(t, "link-state.txt", []byte("untouched"))
		s.put(t, usbStageDriverName, []byte("unmanaged"))
		s.put(t, "pair.bin", s.key[:])
		s.put(t, "dao-qa.vpk", s.kit.base.VPK)
		stamp := time.Unix(1600000000, 0)
		for _, name := range []string{"pair.bin", "dao-qa.vpk"} {
			if err := os.Chtimes(filepath.Join(s.dir, name), stamp, stamp); err != nil {
				t.Fatal(err)
			}
		}
		s.complete(t, usbStageResult{ModuleChanged: true}, s.wifi[i])
		s.complete(t, usbStageResult{}, s.wifi[i])
		s.check(t, "trail-link-v1.bak", s.wifi[0])
		s.check(t, "link-state.txt", []byte("untouched"))
		s.check(t, usbStageDriverName, []byte("unmanaged"))
		for _, name := range []string{"pair.bin", "dao-qa.vpk"} {
			if info, err := os.Stat(filepath.Join(s.dir, name)); err != nil || !info.ModTime().Equal(stamp) {
				t.Fatal("rewrote unchanged file", name)
			}
		}
	}
}

func TestUSBStageRecovery(t *testing.T) {
	s := newUSBFixture(t)
	s.put(t, usbModuleName, s.wifi[0])
	s.put(t, "trail-usb-title.tmp", s.kit.base.VPK)
	s.put(t, "trail-usb-pair.tmp", s.key[:13])
	s.put(t, "trail-usb-backup.tmp", s.wifi[0][:250])
	s.put(t, "trail-usb-module.tmp", s.kit.module)
	s.put(t, "trail-usb-enabled.tmp", []byte("DAO Trail"))
	s.complete(t, usbStageResult{TitleStaged: true, ModuleChanged: true}, s.wifi[0])
	// An interrupted replacement may have committed only the backup.
	s.put(t, usbModuleName, s.wifi[0])
	s.put(t, "trail-usb-pair.tmp", s.key[:])
	s.put(t, "trail-usb-module.tmp", []byte{})
	s.complete(t, usbStageResult{ModuleChanged: true}, s.wifi[0])
	if err := os.Remove(filepath.Join(s.dir, usbModuleName)); err != nil {
		t.Fatal(err)
	}
	s.complete(t, usbStageResult{ModuleChanged: true}, s.wifi[0])
}

func TestUSBStageRejectsConflicts(t *testing.T) {
	for name, wrong := range map[string][]byte{
		"pair.bin": bytes.Repeat([]byte{99}, 32), "dao-qa.vpk": []byte("other title"),
		usbModuleName: bytes.Repeat([]byte{77}, 6000), usbBackupName: []byte("unknown"),
		"usb-enabled.txt":       []byte("do not change"),
		"trail-usb-title.tmp":   []byte("interrupted different title"),
		"trail-usb-module.tmp":  []byte("unknown"),
		"trail-usb-backup.tmp":  []byte("unknown"),
		"trail-usb-pair.tmp":    bytes.Repeat([]byte{99}, 3),
		"trail-usb-enabled.tmp": []byte("unknown"),
	} {
		t.Run(name, func(t *testing.T) {
			s := newUSBFixture(t)
			s.put(t, name, wrong)
			if _, err := s.stage(t); err == nil || strings.Contains(err.Error(), hex.EncodeToString(s.key[:])) {
				t.Fatal("did not safely reject existing file")
			}
			s.check(t, name, wrong)
			if entries, err := os.ReadDir(s.dir); err != nil || len(entries) != 1 {
				t.Fatal("wrote another file before checking all targets")
			}
		})
	}
	s := newUSBFixture(t)
	s.put(t, usbModuleName, s.wifi[0])
	s.put(t, usbBackupName, s.wifi[1])
	if _, err := s.stage(t); err == nil {
		t.Fatal("accepted conflicting backup")
	}
	s.check(t, usbModuleName, s.wifi[0])
	s.check(t, usbBackupName, s.wifi[1])
	s.check(t, usbEnabledName, nil)
}

func TestUSBStageRejectsBadSources(t *testing.T) {
	for _, change := range []func(*usbFixture){
		func(s *usbFixture) { s.kit = nil },
		func(s *usbFixture) { s.kit.base = nil },
		func(s *usbFixture) { s.kit.base.VPK[10] ^= 1 },
		func(s *usbFixture) { s.kit.module[8] ^= 1 },
		func(s *usbFixture) { s.kit.usbDriver = []byte("wrong bytes") },
		func(s *usbFixture) { s.kit.pub[0] ^= 1 },
		func(s *usbFixture) { s.kit.base.ID = strings.Repeat("d", 32) },
		func(s *usbFixture) { s.key = [32]byte{} },
		func(s *usbFixture) { s.previous = s.previous[:1] },
		func(s *usbFixture) { s.previous[0] = s.previous[1] },
		func(s *usbFixture) { s.previous[1] = companionSHA },
		func(s *usbFixture) { s.previous[0] = strings.Repeat("z", 64) },
	} {
		s := newUSBFixture(t)
		change(s)
		if _, err := s.stage(t); err == nil {
			t.Fatal("accepted unchecked source or blank pairing")
		}
		if _, err := os.Lstat(s.dir); !os.IsNotExist(err) {
			t.Fatal("created a directory before source checks")
		}
	}
}

func TestUSBStageBoundedReads(t *testing.T) {
	for name, size := range map[string]int64{
		"pair.bin": 0, "trail-usb-pair.tmp": 33,
		"dao-qa.vpk": qapack.MaxBytes + 1, usbModuleName: usbModuleLimit + 1,
	} {
		s := newUSBFixture(t)
		s.put(t, name, nil)
		path := filepath.Join(s.dir, name)
		if err := os.Truncate(path, size); err != nil {
			t.Fatal(err)
		}
		if _, err := s.stage(t); err == nil {
			t.Fatal("accepted an empty or oversized file", name)
		}
		if info, err := os.Stat(path); err != nil || info.Size() != size {
			t.Fatal("unexpected change to rejected file", name)
		}
		s.check(t, usbEnabledName, nil)
	}
}

func TestUSBCardSelection(t *testing.T) {
	s := newUSBFixture(t)
	s.paired = true
	area := filepath.Join(s.root, "data", "dao-area")
	missing := filepath.Join(area, "forest.dav")
	if err := os.Remove(missing); err != nil {
		t.Fatal(err)
	}
	if _, err := s.stage(t); err != usbWrongStorage {
		t.Fatal("accepted incomplete area set", err)
	}
	if err := os.WriteFile(missing, make([]byte, 32), 0600); err != nil {
		t.Fatal(err)
	}
	if _, err := s.stage(t); err != usbMissingStation {
		t.Fatal("paired station initialized unrelated storage", err)
	}
	if _, err := os.Stat(s.dir); !os.IsNotExist(err) {
		t.Fatal("created setup directory on the wrong card")
	}
	s.put(t, usbModuleName, s.wifi[1])
	if _, err := s.stage(t); err != usbMissingStation {
		t.Fatal("missing identity", err)
	}
	s.check(t, "pair.bin", nil)
	s.put(t, "pair.bin", bytes.Repeat([]byte{5}, 32))
	if _, err := s.stage(t); err != usbWrongPair {
		t.Fatal("wrong identity", err)
	}
	s.check(t, usbModuleName, s.wifi[1])
	s.put(t, "pair.bin", s.key[:])
	s.complete(t, usbStageResult{TitleStaged: true, ModuleChanged: true}, s.wifi[1])
	s.complete(t, usbStageResult{}, s.wifi[1])
}

func TestUSBStageLayout(t *testing.T) {
	for _, name := range []string{"data", "app"} {
		s := newUSBFixture(t)
		if err := os.Rename(filepath.Join(s.root, name), filepath.Join(s.root, "tmp")); err != nil {
			t.Fatal(err)
		}
		if _, err := s.stage(t); err == nil {
			t.Fatal("accepted an incomplete drive layout")
		}
	}
	for _, root := range []string{"", ".", "..", "E:", "E:\\folder", "\\\\host\\share\\", "data/.."} {
		if usbLocalDrive(root) {
			t.Fatal("accepted an ambiguous or non-local drive")
		}
	}
}

func TestUSBStageLinks(t *testing.T) {
	for _, name := range []string{"app", "data", "qa", "pair.bin", usbModuleName, usbBackupName, usbEnabledName, "dao-qa.vpk", "trail-usb-title.tmp"} {
		t.Run(name, func(t *testing.T) {
			s := newUSBFixture(t)
			target := t.TempDir()
			var path string
			switch name {
			case "data", "app":
				path = filepath.Join(s.root, name)
				if err := os.Rename(path, filepath.Join(s.root, "tmp")); err != nil {
					t.Fatal(err)
				}
			case "qa":
				path = s.dir
			default:
				if err := os.Mkdir(s.dir, 0700); err != nil {
					t.Fatal(err)
				}
				path = filepath.Join(s.dir, name)
				target = filepath.Join(target, "sentinel")
				if err := os.WriteFile(target, s.key[:], 0600); err != nil {
					t.Fatal(err)
				}
			}
			if err := os.Symlink(target, path); err != nil {
				if runtime.GOOS == "windows" {
					t.Skip("symlinks unavailable")
				}
				t.Fatal(err)
			}
			if _, err := s.stage(t); err == nil {
				t.Fatal("followed a link")
			}
			if _, err := os.Readlink(path); err != nil {
				t.Fatal("replaced a link")
			}
		})
	}
	// os.Root permits links that resolve inside its own directory. A
	// managed name must still be a direct file even when its bytes match.
	t.Run("relative", func(t *testing.T) {
		s := newUSBFixture(t)
		s.put(t, "other.bin", s.key[:])
		if err := os.Symlink("other.bin", filepath.Join(s.dir, "pair.bin")); err != nil {
			if runtime.GOOS == "windows" {
				t.Skip("symlinks unavailable")
			}
			t.Fatal(err)
		}
		if _, err := s.stage(t); err == nil {
			t.Fatal("followed relative pairing link")
		}
		s.check(t, "other.bin", s.key[:])
		s.check(t, usbEnabledName, nil)
	})
	if runtime.GOOS != "windows" {
		s := newUSBFixture(t)
		alias := filepath.Join(t.TempDir(), "volume")
		if err := os.Symlink(s.root, alias); err != nil {
			t.Fatal(err)
		}
		s.root = alias
		if _, err := s.stage(t); err == nil {
			t.Fatal("followed linked drive root")
		}
	}
}

func TestUSBStageChangedDuringCopy(t *testing.T) {
	s := newUSBFixture(t)
	s.put(t, usbModuleName, s.wifi[0])
	dir, err := os.OpenRoot(s.dir)
	if err != nil {
		t.Fatal(err)
	}
	defer dir.Close()
	c := usbCopy{name: usbModuleName, temp: "trail-usb-module.tmp", limit: usbModuleLimit, before: s.wifi[0], want: s.kit.module}
	if err := c.prepare(dir); err != nil {
		t.Fatal(err)
	}
	s.put(t, usbModuleName, s.wifi[1])
	if err := c.commit(dir); err == nil {
		t.Fatal("replaced a module that changed during staging")
	}
	s.check(t, usbModuleName, s.wifi[1])
	s.put(t, usbModuleName, s.wifi[0])
	s.put(t, c.temp, []byte("corruption"))
	if err := c.commit(dir); err == nil {
		t.Fatal("committed damaged temporary data")
	}
	s.check(t, usbModuleName, s.wifi[0])
}
