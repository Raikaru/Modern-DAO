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
	exe, err := os.Executable()
	if err != nil {
		return nil, err
	}
	b, err := readSmall(filepath.Join(filepath.Dir(exe), packageName), maxPackage)
	if err != nil {
		return nil, fmt.Errorf("extract the ZIP first and keep the app beside this helper: %w", err)
	}
	hash := sha256.Sum256(b)
	if len(b) < 4096 || hex.EncodeToString(hash[:]) != packageDigest {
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
	if name != packageName && name != "link.txt" {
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
	conn.SetDeadline(time.Now().Add(50 * time.Second))
	op := "STOR"
	if src == nil {
		op = "RETR"
	}
	if _, _, err = f.command(op+" "+deviceFolder+"/"+name, 125, 150); err != nil {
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
	conn, err := net.DialTimeout("tcp4", address.String(), 5*time.Second)
	if err != nil {
		return err
	}
	defer conn.Close()
	conn.SetDeadline(time.Now().Add(2 * time.Minute))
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
	// Some servers report an existing directory as 550. Verify the upload.
	if _, _, err = f.command("MKD "+deviceFolder, 250, 257, 521, 550); err != nil {
		return err
	}
	for _, item := range []struct {
		name string
		data []byte
	}{{packageName, app}, {"link.txt", []byte(pair)}} {
		if _, err = f.transfer(item.name, item.data, 0); err != nil {
			return fmt.Errorf("sending %s: %w", item.name, err)
		}
		got, err := f.transfer(item.name, nil, int64(len(item.data)))
		if err != nil {
			return fmt.Errorf("checking %s: %w", item.name, err)
		}
		if !bytes.Equal(item.data, got) {
			return fmt.Errorf("readback failed for %s", item.name)
		}
	}
	f.ctrl.PrintfLine("QUIT")
	return nil
}
