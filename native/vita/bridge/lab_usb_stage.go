//go:build lab

package main

import (
	"bytes"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/hex"
	"errors"
	"io"
	"os"
	"strings"

	"dao.local/vita/bridge/qapack"
)

const (
	usbStageFolder     = "dao-trail-qa"
	usbModuleName      = "trailcompanion.suprx"
	usbBackupName      = "trail-wifi.bak"
	usbStageDriverName = "vitacompanion_kernel.skprx"
	usbModuleLimit     = 1 << 20
	usbEnabledName     = "usb-enabled.txt"
	usbEnabledText     = "DAO Trail USB 1\n"
)

type usbStageResult struct {
	ModuleChanged bool
	TitleStaged   bool
}

var (
	usbWrongDrive     = errors.New("Select the root of the VitaShell USB drive showing the Vita data folder and app or user folder.")
	usbWrongStorage   = errors.New("No complete DAO Trail area set on this drive. Eject it. In VitaShell, set USB device to the storage backing ux0, for example SD2Vita. Keep YAMT settings unchanged.")
	usbMissingStation = errors.New("The original DAO pairing and module are missing on this drive. Eject it and select the storage holding the original ux0 in VitaShell.")
	usbWrongPair      = errors.New("The Vita pairing differs from this Windows pairing. Use the original paired account. Keep both copies.")
	usbWrongTitle     = errors.New("The existing dao-qa.vpk differs from this kit. Keep that file and check the selected drive.")
	usbWrongBuild     = errors.New("The existing DAO module or its Wi-Fi backup could not be verified. Keep those files for recovery.")
	usbWriteError     = errors.New("USB setup could not verify a file. Keep the existing files, check free space and retry with the same kit and pairing.")
)

// openKit authenticated the signed baseline and pinned the user module.
// Recheck every supplied payload before even creating the QA directory.
func usbValidKit(kit *labKit, previous []string) bool {
	pub, err := qapack.ParsePublicKey(publisherHex)
	if err != nil || kit == nil || !bytes.Equal(pub, kit.pub) ||
		!validJob(kit.base) || kit.base.ID != baseID ||
		len(kit.base.VPK) == 0 || len(kit.base.VPK) > qapack.MaxBytes ||
		hexDigest(kit.base.VPK) != kit.baseVPKSHA ||
		len(kit.module) < 4096 || len(kit.module) > usbModuleLimit ||
		hexDigest(kit.module) != companionSHA {
		return false
	}
	// A fresh-install kit can omit both migration pins. It cannot replace
	// any existing module or use a backup from a previous Wi-Fi release.
	if len(previous) != 0 && (len(previous) != 2 || previous[0] == previous[1]) {
		return false
	}
	if len(kit.usbDriver) > 0 && (len(kit.usbDriver) > usbModuleLimit || hexDigest(kit.usbDriver) != usbDriverSHA) {
		return false
	}
	for _, pin := range previous {
		if len(pin) != 2*sha256.Size || pin == companionSHA || strings.Trim(pin, "0") == "" ||
			strings.ToLower(pin) != pin {
			return false
		}
		if _, err := hex.DecodeString(pin); err != nil {
			return false
		}
	}
	return true
}

func stageUSBDrive(root string, kit *labKit, key [32]byte, previous []string, paired bool) (usbStageResult, error) {
	defer clear(key[:])
	if !usbLocalDrive(root) {
		return usbStageResult{}, usbWrongDrive
	}
	drive, err := os.OpenRoot(root)
	if err != nil {
		return usbStageResult{}, usbWrongDrive
	}
	defer drive.Close()
	return stageUSBVolume(drive, kit, key, previous, paired)
}

func stageUSBVolume(drive *os.Root, kit *labKit, key [32]byte, previous []string, paired bool) (usbStageResult, error) {
	defer clear(key[:])
	if !usbValidKit(kit, previous) {
		return usbStageResult{}, badKit
	}
	if key == [32]byte{} {
		return usbStageResult{}, usbWrongPair
	}
	dir, err := usbStageDirectory(drive, paired)
	if err != nil {
		return usbStageResult{}, err
	}
	defer dir.Close()
	if paired {
		// A matched PC can never seed another card during a migration.
		// Repeat the check in the transfer itself before committing files.
		saved, err := usbRead(dir, "pair.bin", 32)
		defer clear(saved)
		if err != nil || saved == nil {
			return usbStageResult{}, usbMissingStation
		}
		if !usbEqual(saved, key[:]) {
			return usbStageResult{}, usbWrongPair
		}
		if _, err := dir.Lstat(usbModuleName); err != nil {
			return usbStageResult{}, usbMissingStation
		}
	}
	return usbStageFiles(dir, kit, key[:], previous)
}

