//go:build lab

package main

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"time"

	"dao.local/vita/bridge/qapack"
)

var (
	badLabState   = errors.New("The local test record or a verified build is missing or damaged. No new tests started.")
	localDisk     = errors.New("Could not save test data on the PC. Check local free space.")
	syncOffline   = errors.New("Waiting for the DAO Vita Bench folder. Check the cloud drive.")
	pendingReport = errors.New("Reports saved on the PC. Waiting for the cloud folder to accept them.")
	inboxName     = regexp.MustCompile(`^qa-([0-9a-f]{32})\.daq$`)
	reportName    = regexp.MustCompile(`^qa-([a-f0-9]{32}-(staged|linked|summary|content|accepted|usb-(?:staged|linked|area-checked)|(?:usb|wifi|vcusb)-waiting-(?:device|multiple|driver|busy|framing|lost|refused|timeout|unreachable|unverified|closed|no-response|version|card|title|files))\.json|result-[a-f0-9]{32}-` + presetPattern + `\.(?:txt|csv|png))$`)
)

func hexDigest(data []byte) string {
	h := sha256.Sum256(data)
	return hex.EncodeToString(h[:])
}

// Local records are synchronized before same-directory replacement.
func saveFile(path string, data []byte) error {
	f, err := os.CreateTemp(filepath.Dir(path), ".dao-*.tmp")
	if err != nil {
		return err
	}
	defer os.Remove(f.Name())
	_, err = f.Write(data)
	if err == nil {
		err = f.Sync()
	}
	closing := f.Close()
	if err != nil {
		return err
	}
	if closing != nil {
		return closing
	}
	return os.Rename(f.Name(), path)
}

