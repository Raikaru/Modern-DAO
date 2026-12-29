package main

import (
	"bytes"
	"encoding/binary"
	"hash/crc32"
	"image/png"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
)

func TestAreaPair(t *testing.T) {
	mesh, world := make([]byte, 137), make([]byte, 32)
	copy(mesh, "DAOVITA")
	binary.LittleEndian.PutUint32(mesh[8:], 2)
	binary.LittleEndian.PutUint32(mesh[124:], uint32(len(world)))
	binary.LittleEndian.PutUint32(mesh[128:], crc32.ChecksumIEEE(world))
	if !areaPair(mesh, world) || areaPair(mesh[:136], world) || areaPair(mesh, world[:28]) {
		t.Fatal("invalid length handling")
	}
	for version := uint32(0); version < 6; version++ {
		binary.LittleEndian.PutUint32(mesh[8:], version)
		if areaPair(mesh, world) != (version >= 2 && version <= 4) {
			t.Errorf("unexpected compatibility with DAV %d", version)
		}
	}
	binary.LittleEndian.PutUint32(mesh[8:], 2)
	for _, i := range []int{0, 7, 9, 124, 128} {
		mesh[i] ^= 1
		if areaPair(mesh, world) {
			t.Errorf("changed field at byte %d", i)
		}
		mesh[i] ^= 1
	}
	world[16] ^= 1
	if areaPair(mesh, world) {
		t.Fatal("damaged collision accepted")
	}
	if !areaFile("denerim.dav") || areaFile("other.dav") || areaFile("data/forest.dav") {
		t.Fatal("wrong selection of files")
	}
}

func TestAreaSelection(t *testing.T) {
	q := queue{dir: t.TempDir(), seen: map[string]bool{}}
	put := func(s, d string) {
		t.Helper()
		if err := os.WriteFile(filepath.Join(q.dir, s), []byte(d), 0600); err != nil {
			t.Fatal(err)
		}
	}
	stem := "area-request-" + sampleID + "-"
	put(stem+"forest-physics.txt", "DAOV1 "+sampleID+" ruins-render\n")
	put(stem+"forest-shot.png", "DAOV1 "+sampleID+" forest-shot\n")
	if id, _, err := q.areaNext(); err != nil || id != "" {
		t.Fatal("unexpected request")
	}
	put(stem+"forest-shot.txt", "DAOV1 "+sampleID+" forest-shot\r\n")
	if id, p, err := q.areaNext(); err != nil || id != sampleID || p != "forest-shot" {
		t.Fatal("missing preset")
	}
	put(resultName(sampleID, "forest-shot"), "done")
	if id, _, err := q.areaNext(); err != nil || id != "" {
		t.Fatal("repeated preset")
	}
	for _, name := range []string{"", "ping", "forest", "ruins-snap", "../forest-shot", "denerim-render\n"} {
		if trailPreset(sampleID, name) {
			t.Fatal("unexpected preset", name)
		}
	}
}

func trailTable(video bool) []byte {
	var buf bytes.Buffer
	buf.WriteString(areaHeader + "\n")
	n := 20
	if video {
		n = 3
	}
	for i := 0; i < n; i++ {
		row := strings.Split(areaHeader, ",")
		for j := range row {
			row[j] = "0"
		}
		row[0], row[1], row[2], row[3] = sampleID, "vita", strings.Repeat("a", 40), "forest"
		row[4], row[5] = "200", "1024"
		row[6], row[7] = "motion", "scalar"
		if i%2 == 1 {
			row[7] = "neon"
		}
		if i >= 10 {
			row[6] = "mixed"
		}
		row[8] = strconv.Itoa([]int{1, 4, 16, 32, 64}[i/2%5])
		row[11] = "96"
		if video {
			row[6], row[7], row[8] = "render", "neon", "1"
			row[9] = strconv.Itoa([]int{960, 720, 480}[i])
			row[10] = strconv.Itoa([]int{544, 408, 272}[i])
			row[11] = "180"
		}
		row[12] = "12.123"
		row[len(row)-1] = "PASS"
		buf.WriteString(strings.Join(row, ",") + "\n")
	}
	return buf.Bytes()
}

func TestTrailTelemetryLayout(t *testing.T) {
	for _, video := range []bool{false, true} {
		data := trailTable(video)
		valid := func(d []byte) bool { return areaCSV(d, sampleID, "forest", "vita", video) }
		if !valid(data) || valid(data[:len(data)-1]) || areaCSV(data, sampleID, "forest", "host", video) {
			t.Fatal("wrong platform, row count or framing")
		}
		for _, change := range [][2]string{{"run_id", "job"}, {sampleID, strings.Repeat("0", 32)},
			{"200,1024", "201,1024"}, {"12.123", "NaN"}, {"12.123", "12.123,0"}, {"neon", "scalar"},
			{"forest", "ruins"}, {"PASS", "UNKNOWN"}} {
			if valid(bytes.Replace(data, []byte(change[0]), []byte(change[1]), 1)) {
				t.Fatal("accepted change", change)
			}
		}
		// An unsuccessful correctness check must be delivered, not silently lost.
		if !valid(bytes.Replace(data, []byte("PASS"), []byte("FAIL"), 1)) {
			t.Fatal("dropped failure row")
		}
	}
}

func TestTrailReply(t *testing.T) {
	prefix := "DAOV1 " + sampleID + " vita "
	data := []byte(prefix + "status 7 ruins 80 1024 -1 512 1024\n")
	if _, failed, err := areaResponse(data, sampleID, "status", "vita"); err != nil || failed {
		t.Fatal("bad status")
	}
	if _, _, err := areaResponse(data, sampleID, "forest-render", "vita"); err == nil {
		t.Fatal("status in render reply")
	}
	if _, failed, err := areaResponse([]byte(prefix+"failed 8\n"), sampleID, "ruins-render", "vita"); err != nil || !failed {
		t.Fatal("missing failure stage")
	}
	image := append([]byte(prefix+"denerim-shot 960 544\n"), make([]byte, 960*544*4)...)
	for _, bad := range [][]byte{image[:len(image)-1], bytes.Replace(image, []byte("960"), []byte("720"), 1)} {
		if _, _, err := areaResponse(bad, sampleID, "denerim-shot", "vita"); err == nil {
			t.Fatal("wrong image size")
		}
	}
	blob, fail, err := areaResponse(image, sampleID, "denerim-shot", "vita")
	if err != nil || fail {
		t.Fatal("bad capture")
	}
	screen, err := png.Decode(bytes.NewReader(blob))
	if err != nil || screen.Bounds().Dx() != 960 || screen.Bounds().Dy() != 544 {
		t.Fatal("invalid PNG")
	}
	if _, _, _, a := screen.At(0, 0).RGBA(); a != 65535 {
		t.Fatal("invisible PNG")
	}
}