// Only inspect fixed names and sizes outside data/dao-trail-qa. Never enumerate
// the drive, walk other applications or inspect any configuration files.
func usbStageDirectory(drive *os.Root, paired bool) (*os.Root, error) {
	marker := false
	for _, name := range []string{"app", "user"} {
		info, err := drive.Lstat(name)
		if os.IsNotExist(err) {
			continue
		}
		if err != nil || !info.IsDir() || usbReparse(info) {
			return nil, usbWrongDrive
		}
		marker = true
	}
	if !marker {
		return nil, usbWrongDrive
	}
	data, err := usbOpenDirectory(drive, "data")
	if err != nil {
		return nil, usbWrongDrive
	}
	defer data.Close()
	// With YAMT, Memory Card and SD2Vita can both look like Vita volumes.
	// Match the six files required by the QA title before creating anything.
	area, err := usbOpenDirectory(data, "dao-area")
	if err != nil {
		return nil, usbWrongStorage
	}
	defer area.Close()
	for _, name := range []string{"forest", "ruins", "denerim"} {
		for _, suffix := range []string{".dav", ".bin"} {
			file, err := area.Lstat(name + suffix)
			if err != nil || !file.Mode().IsRegular() || usbReparse(file) || file.Size() < 16 {
				return nil, usbWrongStorage
			}
		}
	}
	if _, err = data.Lstat(usbStageFolder); os.IsNotExist(err) {
		if paired {
			return nil, usbMissingStation
		}
		if err = data.Mkdir(usbStageFolder, 0700); err != nil {
			return nil, usbWriteError
		}
	} else if err != nil {
		return nil, usbWriteError
	}
	return usbOpenDirectory(data, usbStageFolder)
}

func usbOpenDirectory(parent *os.Root, name string) (*os.Root, error) {
	entry, err := parent.Lstat(name)
	if err != nil || !entry.IsDir() || usbReparse(entry) {
		return nil, usbWrongDrive
	}
	dir, err := parent.OpenRoot(name)
	if err != nil {
		return nil, usbWrongDrive
	}
	if info, err := dir.Stat("."); err != nil || !os.SameFile(entry, info) || usbReparse(info) {
		dir.Close()
		return nil, usbWrongDrive
	}
	return dir, nil
}