// rclone's uncached mount accepts sequential write-only files. A read/write
// CreateTemp would require a change to the owner's VFS cache configuration.
// Leave a closed temporary upload in place across delayed directory refreshes.
func writeReport(path string, data []byte) error {
	temp := filepath.Join(filepath.Dir(path), ".dao-"+hexDigest(data)+".partial")
	f, err := os.OpenFile(temp, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
	if err == nil {
		_, err = f.Write(data)
		closing := f.Close()
		if err != nil || closing != nil {
			os.Remove(temp)
			return pendingReport
		}
	} else if !os.IsExist(err) {
		return err
	}
	if got, err := readSmall(temp, int64(len(data))); err != nil || !bytes.Equal(got, data) {
		return pendingReport
	}
	if _, err := os.Lstat(path); !os.IsNotExist(err) {
		return pendingReport
	}
	return os.Rename(temp, path)
}

func (m *labMachine) out(name string, data []byte) error {
	if !reportName.MatchString(name) || len(data) > maxImage {
		return badLabState
	}
	if err := saveFile(filepath.Join(m.root, "out", name), data); err != nil {
		return localDisk
	}
	return nil
}

func (m *labMachine) jsonReport(id, tag string, v any) error {
	data, err := json.MarshalIndent(v, "", "  ")
	if err != nil {
		return badLabState
	}
	return m.out("qa-"+id+"-"+tag+".json", append(data, '\n'))
}

func copyReport(src, dst string) error {
	data, err := readSmall(src, maxImage)
	if err != nil {
		return err
	}
	found, err := readSmall(dst, maxImage)
	if os.IsNotExist(err) {
		if err = writeReport(dst, data); err != nil {
			return err
		}
		found, err = readSmall(dst, maxImage)
	}
	if err != nil || !bytes.Equal(data, found) {
		return pendingReport
	}
	return os.Remove(src)
}

func (m *labMachine) flush(ctx context.Context) error {
	files, err := os.ReadDir(filepath.Join(m.root, "out"))
	if err != nil {
		return localDisk
	}
	if len(files) == 0 {
		return nil
	}
	if checkFolder(m.mount) != nil {
		return syncOffline
	}
	var result error
	for _, entry := range files {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		name := entry.Name()
		if reportName.MatchString(name) &&
			copyReport(filepath.Join(m.root, "out", name), filepath.Join(m.mount, name)) != nil {
			result = pendingReport
		}
	}
	return result
}

func validJob(j *qapack.Job) bool {
	if j == nil || len(j.Commands) < 1 || len(j.Commands) > qapack.MaxCommands {
		return false
	}
	for i, command := range j.Commands {
		id := j.RunID(i)
		if _, _, ok := trailCommand(id, command); !ok || len(command)+74 >= trialLineLimit {
			return false
		}
	}
	return true
}

type labMachine struct {
	root, mount    string
	pub            ed25519.PublicKey
	factory, probe *qapack.Job
	dev            qaDevice
	platform       string
	usb            bool
	areaChecked    bool
	now            func() time.Time
	progress       func(string)
	contact        func(bool)
	// Only this worker writes local state. Reopen it after every transition
	// so a failed disk write never silently advances the next operation.
	cache *qapack.Job
}

func (m *labMachine) cached(id string) (*qapack.Job, error) {
	if id == m.factory.ID {
		return m.factory, nil
	}
	if m.probe != nil && id == m.probe.ID {
		return m.probe, nil
	}
	if !validID.MatchString(id) {
		return nil, badLabState
	}
	if m.cache != nil && m.cache.ID == id {
		return m.cache, nil
	}
	raw, err := readSmall(filepath.Join(m.root, "builds", id+".daq"), qapack.MaxBytes)
	if err != nil {
		return nil, badLabState
	}
	j, err := qapack.OpenCached(raw, m.pub, id)
	if err != nil || !validJob(j) {
		return nil, badLabState
	}
	m.cache = j
	return j, nil
}

// Ignore partly synchronized files. An untrusted name never becomes an ID,
// a path on the handheld, a URL or an executable on Windows.
func (m *labMachine) nextJob(ctx context.Context, s *labState) (*qapack.Job, error) {
	if !s.Ready {
		return m.factory, nil
	}
	if m.probe != nil && s.Completed[m.probe.ID] == "" {
		return m.probe, nil
	}
	if checkFolder(m.mount) != nil {
		return nil, syncOffline
	}
	files, err := os.ReadDir(m.mount)
	if err != nil {
		return nil, syncOffline
	}
	var raw []byte
	var next *qapack.Job
	for _, entry := range files {
		if ctx.Err() != nil {
			return nil, ctx.Err()
		}
		name := entry.Name()
		parts := inboxName.FindStringSubmatch(name)
		if parts == nil || parts[1] == m.factory.ID || s.Completed[parts[1]] != "" {
			continue
		}
		data, err := readSmall(filepath.Join(m.mount, name), qapack.MaxBytes)
		if err != nil {
			continue
		}
		j, err := qapack.Open(data, m.pub, m.now())
		if _, stock := m.dev.(*vcDevice); stock && !vcCompatible(j) {
			continue
		}
		if err == nil && j.Name() == name && validJob(j) && s.hasContent(j) &&
			(next == nil || j.Issued < next.Issued) {
			next, raw = j, data
		}
	}
	if next == nil {
		return nil, nil
	}
	path := filepath.Join(m.root, "builds", next.ID+".daq")
	if saveFile(path, raw) != nil {
		return nil, localDisk
	}
	m.cache = nil
	return m.cached(next.ID)
}

type labState struct {
	Baseline       string
	Good           string
	Ready          bool
	Hold           bool
	Staged         bool
	Linked         bool
	USBStaged      bool
	USBAreaChecked bool
	USBLinked      bool
	Waiting        map[string]bool
	Last           string
	Completed      map[string]string
	Content        map[string]bool `json:",omitempty"`
	Current        *flight
}

func (m *labMachine) load() (*labState, error) {
	for _, dir := range []string{"out", "builds"} {
		if err := os.MkdirAll(filepath.Join(m.root, dir), 0700); err != nil {
			return nil, localDisk
		}
	}
	data, err := readSmall(filepath.Join(m.root, "state.json"), 16<<20)
	if os.IsNotExist(err) {
		return &labState{Baseline: m.factory.ID, Good: m.factory.ID, Completed: map[string]string{}}, nil
	}
	var s labState
	if err != nil || json.Unmarshal(data, &s) != nil || s.Baseline != m.factory.ID ||
		!validID.MatchString(s.Good) || s.Completed == nil || (!s.Ready && s.Good != s.Baseline) ||
		(s.Ready && s.Completed[s.Good] != "pass") {
		return nil, badLabState
	}
	if f := s.Current; f != nil {
		if !validID.MatchString(f.Report.Job) || !validID.MatchString(f.Report.ID) || f.Report.Platform != m.platform ||
			f.Row < 0 || f.Row >= qapack.MaxCommands || f.Started < 0 ||
			f.Row != len(f.Report.Runs) && !f.Recovery || f.Recovery && !s.Ready {
			return nil, badLabState
		}
	}
	return &s, nil
}

func (m *labMachine) save(s *labState) error {
	data, err := json.Marshal(s)
	if err != nil || len(data) > 16<<20 {
		return badLabState
	}
	if saveFile(filepath.Join(m.root, "state.json"), data) != nil {
		return localDisk
	}
	return nil
}

// Retain only the verified working build and the active candidate.
func (m *labMachine) prune(s *labState) {
	dir := filepath.Join(m.root, "builds")
	files, _ := os.ReadDir(dir)
	for _, f := range files {
		name := f.Name()
		id := strings.TrimSuffix(name, ".daq")
		if !validID.MatchString(id) || name != id+".daq" || id == s.Good || s.Current != nil && id == s.Current.Report.Job {
			continue
		}
		if s.Completed[id] != "" {
			os.Remove(filepath.Join(dir, name))
		}
	}
}

// A newly signed campaign test can arrive before its private content.
// Wait for a verified receipt, including after Windows restarts.
func (s *labState) hasContent(j *qapack.Job) bool {
	for i, command := range j.Commands {
		_, plan, ok := trailCommand(j.RunID(i), command)
		if !ok || (plan != nil && plan.release != "" && !s.Content[plan.release]) {
			return false
		}
	}
	return true
}
