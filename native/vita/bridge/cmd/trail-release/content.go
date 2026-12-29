package main

import (
	"bytes"
	"crypto/ed25519"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"time"

	"dao.local/vita/bridge/campaignpack"
)

// Content publishing deliberately accepts one already converted directory.
// Never recurse into an installation, save tree, link or unknown folder.
func content(key, root, dir string, ttl time.Duration, out io.Writer) error {
	keyFile, err := privatePath(key)
	if err != nil {
		return err
	}
	seed, err := read(keyFile, ed25519.SeedSize, true)
	if err != nil || len(seed) != ed25519.SeedSize {
		return errors.New("could not read publisher key")
	}
	priv := ed25519.NewKeyFromSeed(seed)
	var names []string
	err = filepath.WalkDir(root, func(path string, d os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		logical, err := filepath.Rel(root, path)
		if err != nil {
			return err
		}
		if d.IsDir() {
			if logical != "." && logical != "areas" && logical != "scenes" {
				return campaignpack.ErrInvalid
			}
			return nil
		}
		if !d.Type().IsRegular() || len(names) >= 1200 {
			return campaignpack.ErrInvalid
		}
		names = append(names, filepath.ToSlash(logical))
		return nil
	})
	if err != nil {
		return err
	}
	// Never publish inside a worktree or mutate an existing output.
	dest, err := privatePath(dir)
	if err != nil {
		return err
	}
	if err = os.Mkdir(dest, 0700); err != nil {
		return err
	}
	fetch := func(name string, limit int) ([]byte, error) {
		return read(filepath.Join(root, filepath.FromSlash(name)), int64(limit), false)
	}
	emit := func(name string, data []byte) error { return writeNew(filepath.Join(dest, name), data) }
	pkg, err := campaignpack.Publish(names, fetch, emit, priv, time.Now(), ttl)
	if err != nil {
		return err
	}
	fromDisk := func(name string, limit int) ([]byte, error) {
		return read(filepath.Join(dest, name), int64(limit), false)
	}
	b, err := fromDisk(pkg.Name(), campaignpack.MaxManifest)
	if err != nil {
		return err
	}
	verified, err := campaignpack.Open(b, priv.Public().(ed25519.PublicKey), time.Now())
	if err != nil || verified.Name() != pkg.Name() {
		return campaignpack.ErrUnverified
	}
	err = verified.Each(fromDisk, func(file campaignpack.Record, data []byte) error {
		if file.Catalog() {
			return nil
		}
		// Re-read the original by its logical path, never a digest path.
		expected, e := fetch(file.Resource(), file.Bytes())
		if e != nil || !bytes.Equal(data, expected) {
			return campaignpack.ErrInvalid
		}
		return nil
	})
	if err != nil {
		return err
	}
	_, err = fmt.Fprintf(out, "verified %s files=%d parts=%d bytes=%d\n",
		verified.Name(), verified.Count(), len(verified.PartNames()), verified.Size())
	return err
}
