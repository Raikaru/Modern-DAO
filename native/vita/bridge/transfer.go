package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net"
	"net/netip"
	"net/textproto"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"time"
)

// The package digest is supplied when building a release. No package or
// address can be selected through the synchronized folder.
var packageDigest string

const (
	packageName  = "dao-physics.vpk"
	deviceFolder = "/ux0:/data/dao-physics"
	labFolder    = "/ux0:/data/dao-trail-qa"
	maxPackage   = 16 << 20
)

func parseAddress(s string) (netip.AddrPort, error) {
	s = strings.TrimSuffix(strings.TrimPrefix(strings.TrimSpace(s), "ftp://"), "/")
	if !strings.Contains(s, ":") {
		s += ":1337"
	}
	a, err := netip.ParseAddrPort(s)
	if err != nil || !a.Addr().Is4() || (!a.Addr().IsPrivate() && a.Addr() != netip.MustParseAddr("127.0.0.1")) || a.Port() == 0 {
		return netip.AddrPort{}, errors.New("enter the private IPv4 address shown in VitaShell, including its port")
	}
	return a, nil
}

func readSmall(path string, limit int64) ([]byte, error) {
	info, err := os.Lstat(path)
	if err != nil {
		return nil, err
	}
	if !info.Mode().IsRegular() || info.Size() > limit {
		return nil, errors.New("unexpected file type or size")
	}
	file, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	data, err := io.ReadAll(io.LimitReader(file, limit+1))
	if err != nil {
		return nil, err
	}
	if int64(len(data)) != info.Size() {
		return nil, errors.New("file size changed while reading")
	}
	return data, nil
}

func loadPackage() ([]byte, error) {
	return findPackage(packageName, packageDigest)
}

func findPackage(name, digest string) ([]byte, error) {
	exe, err := os.Executable()
	if err != nil {
		return nil, err
	}
	b, err := readSmall(filepath.Join(filepath.Dir(exe), name), maxPackage)
	if err != nil {
		return nil, fmt.Errorf("extract the ZIP first and keep the app beside this helper: %w", err)
	}
	hash := sha256.Sum256(b)
	if len(b) < 4096 || hex.EncodeToString(hash[:]) != digest {
		return nil, errors.New("the VPK does not match this version of the helper")
	}
	return b, nil
}

// Ignore the advertised IP. The data channel stays on the device selected
// by the owner, including when VitaShell reports another network interface.
var passive = regexp.MustCompile("\\((?:[0-9]{1,3},){4}([0-9]{1,3}),([0-9]{1,3})\\)")

func passivePort(message string) (uint16, error) {
	m := passive.FindStringSubmatch(message)
	if m != nil {
		hi, _ := strconv.Atoi(m[1])
		lo, _ := strconv.Atoi(m[2])
		port := hi*256 + lo
		if hi < 256 && lo < 256 && port > 0 {
			return uint16(port), nil
		}
	}
	return 0, errors.New("invalid passive FTP response")
}

type ftpSession struct {
	ctrl *textproto.Conn
	host netip.Addr
}

func (f ftpSession) command(line string, allowed ...int) (int, string, error) {
	if line != "" {
		if err := f.ctrl.PrintfLine("%s", line); err != nil {
			return 0, "", err
		}
	}
	code, msg, err := f.ctrl.ReadResponse(0)
	if err != nil {
		return 0, "", err
	}
	for _, a := range allowed {
		if code == a {
			return code, msg, nil
		}
	}
	return code, "", fmt.Errorf("VitaShell FTP returned %d", code)
}

func (f ftpSession) transfer(name string, src []byte, limit int64) ([]byte, error) {
	return f.transferTo(deviceFolder, name, src, limit)
}

