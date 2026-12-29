//go:build lab && vcusb && linux

package main

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"hash/crc32"
	"os"
	"path/filepath"
	"testing"
	"time"

	"dao.local/vita/bridge/campaignpack"
)

// Use the upstream USB handler with anonymous pipes, a synthetic title,
// and an ephemeral fixture key. No actual USB device is opened.
func stockData(t *testing.T) (*fixtureLab, *labState, *campaignpack.Package, map[string][]byte) {
	t.Helper()
	if os.Getenv("TRAIL_LAB_STOCK") != "1" {
		t.Skip("needs the stock fixture")
	}
	l := newFixture(t)
	s := l.state()
	s.Linked, s.USBLinked, s.Ready = true, true, true
	s.Completed[s.Good] = "pass"
	mustLab(t, l.m.save(s))
	data := map[string][]byte{"start.txt": []byte("DAO-START-1 field gate 0 1 2 3 4 placed-actors\n")}
	for file, magic := range map[string]string{
		"core.tlk": "GFF V4.0", "campaign.tlk": "GFF V4.0", "rules.dvi": "DVI5",
		"rules.dva": "DVA1", "rules.dvm": "DVM1", "rules.dvp": "DVP1", "rules.dvg": "DVG1",
		"rules.dvs": "DVS1", "rules.dvc": "DVC1", "rules.dvo": "DVO1", "scenes/field.dpl": "DPL1",
	} {
		data[file] = append([]byte(magic), make([]byte, 32)...)
	}
	data["rules.dvs"] = append(data["rules.dvs"], make([]byte, 1024*1031)...)
	bin, dav, daw := make([]byte, 512), make([]byte, 136), make([]byte, 84)
	copy(daw, "DAOWORLD\x03")
	binary.LittleEndian.PutUint32(daw[36:], crc32.ChecksumIEEE(daw))
	copy(bin, "DCPK\x01")
	copy(dav, "DAOVITA\x00\x05")
	binary.LittleEndian.PutUint32(dav[124:], uint32(len(bin)))
	binary.LittleEndian.PutUint32(dav[128:], crc32.ChecksumIEEE(bin))
	data["areas/field.daw"], data["scenes/field.dav"], data["scenes/field.bin"] = daw, dav, bin
	var names []string
	for name := range data {
		names = append(names, name)
	}
	load := func(name string, n int) ([]byte, error) { return data[name], nil }
	store := func(name string, b []byte) error { return os.WriteFile(filepath.Join(l.m.mount, name), b, 0600) }
	p, err := campaignpack.Publish(names, load, store, l.key, l.clock, time.Hour)
	mustLab(t, err)
	expected := map[string][]byte{}
	read := func(name string, n int) ([]byte, error) { return os.ReadFile(filepath.Join(l.m.mount, name)) }
	mustLab(t, p.Each(read, func(r campaignpack.Record, b []byte) error {
		path := vcDataRoot + "/"
		if !r.Catalog() {
			path += r.Folder() + "/"
		}
		expected[path+r.Name()] = bytes.Clone(b)
		return nil
	}))
	return l, s, p, expected
}

