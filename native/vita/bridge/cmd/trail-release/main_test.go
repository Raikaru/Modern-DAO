package main

import (
	"bytes"
	"crypto/ed25519"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"

	"dao.local/vita/bridge/qapack"
)

func temporaryKey(t *testing.T) (string, string) {
	t.Helper()
	if runtime.GOOS == "windows" {
		t.Skip("publisher keys require POSIX permissions")
	}
	path := filepath.Join(t.TempDir(), "test.key")
	var out bytes.Buffer
	if err := run([]string{"keygen", "-key", path}, &out); err != nil {
		t.Fatal(err)
	}
	seed, err := read(path, ed25519.SeedSize, true)
	if err != nil || len(seed) != ed25519.SeedSize {
		t.Fatal("missing private test seed or incorrect permissions")
	}
	pub := ed25519.NewKeyFromSeed(seed).Public().(ed25519.PublicKey)
	if out.String() != fmt.Sprintf("%x\n", pub) {
		t.Fatal("expected only the public key on stdout")
	}
	return path, strings.TrimSpace(out.String())
}

func TestKeyFiles(t *testing.T) {
	path, _ := temporaryKey(t)
	if err := run([]string{"keygen", "-key", path}, io.Discard); err == nil {
		t.Fatal("replaced an existing key")
	}
	alias := filepath.Join(filepath.Dir(path), "alias.key")
	if err := os.Symlink(path, alias); err != nil {
		t.Fatal(err)
	}
	if _, err := read(alias, ed25519.SeedSize, true); err == nil {
		t.Fatal("accepted a symbolic link to a key")
	}
	if err := os.Chmod(path, 0644); err != nil {
		t.Fatal(err)
	}
	if _, err := read(path, ed25519.SeedSize, true); err == nil {
		t.Fatal("accepted broad permissions")
	}
	root := t.TempDir()
	repo := filepath.Join(root, "repo")
	if err := os.MkdirAll(filepath.Join(repo, ".git"), 0700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(repo, ".git", "HEAD"), nil, 0600); err != nil {
		t.Fatal(err)
	}
	link := filepath.Join(root, "alias")
	if err := os.Symlink(repo, link); err != nil {
		t.Fatal(err)
	}
	for _, dir := range []string{repo, link} {
		if err := run([]string{"keygen", "-key", filepath.Join(dir, "key")}, io.Discard); err == nil {
			t.Fatal("created a key in a repository")
		}
	}
	if err := os.WriteFile(filepath.Join(root, ".git"), nil, 0600); err != nil {
		t.Fatal(err)
	}
	if err := run([]string{"keygen", "-key", filepath.Join(root, "key")}, io.Discard); err == nil {
		t.Fatal("created a key inside a linked worktree")
	}
}

func TestRejectInputs(t *testing.T) {
	key, _ := temporaryKey(t)
	for _, args := range [][]string{
		{}, {"unknown"}, {"keygen"}, {"verify", "-pub", "bad", "-job", "x"},
		{"sign", "-key", key, "-commands", "x", "-out", ".", "-vpk", "dao-area.vpk"},
	} {
		if err := run(args, io.Discard); err == nil {
			t.Fatal("accepted invalid arguments")
		}
	}
}

func TestLocalVPK(t *testing.T) {
	vpk := os.Getenv("DAO_QA_TEST_VPK")
	if vpk == "" {
		t.Skip("set DAO_QA_TEST_VPK to a trusted, local dao-qa.vpk")
	}
	key, pub := temporaryKey(t)
	dir := t.TempDir()
	batch := filepath.Join(dir, "commands.txt")
	if err := os.WriteFile(batch, []byte("status\r\ndenerim-pace\r\n"), 0600); err != nil {
		t.Fatal(err)
	}
	var out bytes.Buffer
	args := []string{"sign", "-key", key, "-vpk", vpk, "-commands", batch, "-out", dir}
	if err := run(args, &out); err != nil {
		t.Fatal(err)
	}
	name := filepath.Join(dir, strings.Fields(out.String())[0])
	verify := []string{"verify", "-pub", pub, "-job", name}
	if err := run(verify, io.Discard); err != nil {
		t.Fatal(err)
	}
	data, err := read(name, qapack.MaxBytes, false)
	if err != nil {
		t.Fatal(err)
	}
	pinned, err := qapack.ParsePublicKey(pub)
	if err != nil {
		t.Fatal(err)
	}
	job, err := qapack.Open(data, pinned, time.Now())
	if err != nil || job.Expires-job.Issued != 48*3600 ||
		strings.Join(job.Commands, " ") != "status denerim-pace" {
		t.Fatal("signed batch did not round trip")
	}
	if err := run(append(args, "-ttl", "169h"), io.Discard); err == nil {
		t.Fatal("accepted overlong job")
	}
	wrong := filepath.Join(dir, "wrong.daq")
	if err := os.Rename(name, wrong); err != nil {
		t.Fatal(err)
	}
	verify[len(verify)-1] = wrong
	if err := run(verify, io.Discard); err == nil {
		t.Fatal("accepted renamed job")
	}
}
