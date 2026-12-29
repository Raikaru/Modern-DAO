//go:build lab

package main

import (
	"crypto/ed25519"
	"crypto/rand"
	"errors"
	"net/netip"
	"path/filepath"
	"strings"

	"dao.local/vita/bridge/qapack"
)

// These public values are supplied at release time. Inbox files can never
// set or change them. The two local startup jobs are pinned independently
// of the cloud queue so the kit can be installed after its build date.
var publisherHex, baseID, probeID, companionSHA string

// GitHub's published SHA-256 for the stock 1.13 serial provider.
const usbDriverSHA = "d1f00fb63cb8879252dee67c14a8db9aaa59f00003d1c5d3150de52c2992d00e"

type labKit struct {
	pub         ed25519.PublicKey
	base, probe *qapack.Job
	module      []byte
	baseVPKSHA  string
	usbDriver   []byte
}

var badKit = errors.New("Extract the complete DAO Trail Lab ZIP to a local folder. Keep both .daq files and trailcompanion.suprx beside the program.")

func openJobs(dir string) (*labKit, error) {
	pub, err := qapack.ParsePublicKey(publisherHex)
	if err != nil || baseID == probeID {
		return nil, badKit
	}
	open := func(name, id string) *qapack.Job {
		data, err := readSmall(filepath.Join(dir, name), qapack.MaxBytes)
		if err != nil {
			return nil
		}
		j, err := qapack.OpenCached(data, pub, id)
		if err != nil || !validJob(j) {
			return nil
		}
		return j
	}
	base := open("baseline.daq", baseID)
	probe := open("update-test.daq", probeID)
	if base == nil || probe == nil || base.Build == probe.Build {
		return nil, badKit
	}
	return &labKit{pub: pub, base: base, probe: probe, baseVPKSHA: hexDigest(base.VPK)}, nil
}

func openKit(dir string) (*labKit, error) {
	kit, err := openJobs(dir)
	if err != nil {
		return nil, err
	}
	module, err := readSmall(filepath.Join(dir, "trailcompanion.suprx"), 1<<20)
	if err != nil || len(module) < 4096 || hexDigest(module) != companionSHA {
		return nil, badKit
	}
	kit.module = module
	return kit, nil
}

type labPair struct {
	Folder         string
	Address        netip.Addr
	Key            [32]byte
	USB            bool
	USBReady       bool
	USBAreaChecked bool
	CardConfig     string `json:",omitempty"`
}

func (cfg *labPair) valid() bool {
	if !filepath.IsAbs(cfg.Folder) || cfg.Key == [32]byte{} {
		return false
	}
	if cfg.USB {
		return !cfg.Address.IsValid() && (cfg.CardConfig == "" || validCardConfig(cfg.CardConfig))
	}
	return cfg.CardConfig == "" && !cfg.USBReady && !cfg.USBAreaChecked && cfg.Address.Is4() && cfg.Address.IsPrivate()
}

func (kit *labKit) pair(folder, ftp string) (labPair, error) {
	folder = filepath.Clean(strings.Trim(strings.TrimSpace(folder), `"`))
	if err := checkFolder(folder); err != nil {
		return labPair{}, err
	}
	ep, err := parseAddress(ftp)
	if err != nil || !ep.Addr().IsPrivate() {
		return labPair{}, errors.New("Enter the private IPv4 address and port shown in VitaShell.")
	}
	cfg := labPair{Folder: folder, Address: ep.Addr()}
	rand.Read(cfg.Key[:])
	if err := kit.stage(ep, cfg.Key); err != nil {
		return labPair{}, err
	}
	return cfg, nil
}

func (kit *labKit) stage(ep netip.AddrPort, key [32]byte) error {
	files := []stageFile{{qapack.VPKName, kit.base.VPK}, {"trailcompanion.suprx", kit.module}, {"pair.bin", key[:]}}
	return stageFiles(ep, labFolder, files)
}
