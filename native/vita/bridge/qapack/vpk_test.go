package qapack

import (
	"archive/zip"
	"bytes"
	"compress/flate"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"hash/crc32"
	"os"
	"slices"
	"testing"
)

// A structural test image, with no executable code or game assets.
func testSelf() []byte {
	b := make([]byte, 4096+256+64+17)
	put := func(pos int, values ...uint32) {
		for i, v := range values {
			binary.LittleEndian.PutUint32(b[pos+4*i:], v)
		}
	}
	length := uint32(len(b))
	copy(b, "SCE\x00")
	put(4, 3, 0x100c0, 0x600, 4096, 0, length, 0, length)
	put(0x30, 4, 0, 0x80, 0, 0xa0, 0, 0xe0, 0, 0, 0, 0x140, 0, 0x1a0, 0, 0x1b0, 0, 0x2c0)
	put(0x80, 2, 0x2f000000, 0, 8, 0, 0x10000)
	copy(b[0xa0:], "\x7fELF\x01\x01\x01")
	put(0xb0, 0x0028fe04, 1, 128, 52, 0, 0x05000000, 0x00200034, 3)
	put(0xe0, 1, 4096, 0x81000000, 0x81000000, 256, 256, 5, 4096)
	put(0x100, 1, 4352, 0x81001000, 0x81001000, 64, 128, 6, 4096)
	put(0x120, 0x60000000, 4416, 0, 0, 17, 0, 0, 16)
	put(0x140, 4096, 0, 256, 0, 1, 0, 2)
	put(0x160, 4352, 0, 64, 0, 1, 0, 2)
	put(0x180, 4416, 0, 17, 0, 1, 0, 2)
	put(0x1a0, 1, 0, 16, 0, 4, 80, 1)
	sdk, _ := hex.DecodeString("627cb1808ab938e32c8c091708726a579e2586e4")
	copy(b[0x1c0:], sdk)
	put(0x200, 5, 0x110, 1)
	put(0x310, 6, 0x110, 1, 0, 1)
	put(0x420, 7, 0x50)
	copy(b[4096:], buildMarker+testBuild)
	return b
}

// Substitute synthetic fixed-file digests for one nonparallel test. The
// optional real-package test below always uses the shipping allowlist.
func fixture(t *testing.T) []byte {
	t.Helper()
	original := fixedFiles
	t.Cleanup(func() { fixedFiles = original })
	fixedFiles = make(map[string]string)
	names := []string{}
	for name := range original {
		names = append(names, name)
		fixedFiles[name] = fmt.Sprintf("%x", sha256.Sum256([]byte(name)))
	}
	slices.Sort(names)
	var out bytes.Buffer
	z := zip.NewWriter(&out)
	for _, name := range append(names, "eboot.bin") {
		data := []byte(name)
		h := &zip.FileHeader{Name: name, ReaderVersion: 20}
		h.SetMode(0600)
		if name == "eboot.bin" {
			data = testSelf()
			h.Method = zip.Deflate
		}
		h.CRC32 = crc32.ChecksumIEEE(data)
		h.UncompressedSize64 = uint64(len(data))
		if h.Method == zip.Deflate {
			var deflated bytes.Buffer
			w, err := flate.NewWriter(&deflated, flate.BestSpeed)
			if err != nil {
				t.Fatal(err)
			}
			if _, err := w.Write(data); err != nil {
				t.Fatal(err)
			}
			if err := w.Close(); err != nil {
				t.Fatal(err)
			}
			data = deflated.Bytes()
		}
		h.CompressedSize64 = uint64(len(data))
		w, err := z.CreateRaw(h)
		if err != nil {
			t.Fatal(err)
		}
		if _, err := w.Write(data); err != nil {
			t.Fatal(err)
		}
	}
	if err := z.Close(); err != nil {
		t.Fatal(err)
	}
	return out.Bytes()
}

