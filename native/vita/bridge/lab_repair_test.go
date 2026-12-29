//go:build lab && linkcheck

package main

import (
	"bufio"
	"bytes"
	"context"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"testing"
	"time"
)

// Mock only the small subset of VitaShell used in this one-time repair.
// Every session binds an ephemeral loopback port. The optional config
// check accepts SIZE only. Reading either file, the pairing or the VPK
// fails the test.
type labShellMock struct {
	t      *testing.T
	files  map[string][]byte
	fail   string
	stores int
	config map[string]string
}

func (v *labShellMock) session(fn func(ftpSession) error) error {
	l, err := net.ListenTCP("tcp4", &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		v.t.Fatal(err)
	}
	defer l.Close()
	l.SetDeadline(time.Now().Add(5 * time.Second))
	done := make(chan error, 1)
	go func() { done <- v.serve(l) }()
	result := withVitaShell(l.Addr().(*net.TCPAddr).AddrPort(), 8*time.Second, fn)
	if err := <-done; err != nil {
		v.t.Fatal(err)
	}
	return result
}

func (v *labShellMock) serve(l *net.TCPListener) error {
	c, err := l.Accept()
	if err != nil {
		return err
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(7 * time.Second))
	in := bufio.NewScanner(c)
	send := func(s string) { fmt.Fprint(c, s+"\r\n") }
	send("220 ready")
	for _, item := range [][2]string{{"USER anonymous", "331 password"}, {"PASS anonymous@", "230 ok"}, {"TYPE I", "200 binary"}} {
		if !in.Scan() || in.Text() != item[0] {
			return errors.New("unexpected FTP login")
		}
		send(item[1])
	}
	var data *net.TCPListener
	var from string
	for in.Scan() {
		line := in.Text()
		if line == "QUIT" {
			return nil
		}
		if reply, ok := v.config[line]; ok {
			send(reply)
			continue
		}
		if line == "PASV" {
			data, err = net.ListenTCP("tcp4", &net.TCPAddr{IP: net.IPv4(127, 0, 0, 1)})
			if err != nil {
				return err
			}
			defer data.Close()
			data.SetDeadline(time.Now().Add(5 * time.Second))
			p := data.Addr().(*net.TCPAddr).Port
			send(fmt.Sprintf("227 (127,0,0,1,%d,%d)", p/256, p%256))
			continue
		}
		verb, name, ok := strings.Cut(line, " "+labFolder+"/")
		if !ok || (name != moduleName && name != tempModuleName && name != oldModuleName && name != "link-state.txt") {
			return errors.New("unexpected file or folder")
		}
		b, present := v.files[name]
		switch verb {
		case "SIZE":
			if v.fail == "stat" {
				send("502 unavailable")
			} else if present {
				send("213 " + strconv.Itoa(len(b)))
			} else {
				send("550 missing")
			}
		case "RETR", "STOR":
			if data == nil {
				return errors.New("missing passive socket")
			}
			d, err := data.Accept()
			data.Close()
			data = nil
			if err != nil {
				return err
			}
			defer d.Close()
			d.SetDeadline(time.Now().Add(5 * time.Second))
			if verb == "RETR" && (!present || name == tempModuleName && v.fail == "unreadable") ||
				verb == "STOR" && v.fail == "denied" {
				d.Close()
				send("550 missing")
				continue
			}
			send("150 data")
			if verb == "STOR" {
				if name != tempModuleName {
					return errors.New("unexpected write")
				}
				v.stores++
				v.files[name], err = io.ReadAll(io.LimitReader(d, maxModule+1))
			} else {
				if v.fail == "corrupt" && name == tempModuleName {
					b = []byte("unexpected")
				}
				_, err = d.Write(b)
			}
			d.Close()
			if err != nil {
				return err
			}
			send("226 complete")
		case "RNFR":
			if !present {
				return errors.New("attempt to rename missing file")
			}
			from = name
			send("350 next")
		case "RNTO":
			if present || from == "" {
				return errors.New("unexpected rename destination")
			}
			if from == tempModuleName && v.fail == "rename" {
				send("550 failed")
				send("226 extra reply")
				return nil
			}
			v.files[name] = v.files[from]
			delete(v.files, from)
			if from == tempModuleName && v.fail == "lost" {
				return nil
			}
			if from == moduleName && v.fail == "interrupted" {
				return nil
			}
			from = ""
			if v.fail == "standard" {
				send("250 ok")
			} else {
				send("226 rename complete")
			}
		default:
			return errors.New("unexpected FTP action")
		}
	}
	return nil
}

