package campaignpack

import (
	"bytes"
	"crypto/ed25519"
	"encoding/binary"
	"encoding/json"
	"errors"
	"hash/crc32"
	"strings"
	"testing"
	"time"
)

func fixture() map[string][]byte {
	inputs := map[string][]byte{}
	for name, rule := range rules {
		if !rule.optional {
			inputs[name] = append([]byte(rule.magic), make([]byte, 32)...)
		}
	}
	inputs["start.txt"] = []byte("DAO-START-1 field gate 0 1 2 3 4 placed-actors\n")
	inputs["rules.dvi"][3] = '4'
	daw := make([]byte, 84)
	copy(daw, "DAOWORLD")
	daw[8] = 3
	binary.LittleEndian.PutUint32(daw[36:], crc32.ChecksumIEEE(daw))
	inputs["areas/field.daw"] = daw
	bin := make([]byte, 512)
	copy(bin, "DCPK\x01")
	inputs["scenes/field.bin"] = bin
	dav := make([]byte, 136)
	copy(dav, "DAOVITA")
	dav[8] = 5
	binary.LittleEndian.PutUint32(dav[124:], uint32(len(bin)))
	binary.LittleEndian.PutUint32(dav[128:], crc32.ChecksumIEEE(bin))
	inputs["scenes/field.dav"] = dav
	inputs["scenes/field.dpl"] = []byte("DPL1test")
	return inputs
}

type memory map[string][]byte

func (m memory) read(name string, n int) ([]byte, error) {
	b, ok := m[name]
	if !ok || len(b) > n {
		return nil, errors.New("absent file")
	}
	return b, nil
}
func (m memory) write(name string, b []byte) error { m[name] = bytes.Clone(b); return nil }
func (m memory) names() []string {
	var result []string
	for k := range m {
		result = append(result, k)
	}
	return result
}

func TestPrivateConversion(t *testing.T) {
	pub, key, err := ed25519.GenerateKey(nil)
	if err != nil {
		t.Fatal(err)
	}
	now := time.Unix(100000, 0)
	original := memory(fixture())
	original["rules.dvs"] = append(original["rules.dvs"], make([]byte, MaxRaw+60)...)
	store := memory{}
	p, err := Publish(original.names(), original.read, store.write, key, now, time.Hour)
	if err != nil {
		t.Fatal(err)
	}
	if len(p.PartNames()) != 2 || p.Count() != len(original) {
		t.Fatal("split or file count")
	}
	signed := store[p.Name()]
	verified, err := Open(signed, pub, now)
	if err != nil || verified.ID() != p.ID() {
		t.Fatal("signature verification")
	}
	count := 0
	dirs := map[string]string{}
	err = verified.Each(store.read, func(r Record, b []byte) error {
		count++
		if !r.Matches(b) {
			t.Error("data changed after verification")
		}
		if r.Catalog() {
			if count != p.Count()+1 || r.Name() != p.ID()+".idx" || !bytes.HasPrefix(b, []byte(IndexHeader)) {
				t.Error("catalog must commit last")
			}
			return nil
		}
		dirs[r.Resource()] = r.Folder()
		if !bytes.Equal(original[r.Resource()], b) || !fingerprint.MatchString(r.Folder()) ||
			strings.Contains(r.Name(), "/") {
			t.Error("incorrect destination")
		}
		return nil
	})
	if err != nil || count != p.Count()+1 {
		t.Fatal("content verification failed", err)
	}
	if dirs["scenes/field.dav"] != dirs["scenes/field.bin"] ||
		dirs["scenes/field.dav"] != dirs["scenes/field.dpl"] ||
		dirs["scenes/field.dav"] == dirs["areas/field.daw"] {
		t.Fatal("bad group roots")
	}
	for _, at := range []time.Time{now.Add(-time.Second), now.Add(time.Hour)} {
		if _, err := Open(signed, pub, at); err == nil {
			t.Error("expired or future publication accepted")
		}
	}
	altered := bytes.Clone(signed)
	altered[len(altered)-1] ^= 1
	if _, err := Open(altered, pub, now); err == nil {
		t.Error("damaged publication accepted")
	}
	other, _, _ := ed25519.GenerateKey(nil)
	if _, err := Open(signed, other, now); err == nil {
		t.Error("wrong publisher accepted")
	}
	verifyBad := func() {
		catalog := false
		err := p.Each(store.read, func(r Record, b []byte) error { catalog = r.Catalog(); return nil })
		if err == nil || catalog {
			t.Error("committed partial publication")
		}
	}
	file := p.PartNames()[1]
	pristine := store[file]
	delete(store, file)
	verifyBad()
	store[file] = bytes.Clone(pristine)
	store[file][0] ^= 1
	verifyBad()
	store[file] = pristine
	for _, name := range []string{"../unsafe", "scenes/../../eboot.bin", "areas/test.daw.file", "ux0:data/test",
		"Areas/test.daw", "scenes/a.DAV", "scenes/a.dav\\b", "rules.dvi\x00", "start.txt.", "scenes/.bin",
		"scenes/" + strings.Repeat("a", 33) + ".dav", "backup.das", "custom.bin", "module.skprx"} {
		m := p.meta
		m.Entries = append([]entry(nil), m.Entries...)
		m.Entries[0].Name = name
		raw, _ := json.Marshal(m)
		msg := append([]byte(domain), raw...)
		msg = append(msg, ed25519.Sign(key, msg)...)
		if _, err := Open(msg, pub, now); err == nil {
			t.Errorf("invalid signed resource accepted: %q", name)
		}
	}
}

func TestRefuseInvalidSource(t *testing.T) {
	_, key, _ := ed25519.GenerateKey(nil)
	bad := []func(memory){
		func(m memory) { delete(m, "areas/field.daw") },
		func(m memory) { delete(m, "rules.dvg") },
		func(m memory) { delete(m, "scenes/field.dav") },
		func(m memory) { m["start.txt"] = []byte("DAO-START-1 wrong gate 0 1 2 3 4\n") },
		func(m memory) { m["start.txt"] = []byte("DAO-START-1 field /x 0 1 2 3 4\n") },
		func(m memory) { m["start.txt"] = []byte("DAO-START-1 field gate 0 0 0 0 0\n") },
		func(m memory) { m["start.txt"] = []byte("DAO-START-1 field gate 0 1 2 3 4 extra\n") },
		func(m memory) { m["areas/field.daw"][40] ^= 1 },
		func(m memory) { m["scenes/field.dav"][8] = 6 },
		func(m memory) { m["scenes/field.bin"][16] ^= 1 },
		func(m memory) { m["rules.dvi"][3] = '1' },
		func(m memory) { m["scenes/app.bin"] = []byte("SCE\x00unwanted") },
		func(m memory) { m["driver.suprx"] = []byte("not allowed") },
		func(m memory) { m["campaign.tlk"] = bytes.Repeat([]byte("ELF"), 24) },
	}
	for i, mutate := range bad {
		inputs := memory(fixture())
		mutate(inputs)
		out := memory{}
		if _, err := Publish(inputs.names(), inputs.read, out.write, key, time.Now(), time.Hour); err == nil {
			t.Errorf("fixture %d accepted", i)
		}
		for k := range out {
			if strings.HasSuffix(k, ".dqi") {
				t.Fatal("wrote invalid descriptor")
			}
		}
	}
}
