//go:build lab && amd64

package main

import (
	"context"
	"encoding/json"
	"errors"
	"net/netip"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"time"
	"unsafe"

	"dao.local/vita/bridge/labui"
	"golang.org/x/sys/windows"
)

var pairError = errors.New("Windows could not protect or open this pairing. Use the original Windows account. Keep both pairing files for recovery.")

// Windows Data Protection API, scoped to the current user. Never use the
// machine-wide flag or store an unprotected file as a fallback.
func protect(b []byte, encrypt bool) ([]byte, error) {
	if len(b) == 0 || len(b) > 65536 {
		return nil, pairError
	}
	in := windows.DataBlob{Size: uint32(len(b)), Data: &b[0]}
	var out windows.DataBlob
	var err error
	if encrypt {
		err = windows.CryptProtectData(&in, nil, nil, 0, nil, windows.CRYPTPROTECT_UI_FORBIDDEN, &out)
	} else {
		err = windows.CryptUnprotectData(&in, nil, nil, 0, nil, windows.CRYPTPROTECT_UI_FORBIDDEN, &out)
	}
	if err != nil || out.Data == nil || out.Size == 0 {
		return nil, pairError
	}
	defer windows.LocalFree(windows.Handle(unsafe.Pointer(out.Data)))
	plain := unsafe.Slice(out.Data, int(out.Size))
	defer clear(plain)
	return append([]byte(nil), plain...), nil
}

func storePair(name string, cfg labPair) error {
	raw, err := json.Marshal(cfg)
	if err != nil || !cfg.valid() {
		return pairError
	}
	defer clear(raw)
	blob, err := protect(raw, true)
	if err != nil {
		return err
	}
	if saveFile(name, blob) != nil {
		return localDisk
	}
	if got, err := loadPair(name); err != nil || got != cfg {
		return pairError
	}
	return nil
}

func loadPair(name string) (labPair, error) {
	var cfg labPair
	blob, err := readSmall(name, 65536)
	if os.IsNotExist(err) {
		return cfg, nil
	}
	if err != nil {
		return cfg, pairError
	}
	raw, err := protect(blob, false)
	if err != nil {
		return cfg, err
	}
	defer clear(raw)
	if json.Unmarshal(raw, &cfg) != nil || !cfg.valid() {
		return labPair{}, pairError
	}
	return cfg, nil
}

