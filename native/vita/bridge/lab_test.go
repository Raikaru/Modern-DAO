//go:build lab

package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/rand"
	"errors"
	"fmt"
	"io"
	"net"
	"net/netip"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"dao.local/vita/bridge/qapack"
)

func TestLabReports(t *testing.T) {
	root := t.TempDir()
	src, dst := filepath.Join(root, "out.txt"), filepath.Join(root, "cloud.txt")
	data := []byte("checked report\n")
	mustSave := func(path string, b []byte) {
		t.Helper()
		if err := saveFile(path, b); err != nil {
			t.Fatal(err)
		}
	}
	mustSave(src, data)
	mustSave(dst, []byte("another document"))
	if err := copyReport(src, dst); err != pendingReport {
		t.Fatal("existing report replaced")
	}
	if got, _ := os.ReadFile(src); !bytes.Equal(got, data) {
		t.Fatal("lost local copy")
	}
	if err := os.Remove(dst); err != nil {
		t.Fatal(err)
	}
	// A completed local write is visible on the next rclone directory refresh.
	partial := filepath.Join(root, ".dao-"+hexDigest(data)+".partial")
	mustSave(partial, data)
	if err := copyReport(src, dst); err != nil {
		t.Fatal(err)
	}
	mustSave(src, data)
	if err := copyReport(src, dst); err != nil {
		t.Fatal("identical retry", err)
	}
	if got, _ := os.ReadFile(dst); !bytes.Equal(got, data) {
		t.Fatal("incomplete copy")
	}
	for _, path := range []string{src, partial} {
		if _, err := os.Stat(path); !os.IsNotExist(err) {
			t.Fatal("stale transfer")
		}
	}
	m := labMachine{root: root, mount: t.TempDir()}
	if m.out("../pair.bin", data) != badLabState || m.out("pair.bin", data) != badLabState {
		t.Fatal("published a non-report")
	}
	if err := os.Mkdir(filepath.Join(root, "out"), 0700); err != nil {
		t.Fatal(err)
	}
	if err := m.out("qa-result-"+sampleID+"-status.txt", data); err != nil {
		t.Fatal(err)
	}
	if err := m.flush(t.Context()); err != syncOffline {
		t.Fatal("unmarked folder", err)
	}
	mustSave(filepath.Join(m.mount, "DAO-VITA-1.txt"), []byte(marker))
	if err := m.flush(t.Context()); err != nil {
		t.Fatal(err)
	}
}

func TestLabFailedRows(t *testing.T) {
	j := &qapack.Job{ID: sampleID, Build: sampleID, Commands: []string{"forest-physics"}}
	m := &labMachine{root: t.TempDir(), mount: t.TempDir(), platform: "vita", factory: j, now: time.Now}
	s, err := m.load()
	if err != nil {
		t.Fatal(err)
	}
	if err = m.begin(s, j); err != nil {
		t.Fatal(err)
	}
	task, err := m.task(s)
	if err != nil {
		t.Fatal(err)
	}
	rows := bytes.ReplaceAll(trailTable(false), []byte(sampleID), []byte(task.id))
	rows = bytes.Replace(rows, []byte(",PASS\n"), []byte(",FAIL\n"), 1)
	if err = m.record(s, task, rows); err != nil {
		t.Fatal(err)
	}
	if s.Ready || !s.Hold || s.Completed[j.ID] != "check-failed" {
		t.Fatal("promoted failed measurements")
	}
	delivered, err := os.ReadFile(filepath.Join(m.root, "out", "qa-result-"+task.id+"-forest-physics.csv"))
	if err != nil || !bytes.Equal(delivered, rows) {
		t.Fatal("lost failed measurements")
	}
	if err := os.WriteFile(filepath.Join(m.root, "state.json"), []byte("{"), 0600); err != nil {
		t.Fatal(err)
	}
	if _, err := m.load(); err != badLabState {
		t.Fatal("continued with a corrupt state file")
	}
}

