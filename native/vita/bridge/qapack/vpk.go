package qapack

import (
	"bytes"
	"compress/flate"
	"crypto/sha256"
	"encoding/binary"
	"errors"
	"fmt"
	"hash/crc32"
	"io"
)

// SHA-256 of the decompressed graphics and notices from DAO Trail 1.02.
// The entire SFO is pinned to the VitaSDK output for DAO Trail QA, title ID
// DAOQA0001, APP_VER 01.00. This includes CATEGORY, permissions and padding.
var fixedFiles = map[string]string{
	"sce_sys/param.sfo":                      "f0d2183ed3f17993d6d4f7bb18ebf93eb9d36f0de6780e947fd1dcaef7d6d64a",
	"sce_sys/icon0.png":                      "d7a0497040c8b4a2f5e4802e545f033b8aeb3b1bb8785600434af2666441648c",
	"sce_sys/livearea/contents/bg.png":       "b53e9a1531d6be1ec2f25a246a77d03c73cf5941bddbcbdf4ce7ecf1ea4700cf",
	"sce_sys/livearea/contents/startup.png":  "7c76d62717eb2c329f98ba999a2242e191148df4da51a28a715cf2dad887ed63",
	"sce_sys/livearea/contents/template.xml": "679e173635fe56890b8161a5ca20258485f2e80e83d667b4af3b3e333629de98",
	"licenses/ClassiCube.txt":                "151400f13ad3defef17875c07efe1a89a8d99d588aaa065131208a9586ae8519",
	"licenses/gxm-sources.txt":               "b27aca90c04f3bb2530736b1a99d0901ef8194c50aeffcc8231058020f74aa5f",
	"licenses/box3d.txt":                     "da5e31a26bf3cfd5ba5c96d6823e480128c81e76c107ef9d3ee5d94789184b90",
	"licenses/SOURCES.txt":                   "3acd494f1fdfc308139ff2d9edf50d82bb14c46368d7873f3f96662087718c76",
	"licenses/box3d-components.txt":          "b22c5c2274747d4a7c024a6ca74d3073cedf5a5efdfdae657766d86a76fc958f",
	"licenses/gcc-gpl.txt":                   "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903",
	"licenses/gcc-exception.txt":             "28e85c5aa4af9b4f1dfe6b4817aa3eefb3eaaee7fd735045016f29ccf50276a1",
	"licenses/newlib.txt":                    "60a9e353863992d376628819f2191ee8b9a46fd90509f6fd6dc042e03ead9adb",
	"licenses/libgloss.txt":                  "82e9bb83843bfb403a8d267d71a44363eb143802a21e8f94d07b56e33fd0803d",
	"licenses/vita-headers.txt":              "57cfaa2b34577e7d1afe314dca63bfa4e7a3326080b59f21fd1c50048268c160",
}

func u16(b []byte) uint16 { return binary.LittleEndian.Uint16(b) }
func u32(b []byte) uint32 { return binary.LittleEndian.Uint32(b) }
func u64(b []byte) uint64 { return binary.LittleEndian.Uint64(b) }

// MatchesTitle checks the installed QA metadata against the same exact
// bytes required of every signed DAOQA0001 package.
func MatchesTitle(sfo []byte) bool {
	return len(sfo) > 0 && len(sfo) <= 8192 &&
		fmt.Sprintf("%x", sha256.Sum256(sfo)) == fixedFiles["sce_sys/param.sfo"]
}

// Accept just the VitaSDK ZIP layout. Match the two copies of each header
// and require contiguous file records, with no preamble, extra fields, data
// descriptors, comments, ZIP64, ambiguous offsets or trailing bytes.
func inspectVPK(vpk []byte) ([]byte, string, error) {
	const entries = 16
	bad := errors.New("invalid DAO Trail QA VPK")
	if len(vpk) < 22 || len(vpk) > MaxBytes {
		return nil, "", bad
	}
	end := vpk[len(vpk)-22:]
	if string(end[:4]) != "PK\x05\x06" || u32(end[4:]) != 0 ||
		u16(end[8:]) != entries || u16(end[10:]) != entries || u16(end[20:]) != 0 ||
		uint64(u32(end[12:]))+uint64(u32(end[16:])) != uint64(len(vpk)-22) {
		return nil, "", bad
	}
	offset := int(u32(end[16:]))
	files, table := vpk[:offset], vpk[offset:len(vpk)-22]
	seen := make(map[string]bool)
	var self []byte
	for i := 0; i < entries; i++ {
		// Unix regular files, owner-readable, at most mode 0644.
		if len(table) < 46 || string(table[:4]) != "PK\x01\x02" ||
			table[5] != 3 || u16(table[6:]) != 20 || !allZero(table[30:40]) ||
			u16(table[40:])&^0o244 != 0o100400 ||
			u32(table[42:]) != uint32(offset-len(files)) {
			return nil, "", bad
		}
		n := int(u16(table[28:]))
		if n == 0 || n > 64 || 46+n > len(table) || 30+n > len(files) ||
			string(files[:4]) != "PK\x03\x04" || u16(files[28:]) != 0 ||
			!bytes.Equal(table[6:30], files[4:28]) || !bytes.Equal(table[46:46+n], files[30:30+n]) {
			return nil, "", bad
		}
		name := string(table[46 : 46+n])
		digest, fixed := fixedFiles[name]
		if seen[name] || (!fixed && name != "eboot.bin") {
			return nil, "", errors.New("unexpected or duplicate VPK entry")
		}
		seen[name] = true
		limit := uint32(128 << 10)
		if !fixed {
			limit = 6 << 20
		}
		packed, size := u32(table[20:]), u32(table[24:])
		files = files[30+n:]
		if packed == 0 || packed > limit || packed > uint32(len(files)) || size == 0 || size > limit {
			return nil, "", bad
		}
		data, err := unpack(files[:packed], u16(table[8:]), u16(table[10:]), size)
		if err != nil || crc32.ChecksumIEEE(data) != u32(table[16:]) {
			return nil, "", fmt.Errorf("damaged VPK entry %s", name)
		}
		if !fixed {
			self = data
		} else if fmt.Sprintf("%x", sha256.Sum256(data)) != digest {
			return nil, "", fmt.Errorf("unexpected QA contents of %s", name)
		}
		files, table = files[packed:], table[46+n:]
	}
	if len(files) != 0 || len(table) != 0 || self == nil {
		return nil, "", bad
	}
	build, err := inspectSelf(self)
	if err != nil {
		return nil, "", err
	}
	return self, build, nil
}

func unpack(data []byte, flags, method uint16, size uint32) ([]byte, error) {
	if method == 0 && flags == 0 && len(data) == int(size) {
		return bytes.Clone(data), nil
	}
	if method == 8 && (flags == 0 || flags == 2) {
		// bytes.Reader implements io.ByteReader. flate stops at the exact
		// stream boundary, so a second stream or trailing bytes are rejected.
		src := bytes.NewReader(data)
		r := flate.NewReader(src)
		out, err := io.ReadAll(io.LimitReader(r, int64(size)+1))
		if r.Close() == nil && err == nil && len(out) == int(size) && src.Len() == 0 {
			return out, nil
		}
	}
	return nil, errors.New("unsupported or incomplete VPK compression")
}