func TestStockCampaignTransfer(t *testing.T) {
	l, s, p, expected := stockData(t)
	tick := func(want bool, reason error) {
		t.Helper()
		active, err := l.m.nextContent(t.Context(), s)
		if active != want || err != reason {
			t.Fatalf("transfer=%v err=%v; want %v, %v", active, err, want, reason)
		}
	}
	s.Hold = true
	tick(false, nil)
	s.Hold = false
	part := filepath.Join(l.m.mount, p.PartNames()[0])
	raw := getLab(t, part)
	mustLab(t, os.Remove(part))
	tick(false, contentPending)
	putLab(t, part, raw[:len(raw)-1])
	tick(true, contentPending)
	putLab(t, part, raw)
	l.put(vcFiles[vcRequest].path, []byte("pending"))
	tick(true, occupied)
	l.remove(vcFiles[vcRequest].path)
	l.put(vcFiles[vcActive].path, []byte(l.a.ID))
	tick(true, occupied)
	l.put(vcFiles[vcDone].path, []byte("DAOQA1 "+l.b.ID+" "+l.b.Build+" host 1\n"))
	tick(true, occupied)
	l.put(vcFiles[vcDone].path, []byte("DAOQA1 "+l.a.ID+" "+l.a.Build+" host 1\n"))
	l.put(vcFiles[vcPaused].path, []byte("PAUSED\n"))
	tick(true, ownerPaused)
	l.remove(vcFiles[vcPaused].path)
	if l.exists(vcDataRoot) {
		t.Fatal("modified the device before preflight")
	}
	index := vcDataRoot + "/" + p.ID() + ".idx"
	for path, b := range expected {
		if path != index {
			l.put(path+".incoming", b[:len(b)/2])
			break
		}
	}
	tick(true, nil)
	for path, b := range expected {
		if !bytes.Equal(l.get(path), b) || l.exists(path+".incoming") || l.exists(path+".incoming.part") {
			t.Fatal("incomplete verification")
		}
	}
	if l.exists("launch") || !bytes.Equal(l.get(appSelf), l.a.Self) || !bytes.Equal(l.get(vcWorld+"forest.dav"), make([]byte, 32)) {
		t.Fatal("touched a protected file")
	}
	s = l.state()
	if !s.Content[p.ID()] {
		t.Fatal("lost completion state")
	}
	tick(false, nil)
	receipt := func(written int) {
		t.Helper()
		var r contentReceipt
		mustLab(t, json.Unmarshal(getLab(t, filepath.Join(l.m.root, "out", "qa-"+p.ID()+"-content.json")), &r))
		if r.Files != p.Count() || r.Written != written || r.Bytes != p.Size() || r.Release != p.ID() {
			t.Fatal("invalid campaign receipt", r)
		}
	}
	receipt(p.Count())
	delete(s.Content, p.ID())
	tick(true, nil)
	receipt(0)
	l.remove(index)
	delete(s.Content, p.ID())
	for path := range expected {
		if path != index {
			l.put(path, []byte("user data"))
			tick(true, contentConflict)
			if l.exists(index) || string(l.get(path)) != "user data" {
				t.Fatal("replaced a conflict")
			}
			break
		}
	}
}

func TestStockCampaignInterrupted(t *testing.T) {
	l, s, p, expected := stockData(t)
	index := vcDataRoot + "/" + p.ID() + ".idx"
	steps := 0
	l.m.progress = func(msg string) {
		if bytes.HasPrefix([]byte(msg), []byte("Verifying USB")) {
			steps++
			if steps == 3 {
				l.put(vcFiles[vcPaused].path, []byte("PAUSED\n"))
			}
		}
	}
	if _, err := l.m.nextContent(t.Context(), s); err != ownerPaused || l.exists(index) || s.Content[p.ID()] {
		t.Fatal("pause did not interrupt staging", err)
	}
	count := 0
	for path := range expected {
		if l.exists(path) {
			count++
		}
	}
	if count != 3 {
		t.Fatal("unexpected number of staged files", count)
	}
	l.remove(vcFiles[vcPaused].path)
	s = l.state()
	_, err := l.m.nextContent(t.Context(), s)
	mustLab(t, err)
	if !s.Content[p.ID()] || !bytes.Equal(l.get(index), expected[index]) {
		t.Fatal("failed to resume after pause")
	}
}

func TestStockCampaignDependency(t *testing.T) {
	l, s, p, _ := stockData(t)
	job, raw := l.sign(l.b.VPK, l.clock, "status", "campaign-check "+p.ID())
	putLab(t, filepath.Join(l.m.mount, job.Name()), raw)
	next, err := l.m.nextJob(t.Context(), s)
	mustLab(t, err)
	if next != nil {
		t.Fatal("campaign job admitted before receipt")
	}
	_, err = l.m.nextContent(t.Context(), s)
	mustLab(t, err)
	next, err = l.m.nextJob(t.Context(), l.state())
	mustLab(t, err)
	if next == nil || next.ID != job.ID {
		t.Fatal("signed job unavailable after restart")
	}
}