func TestLabCheckRepair(t *testing.T) {
	a, b := bytes.Repeat([]byte("old"), 1500), bytes.Repeat([]byte("new"), 1500)
	prev, current := priorCompanionSHA, companionSHA
	priorCompanionSHA, companionSHA = hexDigest(a), hexDigest(b)
	defer func() { priorCompanionSHA, companionSHA = prev, current }()
	for _, reason := range []string{"success", "standard", "corrupt", "rename", "lost", "interrupted",
		"foreign", "existing", "changed", "unverified", "stat", "denied", "unreadable"} {
		t.Run(reason, func(t *testing.T) {
			v := labShellMock{t: t, files: map[string][]byte{moduleName: a}, fail: reason}
			var r linkReport
			if err := r.inspect(v.session, false); err != nil || r.Module != "first" || v.stores != 0 || r.Visible != "" {
				t.Fatal("expected read-only inspection", err)
			}
			next := b
			if reason == "foreign" {
				v.files[moduleName] = []byte("other")
			}
			if reason == "existing" {
				v.files[oldModuleName] = a
			}
			if reason == "changed" {
				v.files[moduleName] = b
			}
			if reason == "unverified" {
				next = bytes.Repeat([]byte("bad"), 1500)
			}
			original := v.files[moduleName]
			err := replaceModule(v.session, next)
			outcome := map[string]string{
				"success": "verified", "standard": "verified", "lost": "verified",
				"corrupt": "mismatch", "rename": "restored", "interrupted": "restored",
				"foreign": "unexpected-module", "existing": "backup-exists", "changed": "unexpected-module",
				"unverified": "unexpected-module", "stat": "backup-check", "denied": "upload",
				"unreadable": "readback",
			}
			if r.recordUpdate(err) == "" || r.Action != outcome[reason] {
				t.Fatal("wrong update diagnosis", r.Action)
			}
			switch reason {
			case "success", "standard", "lost":
				if err != nil || !bytes.Equal(v.files[moduleName], b) || !bytes.Equal(v.files[oldModuleName], a) || v.stores != 1 {
					t.Fatal("expected a verified switch", err)
				}
				if r.inspect(v.session, false) == nil || r.Module != "diagnostic" {
					t.Fatal("expected missing startup note")
				}
				v.files["link-state.txt"] = []byte("DAO-LINK-02 NETCTL 80412102\n")
				if r.inspect(v.session, false) != nil || r.Step != "NETCTL" || r.Result != "80412102" {
					t.Fatal("expected allowlisted status")
				}
				if replaceModule(v.session, b) == nil || v.stores != 1 {
					t.Fatal("unexpected second update")
				}
			case "interrupted", "rename":
				if err != restoredModule || !bytes.Equal(v.files[moduleName], a) {
					t.Fatal("expected rollback", err)
				}
			default:
				if err == nil || !bytes.Equal(original, v.files[moduleName]) ||
					reason != "corrupt" && reason != "unreadable" && v.stores != 0 {
					t.Fatal("unexpected change", err)
				}
			}
		})
	}
}

func TestLabCheckLocations(t *testing.T) {
	module := bytes.Repeat([]byte("first"), 1024)
	previous := priorCompanionSHA
	priorCompanionSHA = hexDigest(module)
	defer func() { priorCompanionSHA = previous }()
	for _, sample := range []struct{ ux, ur, want string }{
		{"213 405", "213 902", "both"},
		{"550 missing", "213 902", "ur0"},
		{"213 405", "550 missing", "ux0"},
		{"550 missing", "550 unavailable", "neither"},
		{"502 not supported", "213 902", "unknown"},
		{"213 invalid", "213 902", "unknown"},
	} {
		v := labShellMock{t: t, files: map[string][]byte{moduleName: module}, config: map[string]string{
			"SIZE /ux0:/tai/config.txt": sample.ux,
			"SIZE /ur0:/tai/config.txt": sample.ur,
		}}
		var r linkReport
		if err := r.inspect(v.session, true); err != nil || r.Visible != sample.want || r.visibilityMessage() == "" || v.stores != 0 {
			t.Fatal("unexpected file visibility or write", r.Visible, sample.want, err)
		}
	}
}

func TestLabCheckReport(t *testing.T) {
	for err, want := range map[error]string{uncertainSwap: "unconfirmed", recheckFailed: "recheck", io.EOF: "ftp-reconnect"} {
		var r linkReport
		if r.recordUpdate(err) == "" || r.Action != want {
			t.Fatal("wrong update action", r.Action)
		}
	}
	for _, line := range []string{"", "DAO-LINK-02 IP 00000000\n", "DAO-LINK-02 WIFI address\n", "DAO-LINK-02 WIFI 00000000\nextra", "DAO-LINK-02 WIFI 00000000\n\n"} {
		var r linkReport
		if r.setNote([]byte(line)) {
			t.Fatal("unexpected startup data accepted")
		}
	}
	dir := t.TempDir()
	r := linkReport{Issue: linkRefused, Module: "diagnostic"}
	if !r.setNote([]byte("DAO-LINK-02 WIFI 00000002\n")) || r.save(dir) == nil {
		t.Fatal("note or marker failure")
	}
	if err := os.WriteFile(filepath.Join(dir, "DAO-VITA-1.txt"), []byte(marker), 0600); err != nil {
		t.Fatal(err)
	}
	if r.save(dir) != nil || r.save(dir) != nil {
		t.Fatal("report publication")
	}
	files, _ := filepath.Glob(filepath.Join(dir, "qa-link-*.json"))
	if len(files) != 1 {
		t.Fatal("expected one report")
	}
	got, err := os.ReadFile(files[0])
	if err != nil || string(got) != `{"link":"refused","module":"diagnostic","stage":"WIFI","code":"00000002"}`+"\n" {
		t.Fatal("unexpected report fields")
	}
}

func TestLabCheckErrors(t *testing.T) {
	for err, want := range map[error]linkIssue{
		nil: linkOK, io.EOF: linkStopped, context.DeadlineExceeded: linkSlow, syscall.Errno(10061): linkRefused,
		syscall.Errno(10065): linkOffline, badPair: linkRejected, syscall.ECONNREFUSED: linkRefused, io.ErrUnexpectedEOF: linkStopped,
	} {
		if err != nil {
			err = &net.OpError{Op: "private destination", Err: err}
		}
		i := classifyLink(err)
		if i != want || strings.Contains(i.message(), "private destination") {
			t.Fatal(i, want)
		}
	}
}