func (f ftpSession) transferTo(folder, name string, src []byte, limit int64) ([]byte, error) {
	if !(folder == deviceFolder && (name == packageName || name == "link.txt")) &&
		!(folder == labFolder && (name == "dao-qa.vpk" || name == "trailcompanion.suprx" || name == "pair.bin" ||
			(name == "link-state.txt" || name == "trail-link-v1.bak") && src == nil || name == "trail-link.tmp")) &&
		!(folder == areaFolder && areaFile(name)) {
		return nil, errors.New("unknown file")
	}
	_, msg, err := f.command("PASV", 227)
	if err != nil {
		return nil, err
	}
	port, err := passivePort(msg)
	if err != nil {
		return nil, err
	}
	conn, err := net.DialTimeout("tcp4", netip.AddrPortFrom(f.host, port).String(), 5*time.Second)
	if err != nil {
		return nil, err
	}
	defer conn.Close()
	timeout := 4 * time.Minute
	if folder == labFolder {
		timeout = 60 * time.Second
	}
	conn.SetDeadline(time.Now().Add(timeout))
	op := "STOR"
	if src == nil {
		op = "RETR"
	}
	if _, _, err = f.command(op+" "+folder+"/"+name, 125, 150); err != nil {
		return nil, err
	}
	var received []byte
	if src == nil {
		received, err = io.ReadAll(io.LimitReader(conn, limit+1))
	} else {
		_, err = io.Copy(conn, bytes.NewReader(src))
	}
	if err != nil {
		return nil, err
	}
	if err = conn.Close(); err != nil {
		return nil, err
	}
	if _, _, err = f.command("", 226, 250); err != nil {
		return nil, err
	}
	return received, nil
}

func stage(address netip.AddrPort, app []byte, pair string) error {
	return stageFiles(address, deviceFolder, []stageFile{{packageName, app}, {"link.txt", []byte(pair)}})
}

type stageFile struct {
	name string
	data []byte
}

func stageFiles(address netip.AddrPort, folder string, files []stageFile) error {
	if folder != deviceFolder && folder != areaFolder && folder != labFolder {
		return errors.New("invalid staging destination")
	}
	deadline := 2 * time.Minute
	if folder == areaFolder {
		deadline = 20 * time.Minute
	}
	return withVitaShell(address, deadline, func(f ftpSession) error {
		return stageSession(f, folder, files)
	})
}

func withVitaShell(address netip.AddrPort, deadline time.Duration, use func(ftpSession) error) error {
	conn, err := net.DialTimeout("tcp4", address.String(), 5*time.Second)
	if err != nil {
		return err
	}
	defer conn.Close()
	conn.SetDeadline(time.Now().Add(deadline))
	f := ftpSession{textproto.NewConn(conn), address.Addr()}
	defer f.ctrl.Close()
	if _, _, err = f.command("", 220); err != nil {
		return err
	}
	code, _, err := f.command("USER anonymous", 230, 331)
	if err != nil {
		return err
	}
	if code == 331 {
		if _, _, err = f.command("PASS anonymous@", 230); err != nil {
			return err
		}
	}
	if _, _, err = f.command("TYPE I", 200); err != nil {
		return err
	}
	if err := use(f); err != nil {
		return err
	}
	f.ctrl.PrintfLine("QUIT")
	return nil
}

func stageSession(f ftpSession, folder string, files []stageFile) error {
	// Some servers report an existing directory as 550. Verify the upload.
	if _, _, err := f.command("MKD "+folder, 226, 250, 257, 521, 550); err != nil {
		return err
	}
	for i, item := range files {
		if folder == areaFolder {
			fmt.Printf("%d/%d  Sending and checking %s  (%.2f MiB)\n", i+1, len(files), item.name, float64(len(item.data))/(1<<20))
		}
		if _, err := f.transferTo(folder, item.name, item.data, 0); err != nil {
			return fmt.Errorf("sending %s: %w", item.name, err)
		}
		got, err := f.transferTo(folder, item.name, nil, int64(len(item.data)))
		if err != nil {
			return fmt.Errorf("checking %s: %w", item.name, err)
		}
		if !bytes.Equal(item.data, got) {
			return fmt.Errorf("readback failed for %s", item.name)
		}
	}
	return nil
}
