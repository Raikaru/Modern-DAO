//go:build lab

package main

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"time"

	"dao.local/vita/bridge/campaignpack"
)

// The panel supports only the campaign data cache inside the existing
// explorer's data folder. These operations cannot alter the six fixed
// scene files, the QA title, installed software or the owner's campaign.
const vcDataRoot = vcWorld + "qa-cache"

var (
	contentName     = regexp.MustCompile("^qa-content-([0-9a-f]{32})[.]dqi$")
	contentPending  = errors.New("Waiting for the complete signed campaign data in the rclone folder.")
	contentConflict = errors.New("A Vita test data file does not match. No existing file was replaced.")
	contentInvalid  = errors.New("The campaign data failed validation. Check the private conversion.")
)

type contentTarget byte

const (
	dataRoot contentTarget = iota
	dataGroup
	dataFile
	dataPart
)

// Records are constructed only by campaignpack.Each after checking the
// typed file name, header and digest. A zero Record can do nothing.
// Every final file is write-once and addressed by its content group.
func (w *vcWire) contentRequest(r campaignpack.Record, t contentTarget, op uint32) (uint64, error) {
	if r.Bytes() <= 0 || r.Bytes() > campaignpack.MaxFile || r.Name() == "" ||
		(r.Catalog() && r.Folder() != "") || (!r.Catalog() && len(r.Folder()) != 64) {
		return 0, badPacket
	}
	dir := vcDataRoot
	if !r.Catalog() {
		dir += "/" + r.Folder()
	}
	file := dir + "/" + r.Name()
	var name string
	size := uint64(0)
	switch t {
	case dataRoot, dataGroup:
		if op != vcStat && op != vcMkdir {
			return 0, badPacket
		}
		if t == dataRoot {
			name = vcDataRoot
		} else if !r.Catalog() {
			name = dir
		} else {
			return 0, badPacket
		}
	case dataFile, dataPart:
		name = file
		if t == dataPart {
			name += ".incoming"
		}
		switch op {
		case vcStat:
		case vcGet:
			size = uint64(r.Bytes()) + 1
		case vcPut:
			if t != dataPart {
				return 0, badPacket
			}
			size = uint64(r.Bytes())
		case vcRename:
			if t != dataPart {
				return 0, badPacket
			}
			name += "\x00" + file
		default:
			return 0, badPacket
		}
	default:
		return 0, badPacket
	}
	return w.header(op, name, size)
}
func (w *vcWire) ensureDataDir(r campaignpack.Record, t contentTarget) error {
	_, err := w.contentRequest(r, t, vcStat)
	switch err {
	case errVCFolder:
		return nil
	case nil:
		return contentConflict
	case errVCMissing:
		if _, err = w.contentRequest(r, t, vcMkdir); err != nil {
			return err
		}
		if _, err = w.contentRequest(r, t, vcStat); err == errVCFolder {
			return nil
		}
		if err == nil {
			return contentConflict
		}
	}
	return err
}
func (w *vcWire) readContent(r campaignpack.Record, t contentTarget) ([]byte, error) {
	size, err := w.contentRequest(r, t, vcStat)
	if err == errVCFolder || size > uint64(r.Bytes()) {
		return nil, contentConflict
	}
	if err != nil {
		return nil, err
	}
	n, err := w.contentRequest(r, t, vcGet)
	if err != nil {
		return nil, err
	}
	if n != size {
		return nil, errVCReply
	}
	return w.stream(n, r.Bytes())
}
func (w *vcWire) stageContent(r campaignpack.Record, b []byte) (bool, error) {
	if len(b) == 0 || !r.Matches(b) {
		return false, contentInvalid
	}
	if old, err := w.readContent(r, dataFile); err == nil {
		if !bytes.Equal(old, b) {
			return false, contentConflict
		}
		return false, nil
	} else if err != errVCMissing {
		return false, err
	}
	partial, err := w.readContent(r, dataPart)
	if err != nil && err != errVCMissing {
		return false, err
	}
	// A retry may complete a known interrupted prefix. A different
	// incoming file, even at this digest, belongs to someone else.
	if !bytes.HasPrefix(b, partial) {
		return false, contentConflict
	}
	if len(partial) < len(b) {
		if _, err = w.contentRequest(r, dataPart, vcPut); err != nil {
			return false, err
		}
		if err = w.putBytes(b); err != nil {
			return false, err
		}
		back, err := w.readContent(r, dataPart)
		if err != nil {
			return false, err
		}
		if !bytes.Equal(b, back) {
			return false, errVCFile
		}
	}
	if _, err = w.contentRequest(r, dataFile, vcStat); err != errVCMissing {
		if err != nil {
			return false, err
		}
		return false, contentConflict
	}
	if _, err = w.contentRequest(r, dataPart, vcRename); err != nil {
		return false, err
	}
	size, err := w.contentRequest(r, dataFile, vcStat)
	if err != nil {
		return false, err
	}
	if size != uint64(len(b)) {
		return false, errVCFile
	}
	return true, nil
}

type contentReceipt struct {
	Release  string `json:"release"`
	Platform string `json:"platform"`
	Files    int    `json:"files"`
	Written  int    `json:"written"`
	Bytes    int    `json:"bytes"`
	Finished int64  `json:"finished_utc"`
}

