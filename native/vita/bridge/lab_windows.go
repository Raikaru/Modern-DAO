//go:build lab && amd64

package main

import (
	"context"
	"encoding/json"
	"errors"
	"net/netip"
	"os"
	"path/filepath"
	"sync/atomic"
	"time"
	"unsafe"

	"dao.local/vita/bridge/labui"
	"golang.org/x/sys/windows"
)

var pairError = errors.New("Windows could not protect or open this pairing. Use the original Windows account. See Start-Here.txt for re-pairing.")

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
	kit, err := openKit(filepath.Dir(exe))
	if err != nil {
		return err
	}
	local, err := windows.KnownFolderPath(windows.FOLDERID_LocalAppData, 0)
	if err != nil || !filepath.IsAbs(local) {
		return localDisk
	}
	root := filepath.Join(local, "DAO Trail Lab")
	if err := os.MkdirAll(root, 0700); err != nil {
		return localDisk
	}
	name := filepath.Join(root, "pair.dpapi")
	cfg, err := loadPair(name)
	if err != nil {
		return err
	}

	var text atomic.Value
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
		if !cfg.valid() {
			return pairError
		}
		d := companion{endpoint: netip.AddrPortFrom(cfg.Address, labPort), key: cfg.Key}
		m := &labMachine{root: root, mount: cfg.Folder, pub: kit.pub, factory: kit.base, probe: kit.probe,
			dev: d, platform: "vita", now: time.Now, progress: progress}
		if resume {
			ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
			defer cancel()
			if err := m.resume(ctx); err != nil {
				return errors.New(labMessage(err))
			}
		}
		progress("Waiting for the Vita home screen and the paired module…")
		ctx, cancel := context.WithCancel(context.Background())
		stop = cancel
		done = make(chan struct{})
		go func() { defer close(done); m.run(ctx) }()
		return nil
	}

	return labui.Run(labui.Settings{Paired: cfg.valid()}, labui.Actions{
		Setup: func(v labui.Settings) error {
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
		Pause:  pause,
		Resume: func() error { return start(true) },
	})
}

func main() {
	if err := runPanel(); err != nil {
		windows.MessageBox(0, windows.StringToUTF16Ptr(err.Error()), windows.StringToUTF16Ptr("DAO Trail Lab"), windows.MB_ICONERROR)
		os.Exit(1)
	}
}