func TestLabFileBoundary(t *testing.T) {
	for _, ip := range []string{"127.0.0.1", "::1", "192.0.2.1", "0.0.0.0", "169.254.0.1", "224.0.0.1"} {
		cfg := labPair{Folder: t.TempDir(), Address: netip.MustParseAddr(ip), Key: [32]byte{1}}
		if cfg.valid() {
			t.Fatal("invalid address", ip)
		}
	}
	for _, f := range []string{"", "config.txt", "../eboot.bin", "qa-other.suprx", "pair.bin\n", "request.txt"} {
		if _, err := (ftpSession{}).transferTo(labFolder, f, nil, 10); err == nil {
			t.Fatal("accepted unexpected setup file")
		}
	}
	for _, job := range []*qapack.Job{nil, {}, {Commands: []string{"status", "unknown"}}, {Commands: []string{"forest-tour 0"}}} {
		if validJob(job) {
			t.Fatal("accepted incomplete test list")
		}
	}
}

// Only bound to loopback, with one accepted connection and an exact script.
// Echo the three staged files. A bad readback must fail setup before pairing.
func emulateStage(listener net.Listener, expected []stageFile, corrupt bool) error {
	c, err := listener.Accept()
	if err != nil {
		return err
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(12 * time.Second))
	scanner := bufio.NewScanner(c)
	send := func(s string) { fmt.Fprint(c, s+"\r\n") }
	require := func(s string) bool { return scanner.Scan() && scanner.Text() == s }
	send("220 ready")
	for _, pair := range [][2]string{{"USER anonymous", "331 pass"}, {"PASS anonymous@", "230 ok"}, {"TYPE I", "200 binary"}, {"MKD " + labFolder, "550 folder exists"}} {
		if !require(pair[0]) {
			return errors.New("unexpected setup dialog")
		}
		send(pair[1])
	}
	for _, file := range expected {
		for _, verb := range []string{"STOR", "RETR"} {
			if !require("PASV") {
				return errors.New("expected passive file transfer")
			}
			data, err := net.Listen("tcp4", "127.0.0.1:0")
			if err != nil {
				return err
			}
			defer data.Close()
			data.(*net.TCPListener).SetDeadline(time.Now().Add(8 * time.Second))
			port := data.Addr().(*net.TCPAddr).Port
			send(fmt.Sprintf("227 (127,0,0,1,%d,%d)", port>>8, port&255))
			fd, err := data.Accept()
			if err != nil {
				return err
			}
			defer fd.Close()
			fd.SetDeadline(time.Now().Add(8 * time.Second))
			if !require(verb + " " + labFolder + "/" + file.name) {
				return errors.New("unexpected FTP file")
			}
			send("150 transfer")
			if verb == "STOR" {
				got, err := io.ReadAll(io.LimitReader(fd, int64(len(file.data)+1)))
				if err != nil || !bytes.Equal(got, file.data) {
					return errors.New("wrong upload")
				}
			} else if corrupt {
				fd.Write([]byte("x"))
			} else {
				fd.Write(file.data)
			}
			fd.Close()
			data.Close()
			send("226 done")
			if corrupt && verb == "RETR" {
				return nil
			}
		}
	}
	if !require("QUIT") {
		return errors.New("no disconnect")
	}
	return nil
}

func TestLabStaging(t *testing.T) {
	kit := &labKit{base: &qapack.Job{VPK: bytes.Repeat([]byte("vpk"), 50000)}, module: []byte("user module")}
	key := [32]byte{16, 24}
	expected := []stageFile{{"dao-qa.vpk", kit.base.VPK}, {"trailcompanion.suprx", kit.module}, {"pair.bin", key[:]}}
	for _, corrupt := range []bool{false, true} {
		listener, err := net.Listen("tcp4", "127.0.0.1:0")
		if err != nil {
			t.Fatal(err)
		}
		done := make(chan error, 1)
		go func() { done <- emulateStage(listener, expected, corrupt) }()
		err = kit.stage(listener.Addr().(*net.TCPAddr).AddrPort(), key)
		listener.Close()
		if serveErr := <-done; serveErr != nil {
			t.Fatal(serveErr)
		}
		if corrupt && (err == nil || !strings.Contains(err.Error(), "readback")) || !corrupt && err != nil {
			t.Fatal("setup verification failed", err)
		}
	}
}