func TestVPK(t *testing.T) {
	app := fixture(t)
	if _, build, err := inspectVPK(app); err != nil || build != testBuild {
		t.Fatal("synthetic profile", err)
	}
	end := len(app) - 22
	cd := int(u32(app[end+16:]))
	first := 30 + int(u16(app[26:]))
	for label, change := range map[string]func([]byte){
		"offset":       func(b []byte) { b[cd+42] ^= 1 },
		"link":         func(b []byte) { b[cd+41] = 0xa1 },
		"permissions":  func(b []byte) { b[cd+40] |= 2 },
		"central name": func(b []byte) { b[cd+46] = '/' },
		"local name":   func(b []byte) { b[30] = '/' },
		"path":         func(b []byte) { copy(b[30:], "../"); copy(b[cd+46:], "../") },
		"CRC":          func(b []byte) { b[14] ^= 1; b[cd+16] ^= 1 },
		"extra":        func(b []byte) { b[28] = 1 },
		"flags":        func(b []byte) { b[6] = 8; b[cd+8] = 8 },
		"method":       func(b []byte) { b[8] = 12; b[cd+10] = 12 },
		"entry count":  func(b []byte) { b[end+8] = 17; b[end+10] = 17 },
		"oversize":     func(b []byte) { b[25] = 1; b[cd+27] = 1 },
		"contents":     func(b []byte) { b[first] ^= 1 },
		"comment":      func(b []byte) { b[end+20] = 1 },
		"notice": func(b []byte) {
			b[first] ^= 1
			crc := crc32.ChecksumIEEE(b[first : first+int(u32(b[22:]))])
			binary.LittleEndian.PutUint32(b[14:], crc)
			binary.LittleEndian.PutUint32(b[cd+16:], crc)
		},
	} {
		b := bytes.Clone(app)
		change(b)
		if _, _, err := inspectVPK(b); err == nil {
			t.Fatal("accepted invalid VPK", label)
		}
	}
	// Use two equal-length existing names for a duplicate in both tables.
	duplicate := bytes.ReplaceAll(app, []byte("licenses/gcc-gpl.txt"), []byte("licenses/SOURCES.txt"))
	for _, b := range [][]byte{nil, app[:end], append(app, 0), append([]byte{0}, app...), duplicate} {
		if _, _, err := inspectVPK(b); err == nil {
			t.Fatal("accepted malformed archive")
		}
	}
}

func TestDeflateBounds(t *testing.T) {
	var buf bytes.Buffer
	writer, err := flate.NewWriter(&buf, flate.BestCompression)
	if err != nil {
		t.Fatal(err)
	}
	const size = 65536
	if _, err := writer.Write(make([]byte, size)); err != nil {
		t.Fatal(err)
	}
	if err := writer.Close(); err != nil {
		t.Fatal(err)
	}
	data := buf.Bytes()
	if _, err := unpack(data, 2, zip.Deflate, size); err != nil {
		t.Fatal(err)
	}
	for _, invalid := range [][]byte{data[:len(data)-1], append(bytes.Clone(data), 0), bytes.Repeat(data, 2)} {
		if _, err := unpack(invalid, 2, zip.Deflate, size); err == nil {
			t.Fatal("accepted trailing or truncated data")
		}
	}
	for _, invalid := range []uint32{1, size - 1, size + 1} {
		if _, err := unpack(data, 2, zip.Deflate, invalid); err == nil {
			t.Fatal("accepted wrong decompressed size")
		}
	}
}

func TestSelf(t *testing.T) {
	if _, err := inspectSelf(testSelf()); err != nil {
		t.Fatal(err)
	}
	for _, pos := range []int{0, 0x10, 0x20, 0x38, 0x80, 0x8c, 0xa0, 0xb0, 0xb2, 0xcc, 0xe0,
		0xe4, 0xf8, 0x108, 0x120, 0x140, 0x148, 0x150, 0x158, 0x160, 0x320, 4096} {
		b := testSelf()
		b[pos] ^= 1
		if _, err := inspectSelf(b); err == nil {
			t.Fatalf("accepted unexpected byte at %#x", pos)
		}
	}
	for _, marker := range []string{"00000000000000000000000000000000", "F", testBuild + "0"} {
		b := testSelf()
		copy(b[4096+len(buildMarker):], marker)
		if _, err := inspectSelf(b); err == nil {
			t.Fatal("accepted invalid marker")
		}
	}
	for _, unwanted := range []string{
		buildMarker, "savegame.das", "bad.SUPRX", "ux0:data/private", "UX0:app/", "C:\\Users\\",
		"DAOVITA\x00\x04\x00\x00\x00", "NXUSTREAM\x00\x00\x19\x01\x00\x00\x67\x00\x00\x00",
		"DAOVITA\x00\x05\x00\x00\x00", "DAOWORLD\x01\x00\x00\x00", "DAOWORLD\x02\x00\x00\x00",
		"DAOVITA\x00\x06\x00\x00\x00", "DAOVITA\x00\x07\x00\x00\x00",
		"DAOWORLD\x03\x00\x00\x00",
	} {
		b := testSelf()
		copy(b[4200:], unwanted)
		if _, err := inspectSelf(b); err == nil {
			t.Fatal("accepted unwanted content")
		}
	}
}

func TestLocalBuild(t *testing.T) {
	path := os.Getenv("DAO_QA_TEST_VPK")
	if path == "" {
		t.Skip("set DAO_QA_TEST_VPK to a trusted local QA build")
	}
	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	if _, _, err := inspectVPK(data); err != nil {
		t.Fatal(err)
	}
}
