package main

import (
	"bytes"
	"image/png"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
)

const samplePlan = "720 8 1 1 12 30,-1000,0,1000,-5,9 15,0,0,0,0,0"

func TestTrialGrammar(t *testing.T) {
	plan, ok := parseTrial(samplePlan)
	if !ok || plan.width != "720" || plan.height != "408" || plan.budget != "8388608" ||
		plan.kernel != "1" || plan.cadence != "1" || plan.limit != "12" || plan.crc != "3381147101" {
		t.Fatal("plan or CRC mismatch")
	}
	const segment = " 1,-1000,1000,-1000,1000,-1000"
	for _, raw := range []string{
		"960 16 1 1 12 1800,1000,1000,1000,1000,1000",
		"480 0 0 0 0 1,0,0,0,0,0",
		"720 4 1 0 3" + strings.Repeat(segment, 32),
		"960 12 0 1 8 1799,0,0,0,0,0" + segment,
	} {
		if _, ok := parseTrial(raw); !ok {
			t.Errorf("rejected valid plan %q", raw)
		}
	}
	const controls = "720 8 1 1 12"
	for _, raw := range []string{
		"", controls, " " + samplePlan, samplePlan + " ", samplePlan + "\r", samplePlan + "\n",
		"0720 8 1 1 12" + segment, "1080 8 1 1 12" + segment, "720  8 1 1 12" + segment,
		"720\t8 1 1 12" + segment, "720 2 1 1 12" + segment, "720 20 1 1 12" + segment,
		"720 08 1 1 12" + segment, "720 -4 1 1 12" + segment, "720 8 2 1 12" + segment,
		"720 8 0 2 12" + segment, "720 8 +1 1 12" + segment, "720 8 1 1 13" + segment,
		"720 8 1 1 -1" + segment, "720 8 1 1 01" + segment, controls + strings.Repeat(segment, 33),
		controls + " 0,0,0,0,0,0", controls + " 1801,0,0,0,0,0",
		controls + " 1800,0,0,0,0,0" + segment, controls + " 01,0,0,0,0,0",
		controls + " 1,0,0,0,0", controls + " 1,0,0,0,0,0,0", controls + " 1,0,,0,0,0",
		controls + " 1,0,0,0,0,-0", controls + " 1,+1,0,0,0,0", controls + " 1,0,0,-01,0,0",
		controls + " 1,0,0,-1001,0,0", controls + " 1,0,0,0,1001,0", controls + " 1,0,0,0,0,0.1",
		controls + " 1,０,0,0,0,0", controls + " 1,0,0,0,0,0\x00", controls + " 1," + strings.Repeat("9", 70) + ",0,0,0,0",
	} {
		if _, ok := parseTrial(raw); ok {
			t.Errorf("accepted malformed plan %q", raw)
		}
	}
}

func TestTrialSelectionAndWire(t *testing.T) {
	d := device{pair: strings.Repeat("b", 32)}
	prefix := "DAOV1 " + sampleID + " "
	for _, area := range areaNames {
		for _, action := range []string{"-tour", "-photo"} {
			preset := area + action
			command := preset + " " + samplePlan
			if got, ok := localCommand([]byte(prefix+command+"\n"), sampleID, preset); !ok || got != command {
				t.Fatal("local command", preset)
			}
			line, name, ok := d.trailLine(sampleID, command)
			if !ok || name != preset || line != "DAOV1 "+d.pair+" "+sampleID+" "+command+"\n" {
				t.Fatal("wire command", preset)
			}
			if trailImage(name) != (action == "-photo") {
				t.Fatal("wrong transport size", name)
			}
		}
	}
	for _, command := range []string{"forest-photo", "ruins-tour ", "ping " + samplePlan, "forest-shot " + samplePlan,
		"forest-pace " + samplePlan, "forest-tour " + samplePlan + "\nstatus", "other-tour " + samplePlan} {
		if _, _, ok := d.trailLine(sampleID, command); ok {
			t.Fatal("unexpected command", command)
		}
	}
	if _, _, ok := d.trailLine(d.pair, "forest-tour "+samplePlan); ok {
		t.Fatal("colliding identifiers")
	}

	q := queue{dir: t.TempDir(), seen: map[string]bool{}}
	name := "denerim-tour"
	file := filepath.Join(q.dir, "area-request-"+sampleID+"-"+name+".txt")
	check := func(body, want string) {
		t.Helper()
		if err := os.WriteFile(file, []byte(body), 0600); err != nil {
			t.Fatal(err)
		}
		id, got, err := q.areaNext()
		if err != nil || got != want || (want == "" && id != "") || (want != "" && id != sampleID) {
			t.Fatal("unexpected queue choice", id, got, err)
		}
	}
	command := name + " 960 16 1 1 12" + strings.Repeat(" 50,-1000,-1000,1000,-1000,1000", 32)
	body := prefix + command
	for _, bad := range []string{body, body + "\r\n", body + "\n\n", body + " \n", " " + body + "\n",
		strings.Replace(body, sampleID, strings.Repeat("0", 32), 1) + "\n", prefix + "forest-tour " + samplePlan + "\n",
		prefix + "denerim-photo " + samplePlan + "\n", body + "\nstatus\n", strings.Repeat("a", trialLineLimit)} {
		check(bad, "")
	}
	check(body+"\n", command)
	if err := os.WriteFile(filepath.Join(q.dir, resultName(sampleID, name)), []byte("done"), 0600); err != nil {
		t.Fatal(err)
	}
	check(body+"\n", "")
}