func TestLabContextCancel(t *testing.T) {
	listener, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	c := companion{endpoint: listener.Addr().(*net.TCPAddr).AddrPort(), key: [32]byte{1, 2, 3}}
	ctx, cancel := context.WithCancel(t.Context())
	defer cancel()
	result := make(chan error, 1)
	go func() { _, err := c.check(ctx); result <- err }()
	listener.(*net.TCPListener).SetDeadline(time.Now().Add(3 * time.Second))
	socket, err := listener.Accept()
	if err != nil {
		t.Fatal(err)
	}
	defer socket.Close()
	cancel()
	select {
	case err := <-result:
		if err == nil {
			t.Fatal("accepted incomplete response")
		}
	case <-time.After(2 * time.Second):
		t.Fatal("cancellation did not interrupt the call")
	}
}

func TestLabReleaseKit(t *testing.T) {
	root := os.Getenv("TRAIL_LAB_KIT")
	if root == "" {
		t.Skip("run with the kit builder's local public pins")
	}
	opener, module := openKit, "trailcompanion.suprx"
	if stockEdition {
		opener, module = openStockKit, stockUserName
	}
	kit, err := opener(root)
	if err != nil {
		t.Fatal(err)
	}
	if stockEdition {
		checkStockStaging(t, kit)
	} else if bytes.Count(kit.module, kit.pub) != 1 || !strings.Contains(string(kit.module), "DAOQA0001") {
		t.Fatal("wrong module pin or test title")
	}
	if strings.Join(kit.base.Commands, " ") != "status forest-physics forest-walk" ||
		strings.Join(kit.probe.Commands, " ") != "status denerim-physics ruins-walk" {
		t.Fatal("unexpected installation checks")
	}
	if bytes.Equal(kit.base.Self, kit.probe.Self) {
		t.Fatal("no executable update to prove")
	}
	if usbEdition && !stockEdition {
		if err = checkUSBKit(root, kit); err != nil {
			t.Fatal(err)
		}
		card := t.TempDir()
		for _, d := range []string{"data", "app"} {
			if err = os.Mkdir(filepath.Join(card, d), 0700); err != nil {
				t.Fatal(err)
			}
		}
		usbTestAreas(t, card)
		dir, err := os.OpenRoot(card)
		if err != nil {
			t.Fatal(err)
		}
		defer dir.Close()
		var testKey [32]byte
		if _, err = rand.Read(testKey[:]); err != nil {
			t.Fatal(err)
		}
		if stage, err := stageUSBVolume(dir, kit, testKey, usbPrevious(), false); err != nil || !stage.TitleStaged || !stage.ModuleChanged {
			t.Fatal("initial USB staging", err)
		}
		if stage, err := stageUSBVolume(dir, kit, testKey, usbPrevious(), true); err != nil || stage.TitleStaged || stage.ModuleChanged {
			t.Fatal("repeat USB staging", err)
		}
		driver := filepath.Join(card, "data", usbStageFolder, usbStageDriverName)
		if data, err := os.ReadFile(driver); err != nil || hexDigest(data) != usbDriverSHA {
			t.Fatal("USB provider mismatch")
		}
		if err := os.WriteFile(driver, []byte("unexpected"), 0600); err != nil {
			t.Fatal(err)
		}
		if _, err := stageUSBVolume(dir, kit, testKey, usbPrevious(), true); err == nil {
			t.Fatal("replaced unknown provider")
		}
	}
	fake := t.TempDir()
	for _, name := range []string{"baseline.daq", "update-test.daq", module} {
		data, err := os.ReadFile(filepath.Join(root, name))
		if err != nil {
			t.Fatal(err)
		}
		if err = saveFile(filepath.Join(fake, name), data); err != nil {
			t.Fatal(err)
		}
	}
	for _, name := range []string{"baseline.daq", "update-test.daq", module} {
		file := filepath.Join(fake, name)
		data, err := os.ReadFile(file)
		if err != nil {
			t.Fatal(err)
		}
		data[len(data)-1] ^= 1
		if err = saveFile(file, data); err != nil {
			t.Fatal(err)
		}
		if _, err = opener(fake); err == nil {
			t.Fatal("accepted altered kit", name)
		}
		data[len(data)-1] ^= 1
		if err = saveFile(file, data); err != nil {
			t.Fatal(err)
		}
	}
}
