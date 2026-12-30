package qapack

import (
	"bytes"
	"crypto/sha256"
	"errors"
	"fmt"
)

const buildMarker = "DAOQA1-BUILD-"

// Accept only the stripped, safe VitaSDK application profile (-s, no -c).
// Also pin fixed control records, padding, ASLR and memory settings. The only
// variable header fields are the sizes, entry point, three segment records
// and the SDK digest of the original input. That input is absent at runtime.
func safeHeader(b []byte) bool {
	if string(b[:4]) != "SCE\x00" || u64(b[0x10:]) != 4096 ||
		u64(b[0x20:]) != uint64(len(b)) || u64(b[0x80:]) != 0x2f00000000000002 ||
		u32(b[0x8c:]) != 8 || string(b[0xa0:0xa4]) != "\x7fELF" ||
		u16(b[0xb0:]) != 0xfe04 || u16(b[0xb2:]) != 40 || u16(b[0xcc:]) != 3 {
		return false
	}
	header := bytes.Clone(b[:4096])
	clear(header[0x18:0x28])
	clear(header[0xb8:0xbc])
	clear(header[0xe0:0x1a0])
	clear(header[0x1d4:0x1f4])
	const profile = "c89b6e7bc913829ba65072d251df51c71a54dc5113c9332e147488c142a6e37f"
	return fmt.Sprintf("%x", sha256.Sum256(header)) == profile
}

func inspectSelf(b []byte) (string, error) {
	bad := errors.New("expected a safe uncompressed VitaSDK QA application")
	if len(b) <= 4096 || !safeHeader(b) {
		return "", bad
	}
	prefix := []byte(buildMarker)
	marker := bytes.Index(b, prefix)
	idStart := marker + len(prefix)
	idEnd := idStart + 32
	if marker < 4096 || idEnd >= len(b) || b[idEnd] != 0 || bytes.Contains(b[idStart:], prefix) ||
		!validHex(string(b[idStart:idEnd]), 16) {
		return "", errors.New("missing, duplicate or invalid QA build marker")
	}
	// Match the VELF program headers with the uncompressed SELF segment
	// table. The marker belongs to a loaded segment, never the relocations.
	elfBytes := u64(b[0x18:])
	if elfBytes > 32<<20 {
		return "", bad
	}
	var inLoad bool
	var fileEnd, memoryEnd uint64
	pos := 4096
	for i := 0; i < 3; i++ {
		ph := b[0xe0+32*i:]
		seg := b[0x140+32*i:]
		offset := uint64(u32(ph[4:]))
		address := uint64(u32(ph[8:]))
		size, memory := uint64(u32(ph[16:])), uint64(u32(ph[20:]))
		if offset < fileEnd || size == 0 || offset+size > elfBytes || u32(ph[8:]) != u32(ph[12:]) ||
			u64(seg) != uint64(pos) || u64(seg[8:]) != size ||
			u64(seg[16:]) != 1 || u64(seg[24:]) != 2 || size > uint64(len(b)-pos) {
			return "", bad
		}
		fileEnd = offset + size
		end := pos + int(size)
		if i < 2 {
			if u32(ph) != 1 || u32(ph[24:]) != uint32(5+i) || u32(ph[28:]) != 4096 ||
				memory < size || address < memoryEnd || address%4096 != 0 || address+memory > 1<<32 {
				return "", bad
			}
			if i == 0 && (offset != 4096 || address != 0x81000000 || uint64(u32(b[0xb8:])) >= size) {
				return "", bad
			}
			memoryEnd = address + memory
			inLoad = inLoad || marker >= pos && idEnd < end
		} else if u32(ph) != 0x60000000 || address != 0 || memory != 0 ||
			u32(ph[24:]) != 0 || u32(ph[28:]) != 16 {
			return "", bad
		}
		pos = end
		if i < 2 {
			pos = (pos + 15) &^ 15
		}
		if pos > len(b) || !allZero(b[end:pos]) {
			return "", bad
		}
	}
	if pos != len(b) || !inLoad {
		return "", bad
	}
	if unexpectedContent(b[4096:]) {
		return "", errors.New("unexpected plugin, private path or game data in QA application")
	}
	return string(b[idStart:idEnd]), nil
}

// Catch accidental inclusion of source paths, saves and packaged assets.
// The reader itself contains the bare DAV and DCPK magic constants, so check
// for the version too. These checks supplement review of the local build.
func unexpectedContent(b []byte) bool {
	for _, text := range []string{
		"DAOVITA\x00\x02\x00\x00\x00", "DAOVITA\x00\x03\x00\x00\x00",
		"DAOVITA\x00\x04\x00\x00\x00", "DAOVITA\x00\x05\x00\x00\x00",
		"DAOVITA\x00\x06\x00\x00\x00", "DAOVITA\x00\x07\x00\x00\x00",
		"DAOWORLD\x01\x00\x00\x00", "DAOWORLD\x02\x00\x00\x00",
		"DAOWORLD\x03\x00\x00\x00",
		"DCPK\x01\x00\x00\x00",
		"GFF V4.", "ERF V2.", "ERF V3.",
	} {
		if bytes.Contains(b, []byte(text)) {
			return true
		}
	}
	for rest := b; ; {
		_, after, ok := bytes.Cut(rest, []byte("NXUSTREAM\x00\x00"))
		if !ok {
			break
		}
		if len(after) >= 8 && u32(after[4:]) == 103 {
			return true
		}
		rest = after
	}
	// Normalize ASCII paths only. The source is arbitrary binary data.
	b = bytes.Clone(b)
	for i, c := range b {
		if c >= 'A' && c <= 'Z' {
			b[i] = c + 'a' - 'A'
		} else if c == '\\' {
			b[i] = '/'
		}
	}
	for _, text := range []string{
		".skprx", ".suprx", "savegame.das", "/steamapps/", "/gog games/",
		"/workspace/", "/home/", "/tmp/", "/users/", "/program files",
		"ur0:", "vs0:", "os0:", "host0:",
	} {
		if bytes.Contains(b, []byte(text)) {
			return true
		}
	}
	for {
		_, suffix, found := bytes.Cut(b, []byte("ux0:"))
		if !found {
			return false
		}
		if !bytes.HasPrefix(suffix, []byte("data/dao-area\x00")) &&
			!bytes.HasPrefix(suffix, []byte("data/dao-trail-qa\x00")) &&
			!bytes.HasPrefix(suffix, []byte("data\x00")) {
			return true
		}
		b = suffix
	}
}
