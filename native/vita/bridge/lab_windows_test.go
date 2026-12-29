//go:build lab && amd64

package main

import (
	"bytes"
	"crypto/rand"
	"net/netip"
	"os"
	"path/filepath"
	"testing"
)

func TestLabWindowsPairing(t *testing.T) {
	root := t.TempDir()
	name := filepath.Join(root, "pair.dpapi")
	if first, err := loadPair(name); err != nil || first.valid() {
		t.Fatal("new install", err)
	}
	pair := labPair{Folder: root, Address: netip.MustParseAddr("192.168.1.10")}
	rand.Read(pair.Key[:])
	if err := storePair(name, pair); err != nil {
		t.Fatal(err)
	}
	if saved, err := loadPair(name); err != nil || saved != pair {
		t.Fatal("DPAPI round trip", err)
	}
	data, err := os.ReadFile(name)
	if err != nil || len(data) < 32 || bytes.Contains(data, pair.Key[:]) || bytes.Contains(data, []byte(root)) {
		t.Fatal("unexpected persisted data")
	}
	data[len(data)-3] ^= 1
	if err := os.WriteFile(name, data, 0600); err != nil {
		t.Fatal(err)
	}
	if _, err = loadPair(name); err == nil {
		t.Fatal("accepted broken settings")
	}
	rand.Read(pair.Key[:])
	if err := storePair(name, pair); err != nil {
		t.Fatal("replace", err)
	}
}
