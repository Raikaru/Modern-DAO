// Command trail-release creates and verifies offline DAO Trail QA jobs.
package main

import (
	"crypto/ed25519"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"time"

	"dao.local/vita/bridge/qapack"
)

const usage = `Usage:
  trail-release keygen -key /private/path/publisher.key
  trail-release sign -key /private/path/publisher.key -vpk dao-qa.vpk -commands batch.txt -out DIRECTORY [-ttl 48h]
  trail-release content -key /private/path/publisher.key -root CAMPAIGN -out NEW_PRIVATE_DIRECTORY [-ttl 48h]
  trail-release verify -pub HEX -job qa-ID.daq`

func main() {
	if err := run(os.Args[1:], os.Stdout); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func run(args []string, out io.Writer) error {
	if len(args) == 0 {
		return errors.New(usage)
	}
	f := flag.NewFlagSet(args[0], flag.ContinueOnError)
	f.SetOutput(io.Discard)
	switch args[0] {
	case "content":
		key := f.String("key", "", "")
		root := f.String("root", "", "")
		dir := f.String("out", "", "")
		ttl := f.Duration("ttl", 48*time.Hour, "")
		if f.Parse(args[1:]) != nil || f.NArg() != 0 || *key == "" || *root == "" || *dir == "" {
			return errors.New(usage)
		}
		return content(*key, *root, *dir, *ttl, out)
	case "keygen":
		path := f.String("key", "", "")
		if f.Parse(args[1:]) != nil || f.NArg() != 0 || *path == "" {
			return errors.New(usage)
		}
		keyFile, err := privatePath(*path)
		if err != nil {
			return err
		}
		pub, private, err := ed25519.GenerateKey(nil)
		if err != nil {
			return err
		}
		if err := writeNew(keyFile, private.Seed()); err != nil {
			return err
		}
		_, err = fmt.Fprintf(out, "%x\n", pub)
		return err
	case "sign":
		key := f.String("key", "", "")
		vpk := f.String("vpk", "", "")
		batch := f.String("commands", "", "")
		dir := f.String("out", "", "")
		ttl := f.Duration("ttl", 48*time.Hour, "")
		if f.Parse(args[1:]) != nil || f.NArg() != 0 || *key == "" || *vpk == "" || *batch == "" || *dir == "" {
			return errors.New(usage)
		}
		return sign(*key, *vpk, *batch, *dir, *ttl, out)
	case "verify":
		pub := f.String("pub", "", "")
		file := f.String("job", "", "")
		if f.Parse(args[1:]) != nil || f.NArg() != 0 || *pub == "" || *file == "" {
			return errors.New(usage)
		}
		key, err := qapack.ParsePublicKey(*pub)
		if err != nil {
			return err
		}
		data, err := read(*file, qapack.MaxBytes, false)
		if err != nil {
			return err
		}
		job, err := qapack.Open(data, key, time.Now())
		if err != nil {
			return err
		}
		if filepath.Base(*file) != job.Name() {
			return errors.New("job filename does not match the signed ID")
		}
		return describe(out, job)
	default:
		return errors.New(usage)
	}
}

func sign(key, vpk, batch, dir string, ttl time.Duration, out io.Writer) error {
	if filepath.Base(vpk) != qapack.VPKName {
		return fmt.Errorf("expected %s", qapack.VPKName)
	}
	keyFile, err := privatePath(key)
	if err != nil {
		return err
	}
	seed, err := read(keyFile, ed25519.SeedSize, true)
	if err != nil {
		return err
	}
	if len(seed) != ed25519.SeedSize {
		return errors.New("incorrect publisher key size")
	}
	private := ed25519.NewKeyFromSeed(seed)
	app, err := read(vpk, qapack.MaxBytes, false)
	if err != nil {
		return err
	}
	rows, err := read(batch, qapack.MaxCommands*(qapack.MaxCommandBytes+2), false)
	if err != nil {
		return err
	}
	lines := strings.ReplaceAll(string(rows), "\r\n", "\n")
	commands := strings.Split(strings.TrimSuffix(lines, "\n"), "\n")
	data, err := qapack.Sign(app, commands, private, time.Now(), ttl)
	if err != nil {
		return err
	}
	job, err := qapack.Open(data, private.Public().(ed25519.PublicKey), time.Now())
	if err != nil {
		return err
	}
	if err := writeNew(filepath.Join(dir, job.Name()), data); err != nil {
		return err
	}
	return describe(out, job)
}

func describe(out io.Writer, job *qapack.Job) error {
	_, err := fmt.Fprintf(out, "%s build=%s rows=%d expires=%s\n",
		job.Name(), job.Build, len(job.Commands), time.Unix(job.Expires, 0).UTC().Format(time.RFC3339))
	return err
}

// Use a POSIX filesystem for publisher keys. The Windows manager only
// verifies jobs with the pinned public key and never needs the private key.
func privatePath(name string) (string, error) {
	if runtime.GOOS == "windows" {
		return "", errors.New("use a POSIX publisher host that enforces mode 0600")
	}
	dir, err := filepath.Abs(filepath.Dir(name))
	if err != nil {
		return "", err
	}
	dir, err = filepath.EvalSymlinks(dir)
	if err != nil {
		return "", err
	}
	for current := dir; ; current = filepath.Dir(current) {
		marker := filepath.Join(current, ".git")
		info, err := os.Lstat(marker)
		if err == nil && info.IsDir() {
			// A repository has HEAD. Some sandbox mount points have an
			// empty .git directory. Worktrees can use a .git file.
			_, err = os.Lstat(filepath.Join(marker, "HEAD"))
		}
		if err == nil {
			return "", errors.New("keep the publisher key outside source repositories")
		} else if !os.IsNotExist(err) {
			return "", err
		}
		if filepath.Dir(current) == current {
			break
		}
	}
	return filepath.Join(dir, filepath.Base(name)), nil
}

func read(name string, limit int64, private bool) ([]byte, error) {
	entry, err := os.Lstat(name)
	if err != nil {
		return nil, err
	}
	if !entry.Mode().IsRegular() || entry.Size() > limit {
		return nil, errors.New("expected a bounded regular file")
	}
	f, err := os.Open(name)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || !os.SameFile(info, entry) || !info.Mode().IsRegular() {
		return nil, errors.New("input file changed")
	}
	if private && info.Mode() != 0600 {
		return nil, errors.New("publisher key must have mode 0600")
	}
	data, err := io.ReadAll(io.LimitReader(f, limit+1))
	if err != nil || int64(len(data)) != info.Size() || info.Size() > limit {
		return nil, errors.New("could not read complete bounded file")
	}
	return data, nil
}

func writeNew(name string, data []byte) error {
	f, err := os.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
	if err != nil {
		return err
	}
	if _, err = f.Write(data); err == nil {
		err = f.Sync()
	}
	if closeErr := f.Close(); err == nil {
		err = closeErr
	}
	if err != nil {
		os.Remove(name)
	}
	return err
}
