//go:build lab

package main

import (
	"bytes"
	"crypto/rand"
	"errors"
	"path/filepath"
	"strings"
)

// Two immutable hashes from the previous, reviewed Wi-Fi kits. The
// handoff never accepts a replacement hash from a drive or an inbox job.
var wifiReleaseSHA, wifiDiagnosticSHA string

var badUSBKit = errors.New("Extract the complete DAO Trail USB kit into a local Windows folder. It needs both startup jobs, the USB user module and the official VitaCompanion 1.13 provider.")

func usbPrevious() []string {
	if wifiReleaseSHA == "" && wifiDiagnosticSHA == "" {
		return nil
	}
	return []string{wifiReleaseSHA, wifiDiagnosticSHA}
}

func checkUSBKit(dir string, kit *labKit) error {
	file, err := readSmall(filepath.Join(dir, usbStageDriverName), usbModuleLimit)
	if err != nil || hexDigest(file) != usbDriverSHA || kit == nil || !bytes.Contains(kit.module, []byte("DAO-USB-01 ")) {
		return badUSBKit
	}
	kit.usbDriver = file
	if !usbValidKit(kit, usbPrevious()) {
		return badUSBKit
	}
	return nil
}

func usbDriveRoot(value string) (string, error) {
	path := strings.Trim(strings.TrimSpace(value), "\"")
	if len(path) == 1 {
		path += ":"
	}
	if len(path) == 2 && path[1] == ':' {
		path += "\\"
	}
	if len(path) != 3 || path[1:] != ":\\" || !(path[0] >= 'A' && path[0] <= 'Z' || path[0] >= 'a' && path[0] <= 'z') {
		return "", usbWrongDrive
	}
	return strings.ToUpper(path), nil
}

func usbSettings(folder string, existing labPair) (labPair, error) {
	folder = filepath.Clean(strings.Trim(strings.TrimSpace(folder), "\""))
	if err := checkFolder(folder); err != nil {
		return labPair{}, err
	}
	cfg := labPair{Folder: folder, USB: true}
	if existing.valid() {
		cfg.Key = existing.Key
	} else if existing == (labPair{}) {
		rand.Read(cfg.Key[:])
	} else {
		return labPair{}, usbWrongPair
	}
	return cfg, nil
}
