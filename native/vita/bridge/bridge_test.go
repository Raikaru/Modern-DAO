package main

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const sampleID = "12345678123456781234567812345678"

func TestOwnerSuppliedEndpoint(t *testing.T) {
	for _, v := range []struct {
		addr string
		ok   bool
	}{
		{"ftp://192.168.42.8:1337/", true}, {"10.0.3.1", true}, {"172.27.1.1:2", true}, {"127.0.0.1", true},
		{"https://10.1.0.1", false}, {"ftp://example.org:1337", false}, {"8.8.8.8", false}, {"127.0.0.2", false},
		{"192.168.0.1:0", false}, {"192.168.0.2/another", false}, {"::1", false}, {"0.0.0.0:123", false},
	} {
		_, err := parseAddress(v.addr)
		if (err == nil) != v.ok {
			t.Errorf("Unexpected result for %q", v.addr)
		}
	}
	if p, err := passivePort("Entering Passive Mode (10,0,0,1,8,2)"); err != nil || p != 2050 {
		t.Fatal(p, err)
	}
	for _, s := range []string{"(1,2,3,4,256,5)", "(0,0,0,0,0,0)", "bad reply"} {
		if _, err := passivePort(s); err == nil {
			t.Fatal("invalid passive port")
		}
	}
}

func TestQueue(t *testing.T) {
	dir := t.TempDir()
	put := func(name, body string) {
		t.Helper()
		if err := os.WriteFile(filepath.Join(dir, name), []byte(body), 0600); err != nil {
			t.Fatal(err)
		}
	}
	if checkFolder(dir) == nil {
		t.Fatal("missing marker")
	}
	put("DAO-VITA-1.txt", marker+"\r\n")
	if err := checkFolder(dir); err != nil {
		t.Fatal(err)
	}
	q := queue{dir: dir, seen: map[string]bool{}}
	put("request-"+sampleID+"-unrecognized.txt", "DAOB1 "+sampleID+" unrecognized")
	file := "request-" + sampleID + "-queries.txt"
	check := func(expected string) {
		t.Helper()
		id, p, err := q.next()
		if err != nil || p != expected || (p != "" && id != sampleID) {
			t.Fatalf("id=%q, preset=%q, err=%v", id, p, err)
		}
	}
	for _, body := range []string{"", "DAOB1 " + sampleID, "DAOB1 " + sampleID + " crowd", strings.Repeat("q", 100), "DAOB1 " + sampleID + " queries more"} {
		put(file, body)
		check("")
	}
	put(file, "DAOB1 "+sampleID+" queries\r\n")
	check("queries")
	out := filepath.Join(dir, "result-"+sampleID+"-queries.csv")
	if publish(out, []byte("a")) != nil || publish(out, []byte("b")) == nil {
		t.Fatal("exclusive create")
	}
	check("")
}

func TestResponse(t *testing.T) {
	for _, preset := range []string{"standard", "crowd", "queries", "cloth"} {
		var out strings.Builder
		fmt.Fprintln(&out, csvHeader)
		tasks := []struct {
			name         string
			count, items int
		}{{"rays", 1024, 1}, {"sweeps", 384, 1}, {"walking", 384, 1}, {"active", 120, 32}, {"sleeping", 120, 32}, {"cloth", 90, 64}}
		switch preset {
		case "queries":
			for i := 0; i < 3; i++ {
				tasks[i].count *= 4
			}
		case "crowd":
			tasks[3].items = 128
			tasks[4].items = 128
		case "cloth":
			tasks[5].items = 256
		}
		for i := 1; i <= 3; i++ {
			for _, w := range tasks {
				fmt.Fprintf(&out, "%s,%d,vita,unversioned,1,%s,%d,%d,%d,%d,17,PASS\n", sampleID, i, w.name, w.count, w.items, w.count, w.count)
			}
		}
		raw := out.String()
		if n, err := validate([]byte(raw), sampleID, preset, "vita"); n != 0 || err != nil {
			t.Fatal(n, err)
		}
		failed := strings.Replace(raw, ",17,PASS", ",0,FAIL", 1)
		if n, err := validate([]byte(failed), sampleID, preset, "vita"); n != 1 || err != nil {
			t.Fatal(n, err)
		}
		bad := []string{raw[:len(raw)-9], raw + "extra", strings.Repeat("1", maxResponse+1)}
		for from, to := range map[string]string{sampleID: strings.Repeat("a", 32), "vita": "host", "rays": "walking", ",17,PASS": ",0,PASS", "PASS": "FAIL", ",17,": ",=1,", ",1,rays": ",0,rays"} {
			bad = append(bad, strings.Replace(raw, from, to, 1))
		}
		for _, body := range bad {
			if _, err := validate([]byte(body), sampleID, preset, "vita"); err == nil {
				t.Fatal("invalid report accepted")
			}
		}
	}
}
