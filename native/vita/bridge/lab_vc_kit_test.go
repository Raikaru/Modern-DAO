//go:build lab

package main

import (
	"bytes"
	"crypto/rand"
	"os"
	"path/filepath"
	"testing"

	"dao.local/vita/bridge/qapack"
)

func TestCardConfigChecksNamesOnly(t *testing.T) {
	root := t.TempDir()
	drive, err := os.OpenRoot(root)
	if err != nil {
		t.Fatal(err)
	}
	defer drive.Close()
	check := func(want string) {
		t.Helper()
		if got := vcCardConfig(drive); got != want {
			t.Fatalf("card note = %q, want %q", got, want)
		}
	}
	check("absent")
	dir := filepath.Join(root, "tai")
	if err = os.Mkdir(dir, 0700); err != nil {
		t.Fatal(err)
	}
	check("absent")
	file := filepath.Join(dir, "config.txt")
	if err = os.WriteFile(file, []byte("fixture"), 0000); err != nil {
		t.Fatal(err)
	}
	check("present")
	if err = os.Chmod(file, 0600); err != nil {
		t.Fatal(err)
	}
	if data, err := os.ReadFile(file); err != nil || string(data) != "fixture" {
		t.Fatal("test file should remain untouched")
	}
	if err = os.Remove(file); err != nil {
		t.Fatal(err)
	}
	if err = os.Mkdir(file, 0700); err != nil {
		t.Fatal(err)
	}
	check("unknown")
}

// Validate the original signed QA program, simulate migration from a
// verified USB 2 card, and check the two inert files before packaging.
func checkStockStaging(t *testing.T, kit *labKit) {
	t.Helper()
	prior := os.Getenv("TRAIL_LAB_PREVIOUS_JOB")
	match := inboxName.FindStringSubmatch(filepath.Base(prior))
	raw, err := readSmall(prior, qapack.MaxBytes)
	if len(match) != 2 || err != nil {
		t.Fatal("missing original QA release")
	}
	original, err := qapack.OpenCached(raw, kit.pub, match[1])
	if err != nil || !validJob(original) || hexDigest(original.Self) != vcInitialSelfSHA ||
		vcCompatible(original) || bytes.Equal(original.Self, kit.base.Self) {
		t.Fatal("incorrect previous signed program")
	}
	driver, err := readSmall(os.Getenv("TRAIL_LAB_PREVIOUS_DRIVER"), usbModuleLimit)
	if err != nil || hexDigest(driver) != usbDriverSHA {
		t.Fatal("use the existing stock kernel provider for the card test")
	}
	root := t.TempDir()
	box := filepath.Join(root, "data", usbStageFolder)
	for _, path := range []string{filepath.Join(root, "app"), box} {
		if err := os.MkdirAll(path, 0700); err != nil {
			t.Fatal(err)
		}
	}
	drive, err := os.OpenRoot(root)
	if err != nil {
		t.Fatal(err)
	}
	defer drive.Close()
	old := labPair{Folder: root, USB: true, USBReady: true, USBAreaChecked: true}
	local := labPair{Folder: root, USB: true}
	rand.Read(old.Key[:])
	rand.Read(local.Key[:])
	stage := func(want error) {
		t.Helper()
		if err := vcStageVolume(drive, kit, old, local); err != want {
			t.Fatal("unexpected staging result", err, want)
		}
	}
	write := func(name string, data []byte) {
		t.Helper()
		if err := saveFile(filepath.Join(box, name), data); err != nil {
			t.Fatal(err)
		}
	}
	check := func(name string, data []byte) {
		t.Helper()
		after, err := os.ReadFile(filepath.Join(box, name))
		if err != nil || !bytes.Equal(after, data) {
			t.Fatal("unexpected file after staging", name)
		}
	}
	if !local.valid() || !old.valid() {
		t.Fatal("uninitialized temporary station")
	}
	stage(usbWrongStorage)
	usbTestAreas(t, root)
	write("pair.bin", local.Key[:])
	stage(usbWrongPair)
	write("pair.bin", old.Key[:])
	stage(usbMissingStation)
	write(usbStageDriverName, driver)
	old.USBAreaChecked = false
	stage(vcInitialRequired)
	old.USBAreaChecked = true
	write(usbModuleName, []byte("existing custom module"))
	write(stockMarkerName, []byte("other station"))
	stage(vcConflict)
	check(stockMarkerName, []byte("other station"))
	if _, err := os.Lstat(filepath.Join(box, stockUserName)); !os.IsNotExist(err) {
		t.Fatal("partial migration before checking the other file")
	}
	if err := os.Remove(filepath.Join(box, stockMarkerName)); err != nil {
		t.Fatal(err)
	}
	stage(nil)
	stage(nil)
	check(usbModuleName, []byte("existing custom module"))
	check("pair.bin", old.Key[:])
	check(usbStageDriverName, driver)
	check(stockUserName, kit.module)
	check(stockMarkerName, vcLabel(local))
	write(stockUserName, []byte("other module"))
	stage(vcConflict)
	check(stockUserName, []byte("other module"))
}