func TestPhotoResponse(t *testing.T) {
	command := "ruins-photo " + samplePlan
	prefix := "DAOV1 " + sampleID + " vita "
	image := append([]byte(prefix+"ruins-photo 960 544\n"), make([]byte, 960*544*4)...)
	for _, bad := range [][]byte{image[:len(image)-1], append(bytes.Clone(image), 0),
		bytes.Replace(image, []byte("960 544"), []byte("720 408"), 1),
		bytes.Replace(image, []byte("ruins-photo"), []byte("ruins-shot"), 1)} {
		if _, _, err := areaResponse(bad, sampleID, command, "vita"); err == nil {
			t.Fatal("bad photo accepted")
		}
	}
	data, failed, err := areaResponse(image, sampleID, command, "vita")
	if err != nil || failed || resultName(sampleID, "ruins-photo") != "area-result-"+sampleID+"-ruins-photo.png" {
		t.Fatal("photo response")
	}
	screen, err := png.DecodeConfig(bytes.NewReader(data))
	if err != nil || screen.Width != 960 || screen.Height != 544 {
		t.Fatal("wrong PNG size")
	}
	if _, failed, err := areaResponse([]byte(prefix+"failed 9\n"), sampleID, command, "vita"); err != nil || !failed {
		t.Fatal("lost photo failure")
	}
}

func tourTable(platform string, columns map[string]string) []byte {
	var out strings.Builder
	out.WriteString(tourHeader + "\n")
	fields := strings.Split(tourHeader, ",")
	for block := 0; block < 12; block++ {
		row := make([]string, len(fields))
		for j := range row {
			row[j] = "0"
		}
		row[0], row[1], row[2], row[3], row[4] = sampleID, platform, "display", "unversioned", "denerim"
		row[5], row[6], row[7], row[8], row[9], row[10] = "123", "1024", "neon", "paced", "720", "408"
		row[11], row[12] = strconv.Itoa(block), "180"
		if block == 0 {
			row[11], row[12] = "warmup", "60"
		}
		if block == 11 {
			row[11], row[12] = "total", "1800"
		}
		row[56] = "8388608"
		if platform == "host" {
			row[2], row[7], row[56] = "process", "scalar", "0"
		}
		copy(row[len(row)-9:], []string{"3381147101", "1", "12", "4", "21.000", "1.000", "4.125", "102", "PASS"})
		for j, name := range fields {
			if val, ok := columns[name]; ok {
				row[j] = val
			}
		}
		out.WriteString(strings.Join(row, ",") + "\n")
	}
	return []byte(out.String())
}

func TestTourResponse(t *testing.T) {
	command := "denerim-tour " + samplePlan
	accept := func(data []byte, preset, platform string) bool {
		got, failed, err := areaResponse(data, sampleID, preset, platform)
		return err == nil && !failed && bytes.Equal(got, data)
	}
	data := tourTable("vita", nil)
	if !accept(data, command, "vita") || !accept(tourTable("host", nil), command, "host") ||
		!accept(tourTable("vita", map[string]string{"status": "FAIL", "source": "process"}), command, "vita") {
		t.Fatal("lost valid tour telemetry")
	}
	if !accept(tourTable("vita", map[string]string{"kernel": "scalar", "width": "480", "height": "272", "budget_bytes": "0",
		"actor_limit": "0", "display_pacer": "0", "plan_crc": "3815828080"}),
		"denerim-tour 480 0 0 0 0 1,0,0,0,0,0", "vita") {
		t.Fatal("scalar solo tour")
	}
	for field, val := range map[string]string{"plan_crc": "3381147102", "display_pacer": "0", "actor_limit": "11",
		"revision": "101", "kernel": "scalar", "mode": "uncapped", "width": "960", "height": "544", "budget_bytes": "0",
		"residents": "=1", "contacts_drawn": "NaN", "resident_updates": "-2", "resident_draws": "1.0000", "area": "forest"} {
		if accept(tourTable("vita", map[string]string{field: val}), command, "vita") {
			t.Fatal("accepted changed " + field)
		}
	}
	if accept(data, "denerim-pace", "vita") || accept(data, "denerim-photo "+samplePlan, "vita") ||
		accept(data, strings.Replace(command, "-1000", "-999", 1), "vita") ||
		accept(data[:len(data)-1], command, "vita") ||
		accept(bytes.Replace(data, []byte("total,1800"), []byte("total,1801"), 1), command, "vita") ||
		accept(tourTable("host", map[string]string{"kernel": "neon"}), command, "host") ||
		accept(tourTable("host", map[string]string{"budget_bytes": "4194304"}), command, "host") {
		t.Fatal("accepted wrong tour or platform")
	}
}