// No title launch or arbitrary command is part of data transfer.
// Verify the station identity, title, known build and pause state before
// staging. Respect a local Pause at any time, including between files.
func (d *vcDevice) stageCampaign(ctx context.Context, p *campaignpack.Package, read campaignpack.ReadPart,
	progress func(string), now func() time.Time) (int, error) {
	count := 0
	err := d.session(ctx, func(w *vcWire) error {
		if err := vcReady(w); err != nil {
			return err
		}
		if _, err := d.knownFile(w, vcSelf); err != nil {
			return err
		}
		if err := idleForContent(w); err != nil {
			return err
		}
		dirs := map[string]bool{}
		index := 0
		return p.Each(read, func(r campaignpack.Record, b []byte) error {
			if ctx.Err() != nil {
				return ctx.Err()
			}
			if !p.Active(now()) {
				return contentInvalid
			}
			if !dirs[""] {
				if err := w.ensureDataDir(r, dataRoot); err != nil {
					return err
				}
				dirs[""] = true
			}
			if !dirs[r.Folder()] {
				if err := w.ensureDataDir(r, dataGroup); err != nil {
					return err
				}
				dirs[r.Folder()] = true
			}
			if n, err := w.stat(vcPaused); err != nil {
				return err
			} else if n >= 0 {
				return ownerPaused
			}
			index++
			if r.Catalog() {
				progress("Committing the verified campaign index.")
			} else {
				progress(fmt.Sprintf("Verifying USB campaign data   %d / %d", index, p.Count()))
			}
			created, err := w.stageContent(r, b)
			if err != nil {
				return err
			}
			if created && !r.Catalog() {
				count++
			}
			return nil
		})
	})
	return count, err
}

// current.bin records the last accepted request and remains after success.
// An outstanding request or a missing/mismatched completion note is busy.
func idleForContent(w *vcWire) error {
	if n, err := w.stat(vcRequest); err != nil {
		return err
	} else if n >= 0 {
		return occupied
	}
	last, err := w.read(vcActive)
	if err == errVCMissing {
		return nil
	}
	if err != nil {
		return err
	}
	if !validID.Match(last) {
		return errVCBlocked
	}
	done, err := w.read(vcDone)
	if err == errVCMissing {
		return occupied
	}
	if err != nil {
		return err
	}
	if !bytes.HasPrefix(done, []byte("DAOQA1 "+string(last)+" ")) || !bytes.HasSuffix(done, []byte("\n")) {
		return occupied
	}
	return nil
}

// Take a bounded, private snapshot of the owner's cloud files. A missing
// part, damaged resource pair or invalid declaration produces no USB writes.
// The cache is temporary, including after interrupted local validation.
func (m *labMachine) syncContent(ctx context.Context, d *vcDevice, p *campaignpack.Package, s *labState) error {
	temp, err := os.MkdirTemp(m.root, "qa-content-")
	if err != nil {
		return localDisk
	}
	defer os.RemoveAll(temp)
	parts := p.PartNames()
	stored := map[string]bool{}
	for i, name := range parts {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		if stored[name] {
			continue
		}
		m.progress(fmt.Sprintf("Reading private campaign data   %d / %d", i+1, len(parts)))
		b, err := readSmall(filepath.Join(m.mount, name), campaignpack.MaxPart)
		if err != nil {
			return contentPending
		}
		if saveFile(filepath.Join(temp, name), b) != nil {
			return localDisk
		}
		stored[name] = true
	}
	local := func(name string, n int) ([]byte, error) {
		if ctx.Err() != nil {
			return nil, ctx.Err()
		}
		return readSmall(filepath.Join(temp, name), int64(n))
	}
	if err = p.Each(local, func(campaignpack.Record, []byte) error { return ctx.Err() }); err != nil {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		if errors.Is(err, campaignpack.ErrPart) {
			return contentPending
		}
		return contentInvalid
	}
	n, err := d.stageCampaign(ctx, p, local, m.progress, m.now)
	if err != nil {
		return err
	}
	if err = m.jsonReport(p.ID(), "content", contentReceipt{p.ID(), m.platform, p.Count(), n, p.Size(), m.now().Unix()}); err != nil {
		return err
	}
	if s.Content == nil {
		s.Content = make(map[string]bool)
	}
	s.Content[p.ID()] = true
	s.Last = fmt.Sprintf("Campaign verified over USB. %d data files.", p.Count())
	return m.save(s)
}

func (m *labMachine) nextContent(ctx context.Context, s *labState) (bool, error) {
	d, ok := m.dev.(*vcDevice)
	if !stockEdition || !ok || !s.Ready || !s.Linked || s.Current != nil || s.Hold {
		return false, nil
	}
	files, err := os.ReadDir(m.mount)
	if err != nil {
		return false, syncOffline
	}
	present := make(map[string]bool)
	for _, f := range files {
		if strings.HasSuffix(f.Name(), ".dqb") {
			present[f.Name()] = true
		}
	}
	var next *campaignpack.Package
	waiting := false
	for _, f := range files {
		if ctx.Err() != nil {
			return false, ctx.Err()
		}
		name := f.Name()
		id := contentName.FindStringSubmatch(name)
		if id == nil || s.Content[id[1]] {
			continue
		}
		b, err := readSmall(filepath.Join(m.mount, name), campaignpack.MaxManifest)
		if err != nil {
			continue
		}
		p, err := campaignpack.Open(b, m.pub, m.now())
		if err != nil || name != p.Name() {
			continue
		}
		ready := true
		for _, part := range p.PartNames() {
			if !present[part] {
				ready = false
				break
			}
		}
		if !ready {
			waiting = true
			continue
		}
		if next == nil || p.Issued() < next.Issued() {
			next = p
		}
	}
	if next == nil {
		if waiting {
			return false, contentPending
		}
		return false, nil
	}
	return true, m.syncContent(ctx, d, next, s)
}