func runPanel() error {
	lock, err := windows.CreateMutex(nil, false, windows.StringToUTF16Ptr("Local\\DAOTrailLab-DAOQA0001"))
	if lock != 0 {
		defer windows.CloseHandle(lock)
	}
	if err != nil {
		return errors.New("Only one DAO Trail Lab panel can run at a time. Check the taskbar.")
	}
	exe, err := os.Executable()
	if err != nil {
		return badKit
	}
	load := openKit
	if stockEdition {
		load = openStockKit
	}
	kit, err := load(filepath.Dir(exe))
	if err != nil {
		if stockEdition {
			return badStockKit
		}
		if usbEdition {
			return badUSBKit
		}
		return err
	}
	if usbEdition && !stockEdition {
		if err = checkUSBKit(filepath.Dir(exe), kit); err != nil {
			return err
		}
	}
	local, err := windows.KnownFolderPath(windows.FOLDERID_LocalAppData, 0)
	if err != nil || !filepath.IsAbs(local) {
		return localDisk
	}
	root := filepath.Join(local, "DAO Trail Lab")
	if err := os.MkdirAll(root, 0700); err != nil {
		return localDisk
	}
	wifiName := filepath.Join(root, "pair.dpapi")
	name := wifiName
	if usbEdition {
		name = filepath.Join(root, "pair-usb.dpapi")
	}
	var prior labPair
	if stockEdition {
		prior, err = loadPair(name)
		if err != nil || !prior.valid() || !prior.USBReady || !prior.USBAreaChecked {
			return vcInitialRequired
		}
		defer func() { clear(prior.Key[:]) }()
		root = filepath.Join(root, "VC113")
		if err := os.MkdirAll(root, 0700); err != nil {
			return localDisk
		}
		name = filepath.Join(root, "station.dpapi")
	}
	cfg, err := loadPair(name)
	if err != nil {
		return err
	}

	if usbEdition && !stockEdition && !cfg.valid() {
		// Copy only the saved key and folder into the USB profile at setup.
		// Do not contact the old Wi-Fi address or modify the old pairing.
		cfg, err = loadPair(wifiName)
		if err != nil {
			return err
		}
	}
	defer func() { clear(cfg.Key[:]) }()
	// Keep the original identity requirement across retries of incomplete
	// USB setup. Older Wi-Fi installations have a separate protected profile.
	requirePair := cfg.USBReady
	if usbEdition {
		if _, statErr := os.Stat(wifiName); !os.IsNotExist(statErr) {
			requirePair = true
		}
	}
	paired := cfg.valid() && (usbEdition && cfg.USBReady || !usbEdition && !cfg.USB)
	prefill := cfg.Folder
	if stockEdition && !paired {
		prefill = prior.Folder
	}
	var text atomic.Value
	var link atomic.Uint32
	observe := func(ok bool) {
		if ok {
			link.Store(uint32(labui.Verified))
		} else {
			link.Store(uint32(labui.Waiting))
		}
	}
	progress := func(msg string) { text.Store(msg) }
	var stop context.CancelFunc
	var done chan struct{}
	pause := func() {
		if stop != nil {
			stop()
			<-done
			stop = nil
		}
	}
	defer pause()

	start := func(resume bool) error {
		if stop != nil {
			return errors.New("Already testing.")
		}
		if !cfg.valid() || usbEdition != cfg.USB || cfg.USB && !cfg.USBReady {
			return pairError
		}
		link.Store(uint32(labui.Checking))
		d := companion{key: cfg.Key}
		if usbEdition {
			d.usb = &usbBus{open: openUSBPort}
		} else {
			d.endpoint = netip.AddrPortFrom(cfg.Address, labPort)
		}
		m := &labMachine{root: root, mount: cfg.Folder, pub: kit.pub, factory: kit.base, probe: kit.probe,
			dev: d, platform: "vita", now: time.Now, progress: progress, usb: usbEdition, areaChecked: cfg.USBAreaChecked, contact: observe}
		if stockEdition {
			stock, err := m.stockDevice(d.usb, cfg)
			if err != nil {
				return err
			}
			m.dev = stock
		}
		if resume {
			ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
			defer cancel()
			if err := m.resume(ctx); err != nil {
				if d.usb != nil {
					d.usb.close()
				}
				return errors.New(m.message(err))
			}
		}
		if usbEdition {
			progress("Checking the Vita USB serial connection…")
		} else {
			progress("Waiting for the Vita home screen and the paired module…")
		}
		ctx, cancel := context.WithCancel(context.Background())
		stop = cancel
		done = make(chan struct{})
		go func() {
			defer close(done)
			if d.usb != nil {
				defer d.usb.close()
			}
			m.run(ctx)
		}()
		return nil
	}

	return labui.Run(labui.Settings{Paired: paired, USB: usbEdition, Stock: stockEdition, Folder: prefill, CardConfig: cfg.CardConfig}, labui.Actions{
		CardConfig: func() string { return cfg.CardConfig },
		Setup: func(v labui.Settings) error {
			if usbEdition {
				drive, err := usbDriveRoot(v.FTP)
				if err != nil {
					return err
				}
				if strings.EqualFold(filepath.VolumeName(v.Folder), filepath.VolumeName(drive)) {
					return errors.New("Keep the rclone folder separate from the Vita memory card.")
				}
				pending, err := usbSettings(v.Folder, cfg)
				if err != nil {
					return err
				}
				// Never write a new pairing to a removable drive before
				// Windows has verified its own encrypted recovery copy.
				if !cfg.USBReady {
					if err = storePair(name, pending); err != nil {
						return err
					}
					cfg = pending
				}
				if stockEdition {
					err = vcStageDrive(drive, kit, prior, &pending)
				} else {
					_, err = stageUSBDrive(drive, kit, pending.Key, usbPrevious(), requirePair)
				}
				if err != nil {
					return err
				}
				pending.USBReady = true
				pending.USBAreaChecked = true
				if err = storePair(name, pending); err != nil {
					return err
				}
				cfg = pending
				requirePair = true
				return nil
			}
			next, err := kit.pair(v.Folder, v.FTP)
			if err != nil {
				return err
			}
			if err = storePair(name, next); err != nil {
				return err
			}
			cfg = next
			return nil
		},
		Start:  func() error { return start(false) },
		Status: func() string { msg, _ := text.Load().(string); return msg },
		Link:   func() labui.LinkState { return labui.LinkState(link.Load()) },
		Pause:  pause,
		Resume: func() error { return start(true) },
	})
}
