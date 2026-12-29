//go:build lab

package main

import (
	"bytes"
	"encoding/hex"
	"errors"
	"os"
	"path/filepath"
	"strings"
)

const (
	stockUserSHA    = "88380752e712321000166c47a33d18dfadca68acf570a1443d996359b385a4a5"
	stockUserName   = "vitacompanion.suprx"
	stockMarkerName = "vitacompanion_usb.txt"
)

var (
	vcInitialSelfSHA  string
	badStockKit       = errors.New("Open the complete offline USB kit. It needs the unmodified VitaCompanion 1.13 user module and both signed startup jobs.")
	vcInitialRequired = errors.New("Use the Windows account that finished the USB 2 card check. Its original protected profile is required.")
	vcConflict        = errors.New("An existing file differs from this kit. The original files were preserved.")
)

func openStockKit(dir string) (*labKit, error) {
	kit, err := openJobs(dir)
	if err != nil || !vcCompatible(kit.base) || !vcCompatible(kit.probe) {
		return nil, badStockKit
	}
	if b, err := hex.DecodeString(vcInitialSelfSHA); err != nil || len(b) != 32 || strings.Trim(vcInitialSelfSHA, "0") == "" {
		return nil, badStockKit
	}
	kit.module, err = readSmall(filepath.Join(dir, stockUserName), usbModuleLimit)
	if err != nil || hexDigest(kit.module) != stockUserSHA {
		return nil, badStockKit
	}
	return kit, nil
}

// Generate a distinct public label from the new local profile. It can
// catch a mix-up between two offline test cards, not spoofing. Never
// transmit the old pairing, read it over serial or use it as the label.
func vcLabel(cfg labPair) []byte {
	return []byte("DAO Trail USB 1.13\n" + hexDigest(cfg.Key[:])[:32] + "\n")
}

func validCardConfig(value string) bool {
	return value == "present" || value == "absent" || value == "unknown"
}

// taiHEN may prefer ux0:tai/config.txt at boot. Remapping can change
// what ux0 means. Only inspect directory entries on the owner's verified
// drive. Do not follow links, open the file or infer the boot path.
func vcCardConfig(drive *os.Root) string {
	info, err := drive.Lstat("tai")
	if os.IsNotExist(err) {
		return "absent"
	}
	if err != nil || !info.IsDir() || usbReparse(info) {
		return "unknown"
	}
	dir, err := usbOpenDirectory(drive, "tai")
	if err != nil {
		return "unknown"
	}
	defer dir.Close()
	info, err = dir.Lstat("config.txt")
	if os.IsNotExist(err) {
		return "absent"
	}
	if err != nil || !info.Mode().IsRegular() || usbReparse(info) {
		return "unknown"
	}
	return "present"
}

func vcStageDrive(root string, kit *labKit, previous labPair, local *labPair) error {
	defer clear(previous.Key[:])
	if !usbLocalDrive(root) {
		return usbWrongDrive
	}
	drive, err := os.OpenRoot(root)
	if err != nil {
		return usbWrongDrive
	}
	defer drive.Close()
	if err := vcStageVolume(drive, kit, previous, *local); err != nil {
		return err
	}
	local.CardConfig = vcCardConfig(drive)
	return nil
}

func vcStageVolume(drive *os.Root, kit *labKit, previous, local labPair) error {
	if kit == nil || hexDigest(kit.module) != stockUserSHA {
		return badStockKit
	}
	if !previous.valid() || !previous.USBReady || !previous.USBAreaChecked || !local.valid() || !local.USB || local.Key == previous.Key {
		return vcInitialRequired
	}
	dir, err := usbStageDirectory(drive, true)
	if err != nil {
		return err
	}
	defer dir.Close()
	saved, err := usbRead(dir, "pair.bin", 32)
	defer clear(saved)
	if err != nil || !usbEqual(saved, previous.Key[:]) {
		return usbWrongPair
	}
	driver, err := usbRead(dir, usbStageDriverName, usbModuleLimit)
	if err != nil || hexDigest(driver) != usbDriverSHA {
		return usbMissingStation
	}
	files := []usbCopy{
		{name: stockUserName, temp: "trail-vc-user.tmp", limit: usbModuleLimit, want: kit.module},
		{name: stockMarkerName, temp: "trail-vc-label.tmp", limit: 128, want: vcLabel(local)},
	}
	// These are inert files in the existing QA data folder. The PC never
	// edits the active configuration, replaces a plugin or touches ur0.
	for i := range files {
		f := &files[i]
		f.before, err = usbRead(dir, f.name, f.limit)
		if err != nil || f.before != nil && !usbEqual(f.before, f.want) {
			return vcConflict
		}
		f.partial, err = usbRead(dir, f.temp, f.limit)
		if err != nil || !bytes.HasPrefix(f.want, f.partial) {
			return vcConflict
		}
	}
	for i := range files {
		if err := files[i].prepare(dir); err != nil {
			return err
		}
	}
	for i := range files {
		if err := files[i].commit(dir); err != nil {
			return err
		}
	}
	return nil
}

// Restore the allowlist from locally verified jobs. An unknown installed
// image is never overwritten. Include both sides of an interrupted change.
func (m *labMachine) stockDevice(bus *usbBus, cfg labPair) (*vcDevice, error) {
	d := &vcDevice{bus: bus, station: vcLabel(cfg), pub: m.pub, platform: m.platform, cardConfig: cfg.CardConfig,
		proofs: filepath.Join(m.root, "proofs"),
		known:  map[string]bool{vcInitialSelfSHA: true, hexDigest(m.factory.Self): true, hexDigest(m.probe.Self): true}}
	s, err := m.load()
	if err != nil {
		return nil, err
	}
	ids := []string{s.Good}
	if s.Current != nil {
		ids = append(ids, s.Current.Report.Job)
	}
	for _, id := range ids {
		j, err := m.cached(id)
		if err != nil {
			return nil, badLabState
		}
		if err = d.remember(j); err != nil {
			return nil, err
		}
	}
	return d, nil
}
