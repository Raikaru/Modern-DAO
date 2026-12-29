//go:build lab && linkcheck

package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"net/netip"
	"path/filepath"
	"regexp"
	"time"
)

// This optional owner-run checker is not part of the automated publisher
// or the test inbox. Its two module hashes are set by the packager.
var priorCompanionSHA string

const (
	moduleName     = "trailcompanion.suprx"
	oldModuleName  = "trail-link-v1.bak"
	tempModuleName = "trail-link.tmp"
	maxModule      = 1 << 20
)

var (
	unknownModule  = errors.New("the module does not match this kit")
	cannotStage    = errors.New("could not check the candidate copy")
	uncertainSwap  = errors.New("could not confirm the final filename")
	restoredModule = errors.New("original file restored")
	startupNote    = regexp.MustCompile(`^DAO-LINK-02 (THREAD-CREATE|THREAD-START|THREAD|NETCTL|WIFI|IP-INFO|PRIVATE-LAN|SOCKET|NONBLOCK|BIND|LISTEN|READY|ACCEPT|PAIR-FILE|PAIR-READ|RANDOM|GREETING|RECORD|VERIFIED) ([0-9a-f]{8})\n$`)
)

type linkReport struct {
	Issue  linkIssue `json:"link"`
	Module string    `json:"module,omitempty"`
	Step   string    `json:"stage,omitempty"`
	Result string    `json:"code,omitempty"`
}

func (r *linkReport) setNote(b []byte) bool {
	match := startupNote.FindSubmatch(b)
	if len(match) != 3 {
		return false
	}
	r.Step, r.Result = string(match[1]), string(match[2])
	return true
}

// Use no raw command responses, filesystem paths, identifiers or addresses
// in this report. Only the local dialog can authorize writing it.
func (r linkReport) save(folder string) error {
	if checkFolder(folder) != nil {
		return syncOffline
	}
	data, err := json.Marshal(r)
	if err != nil {
		return err
	}
	data = append(data, '\n')
	name := filepath.Join(folder, "qa-link-"+hexDigest(data)[:16]+".json")
	if prev, err := readSmall(name, 512); err == nil && bytes.Equal(prev, data) {
		return nil
	}
	return writeReport(name, data)
}

func moduleVersion(raw []byte) string {
	if len(raw) < 4096 || len(raw) > maxModule || priorCompanionSHA == companionSHA {
		return ""
	}
	switch hexDigest(raw) {
	case priorCompanionSHA:
		return "first"
	case companionSHA:
		return "diagnostic"
	}
	return ""
}

type shellSession func(func(ftpSession) error) error

func pairedShell(address netip.Addr) shellSession {
	return func(use func(ftpSession) error) error {
		if !address.Is4() || !address.IsPrivate() {
			return badPair
		}
		return withVitaShell(netip.AddrPortFrom(address, 1337), 35*time.Second, use)
	}
}

func readModule(f ftpSession) (string, error) {
	data, err := f.transferTo(labFolder, moduleName, nil, maxModule)
	if err != nil {
		return "", err
	}
	version := moduleVersion(data)
	if version == "" {
		return "", unknownModule
	}
	return version, nil
}

func (r *linkReport) inspect(open shellSession) error {
	return open(func(f ftpSession) error {
		version, err := readModule(f)
		if err != nil {
			return err
		}
		r.Module = version
		if version == "diagnostic" {
			note, err := f.transferTo(labFolder, "link-state.txt", nil, 64)
			if err != nil || !r.setNote(note) {
				return cannotStage
			}
		}
		return nil
	})
}

// Only these three same-folder renames are legal. Some VitaShell builds
// acknowledge RNTO with 226, others use 250. A failed RNTO can leave an
// extra reply queued, so recovery always uses a new control connection.
func renameModule(f ftpSession, from, to string) error {
	if !(from == moduleName && to == oldModuleName || from == tempModuleName && to == moduleName ||
		from == oldModuleName && to == moduleName) {
		return cannotStage
	}
	if _, _, err := f.command("RNFR "+labFolder+"/"+from, 350); err != nil {
		return err
	}
	_, _, err := f.command("RNTO "+labFolder+"/"+to, 226, 250)
	return err
}

func existsOnVita(f ftpSession, name string) (bool, error) {
	if name != oldModuleName && name != moduleName {
		return false, cannotStage
	}
	status, _, err := f.command("SIZE "+labFolder+"/"+name, 213, 550)
	return status == 213, err
}

// The panel never calls this function. Only the on-screen owner action
// after a failed link and a successful read-only check can reach it.
func replaceModule(open shellSession, next []byte) error {
	if moduleVersion(next) != "diagnostic" {
		return unknownModule
	}
	changing := false
	err := open(func(f ftpSession) error {
		version, err := readModule(f)
		if err != nil || version != "first" {
			return unknownModule
		}
		if exists, err := existsOnVita(f, oldModuleName); err != nil || exists {
			return cannotStage
		}
		if _, err = f.transferTo(labFolder, tempModuleName, next, 0); err != nil {
			return cannotStage
		}
		check, err := f.transferTo(labFolder, tempModuleName, nil, maxModule)
		if err != nil || !bytes.Equal(next, check) {
			return cannotStage
		}
		changing = true
		if err := renameModule(f, moduleName, oldModuleName); err != nil {
			return err
		}
		if err := renameModule(f, tempModuleName, moduleName); err != nil {
			return err
		}
		installed, err := readModule(f)
		if err != nil || installed != "diagnostic" {
			return uncertainSwap
		}
		return nil
	})
	if err == nil || !changing {
		return err
	}
	// Never overwrite a file of unknown identity or roll back a successful
	// rename solely because the connection closed before its acknowledgment.
	var version string
	err = open(func(f ftpSession) error {
		present, err := existsOnVita(f, moduleName)
		if err != nil {
			return err
		}
		if !present {
			saved, err := f.transferTo(labFolder, oldModuleName, nil, maxModule)
			if err != nil || moduleVersion(saved) != "first" {
				return uncertainSwap
			}
			if err := renameModule(f, oldModuleName, moduleName); err != nil {
				return err
			}
		}
		version, err = readModule(f)
		return err
	})
	if err != nil {
		return uncertainSwap
	}
	if version == "first" {
		return restoredModule
	}
	if version == "diagnostic" {
		return nil
	}
	return uncertainSwap
}