// A nil slice means absent. Even an empty file is different from absence.
func usbRead(dir *os.Root, name string, limit int) ([]byte, error) {
	entry, err := dir.Lstat(name)
	if os.IsNotExist(err) {
		return nil, nil
	}
	if err != nil || !entry.Mode().IsRegular() || usbReparse(entry) || entry.Size() < 0 || entry.Size() > int64(limit) {
		return nil, usbWriteError
	}
	f, err := dir.Open(name)
	if err != nil {
		return nil, usbWriteError
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || !os.SameFile(entry, info) || !info.Mode().IsRegular() || usbReparse(info) {
		return nil, usbWriteError
	}
	data := make([]byte, entry.Size()+1)
	n, err := io.ReadFull(f, data)
	if (err != io.ErrUnexpectedEOF && err != io.EOF) || int64(n) != entry.Size() {
		return nil, usbWriteError
	}
	return data[:n], nil
}

func usbEqual(a, b []byte) bool {
	return (a == nil) == (b == nil) && subtle.ConstantTimeCompare(a, b) == 1
}

type usbCopy struct {
	name, temp string
	limit      int
	want       []byte
	before     []byte
	partial    []byte
}

// Only fixed names are managed. Unknown bytes at any of those names block
// setup before writes. A partial file is recoverable only when it matches an
// exact prefix of the intended copy, including the original pairing.
func usbStageFiles(dir *os.Root, kit *labKit, key []byte, previous []string) (usbStageResult, error) {
	title := usbCopy{name: qapack.VPKName, temp: "trail-usb-title.tmp", limit: qapack.MaxBytes, want: kit.base.VPK}
	pair := usbCopy{name: "pair.bin", temp: "trail-usb-pair.tmp", limit: 32, want: key}
	driver := usbCopy{name: usbStageDriverName, temp: "trail-usb-driver.tmp", limit: usbModuleLimit, want: kit.usbDriver}
	backup := usbCopy{name: usbBackupName, temp: "trail-usb-backup.tmp", limit: usbModuleLimit}
	module := usbCopy{name: usbModuleName, temp: "trail-usb-module.tmp", limit: usbModuleLimit, want: kit.module}
	enabled := usbCopy{name: usbEnabledName, temp: "trail-usb-enabled.tmp", limit: len(usbEnabledText), want: []byte(usbEnabledText)}
	files := []*usbCopy{&title, &pair}
	// An optional stock driver is only an inert copy in the same data
	// directory. If omitted, its names are outside this operation.
	if len(driver.want) != 0 {
		files = append(files, &driver)
	}
	files = append(files, &backup, &module, &enabled)
	defer func() {
		clear(pair.before)
		clear(pair.partial)
	}()
	for _, f := range files {
		var err error
		if f.before, err = usbRead(dir, f.name, f.limit); err != nil {
			return usbStageResult{}, err
		}
		if f.partial, err = usbRead(dir, f.temp, f.limit); err != nil {
			return usbStageResult{}, err
		}
	}
	if pair.before != nil && !usbEqual(pair.before, key) {
		return usbStageResult{}, usbWrongPair
	}
	if title.before != nil && !usbEqual(title.before, title.want) {
		return usbStageResult{}, usbWrongTitle
	}
	if driver.before != nil && !usbEqual(driver.before, driver.want) {
		return usbStageResult{}, usbWriteError
	}
	if enabled.before != nil && !usbEqual(enabled.before, enabled.want) {
		return usbStageResult{}, usbWriteError
	}
	isWiFi := func(b []byte) bool {
		sum := hexDigest(b)
		return len(previous) == 2 && len(b) >= 4096 && (sum == previous[0] || sum == previous[1])
	}
	if backup.before != nil && !isWiFi(backup.before) {
		return usbStageResult{}, usbWrongBuild
	}
	backup.want = backup.before
	if module.before != nil && !usbEqual(module.before, module.want) {
		if !isWiFi(module.before) || backup.before != nil && !usbEqual(backup.before, module.before) {
			return usbStageResult{}, usbWrongBuild
		}
		backup.want = module.before
	}
	for _, f := range files {
		if f.partial != nil && (f.want == nil || len(f.partial) > len(f.want) ||
			!usbEqual(f.partial, f.want[:len(f.partial)])) {
			return usbStageResult{}, usbWriteError
		}
	}
	// Prepare all data copies before touching their final names. Even the
	// temporary opt-in marker waits until the module has been verified.
	for _, f := range files[:len(files)-1] {
		if err := f.prepare(dir); err != nil {
			return usbStageResult{}, err
		}
	}
	// Commit the read-back backup before replacing a recognized Wi-Fi module.
	// Each final filename changes by a single same-directory rename.
	for _, f := range files {
		if f == &enabled {
			if err := f.prepare(dir); err != nil {
				return usbStageResult{}, err
			}
		}
		if err := f.commit(dir); err != nil {
			return usbStageResult{}, err
		}
	}
	return usbStageResult{
		ModuleChanged: !usbEqual(module.before, module.want),
		TitleStaged:   title.before == nil,
	}, nil
}

func (c *usbCopy) matches(dir *os.Root, name string, want []byte) bool {
	got, err := usbRead(dir, name, c.limit)
	defer clear(got)
	return err == nil && usbEqual(got, want)
}

func (c *usbCopy) prepare(dir *os.Root) error {
	same := usbEqual(c.before, c.want)
	if c.partial != nil {
		if !same && usbEqual(c.partial, c.want) {
			return nil
		}
		if !c.matches(dir, c.temp, c.partial) || dir.Remove(c.temp) != nil {
			return usbWriteError
		}
	}
	if same {
		return nil
	}
	file, err := dir.OpenFile(c.temp, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		return usbWriteError
	}
	if _, err = file.Write(c.want); err == nil {
		err = file.Sync()
	}
	if closeErr := file.Close(); err != nil || closeErr != nil || !c.matches(dir, c.temp, c.want) {
		return usbWriteError
	}
	return nil
}

func (c *usbCopy) commit(dir *os.Root) error {
	change := !usbEqual(c.before, c.want)
	if change && !c.matches(dir, c.temp, c.want) {
		return usbWriteError
	}
	// Check the destination last, including continued absence for new files.
	if !c.matches(dir, c.name, c.before) {
		return usbWriteError
	}
	if !change {
		return nil
	}
	if dir.Rename(c.temp, c.name) != nil || !c.matches(dir, c.name, c.want) {
		return usbWriteError
	}
	return nil
}
