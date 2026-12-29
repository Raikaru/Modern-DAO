// The DAO Trail companion uses the same owner-selected endpoint and
// mount as DAO Physics. Only the six local area files, VPK and a fresh
// pairing may be transferred to the handheld.
package main

import (
	"bufio"
	"bytes"
	"encoding/binary"
	"errors"
	"fmt"
	"hash/crc32"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"time"
)

var areaDigest string

const (
	areaFolder  = "/ux0:/data/dao-area"
	areaPackage = "dao-area.vpk"
	maxImage    = 3 << 20
)

var areaNames = []string{"forest", "ruins", "denerim"}

const presetPattern = "(status|(?:forest|ruins|denerim)-(?:physics|render|shot|walk|pace|tour|photo)|campaign-(?:check|tour|photo))"

var areaRequest = regexp.MustCompile("^area-request-([a-f0-9]{32})-" + presetPattern + "\\.txt$")

func trailImage(preset string) bool {
	return strings.HasSuffix(preset, "-shot") || strings.HasSuffix(preset, "-walk") ||
		strings.HasSuffix(preset, "-photo")
}

func areaFile(name string) bool {
	if name == "link.txt" || name == areaPackage {
		return true
	}
	for _, area := range areaNames {
		if name == area+".bin" || name == area+".dav" {
			return true
		}
	}
	return false
}

func areaPair(dav, collision []byte) bool {
	if len(dav) <= 136 || !bytes.Equal(dav[:8], []byte("DAOVITA\x00")) {
		return false
	}
	version := binary.LittleEndian.Uint32(dav[8:])
	return (version >= 2 && version <= 5) && len(collision) >= 16 &&
		int(binary.LittleEndian.Uint32(dav[124:])) == len(collision) &&
		binary.LittleEndian.Uint32(dav[128:]) == crc32.ChecksumIEEE(collision)
}

func kit() ([]stageFile, error) {
	app, err := findPackage(areaPackage, areaDigest)
	if err != nil {
		return nil, err
	}
	files := []stageFile{{areaPackage, app}}
	exe, err := os.Executable()
	if err != nil {
		return nil, err
	}
	for _, name := range areaNames {
		base := filepath.Join(filepath.Dir(exe), "data", name)
		mesh, err := readSmall(base+".dav", 80<<20)
		if err != nil {
			return nil, fmt.Errorf("extract the entire ZIP including data/%s.dav", name)
		}
		collision, err := readSmall(base+".bin", 16<<20)
		if err != nil || !areaPair(mesh, collision) {
			return nil, fmt.Errorf("missing or mismatched pair for %s in data", name)
		}
		files = append(files, stageFile{name + ".dav", mesh}, stageFile{name + ".bin", collision})
	}
	return files, nil
}

func resultName(id, preset string) string {
	ext := ".csv"
	if trailImage(preset) {
		ext = ".png"
	}
	if preset == "status" {
		ext = ".txt"
	}
	return "area-result-" + id + "-" + preset + ext
}

func (q *queue) areaNext() (string, string, error) {
	entries, err := os.ReadDir(q.dir)
	if err != nil {
		return "", "", err
	}
	for _, entry := range entries {
		m := areaRequest.FindStringSubmatch(entry.Name())
		if m == nil || q.seen[m[1]] {
			continue
		}
		id, preset := m[1], m[2]
		for _, name := range []string{resultName(id, preset), "area-failed-" + id + "-" + preset + ".txt"} {
			if _, e := os.Lstat(filepath.Join(q.dir, name)); e == nil {
				q.seen[id] = true
				break
			} else if !errors.Is(e, os.ErrNotExist) {
				return "", "", e
			}
		}
		if q.seen[id] {
			continue
		}
		limit := int64(96)
		if requiresPlan(preset) {
			limit = trialLineLimit - 1
		}
		data, err := readSmall(filepath.Join(q.dir, entry.Name()), limit)
		if err == nil {
			if command, ok := localCommand(data, id, preset); ok {
				return id, command, nil
			}
		}
	}
	return "", "", nil
}

func (q *queue) areaLink(d device, session string) error {
	stamp := func() string { return "DAOV1 " + q.platform + " " + time.Now().UTC().Format("20060102T150405Z") }
	if err := publish(filepath.Join(q.dir, "area-online-"+session+".txt"), []byte(stamp()+"\n")); err != nil {
		return err
	}
	fmt.Println("Linked. Keep DAO Trail and this window open. Circle on Vita ends the link.")
	done := 0
	defer func() {
		fmt.Printf("Finished %d requests.\n", done)
		if publish(filepath.Join(q.dir, "area-closed-"+session+".txt"), []byte(fmt.Sprintf("%s %d\n", stamp(), done))) != nil {
			fmt.Println("Closing marker unavailable.")
		}
	}()
	last := time.Now()
	for done < 32 && time.Now().Before(q.deadline) {
		id, command, err := q.areaNext()
		if err != nil {
			return fmt.Errorf("sync folder unavailable: %w", err)
		}
		if id != "" {
			preset, _, _ := strings.Cut(command, " ")
			fmt.Printf("Running %s ...\n", preset)
			data, err := d.trail(id, command)
			if err != nil {
				return fmt.Errorf("transfer interrupted during %s. Check the Vita screen. %w", preset, err)
			}
			data, failed, err := areaResponse(data, id, command, q.platform)
			if err != nil {
				return err
			}
			name := resultName(id, preset)
			if failed {
				name = "area-failed-" + id + "-" + preset + ".txt"
			}
			if err = publishLimited(filepath.Join(q.dir, name), data, maxImage); err != nil {
				if exe, e := os.Executable(); e == nil && publishLimited(filepath.Join(filepath.Dir(exe), name), data, maxImage) == nil {
					fmt.Println("A backup is next to Vita-Link.")
				}
				return fmt.Errorf("could not verify the report on this drive: %w", err)
			}
			if failed {
				fmt.Println("Test interrupted on the device. Saved the failure stage.")
			} else {
				fmt.Println("Saved", name)
			}
			done++
			q.seen[id] = true
			last = time.Now()
			continue
		}
		if time.Since(last) >= 15*time.Second {
			if !d.areaReady(session) && !d.areaReady(session) {
				break
			}
			last = time.Now()
		}
		time.Sleep(3 * time.Second)
	}
	return nil
}

func runArea(in *bufio.Reader) error {
	fmt.Println("DAO Trail | PS Vita area tests")
	fmt.Println("Use private Wi-Fi only. Local traffic is unencrypted. No port forwarding.")
	fmt.Println("The link can save test reports and in-app images to DAO Vita Bench.")
	files, err := kit()
	if err != nil {
		return err
	}
	var dir string
	for {
		dir, err = readLine(in, "Paste the full path to the mounted DAO Vita Bench folder:")
		if err != nil {
			return err
		}
		if err = checkFolder(dir); err == nil {
			break
		}
		fmt.Println(err)
	}
	pair, err := freshID()
	if err != nil {
		return err
	}
	session, err := freshID()
	if err != nil {
		return err
	}
	var d device
	fmt.Println("Start FTP in VitaShell with SELECT. Leave it open until transfer is verified.")
	for {
		raw, err := readLine(in, "VitaShell FTP address and port:")
		if err != nil {
			return err
		}
		address, err := parseAddress(raw)
		if err != nil {
			fmt.Println(err)
			continue
		}
		transfer := files
		mode, err := readLine(in, "Press Enter for a full install. Type LINK only if this kit is already installed:")
		if err != nil {
			return err
		}
		if strings.EqualFold(mode, "link") {
			transfer = nil
		} else if mode != "" {
			fmt.Println("Enter a blank line or LINK.")
			continue
		}
		if err = stageFiles(address, areaFolder, append(transfer, stageFile{"link.txt", []byte(pair)})); err != nil {
			return fmt.Errorf("transfer failed. Retry with FTP open before installing. %w", err)
		}
		d = device{address.Addr(), pair}
		break
	}
	fmt.Println("Verified. Stop FTP. Install ux0:data/dao-area/dao-area.vpk once with VitaShell.")
	fmt.Println("Open DAO Trail. Try walking, then press Triangle in the area to link.")
	fmt.Println("If text in this window is selected, press Esc to resume.")
	for minute := 1; !d.areaReady(session); minute++ {
		if minute > 360 {
			return errors.New("no paired DAO Trail app after waiting for installation")
		}
		if minute%10 == 1 {
			fmt.Println("Waiting for Triangle on the Vita ...")
		}
		time.Sleep(3 * time.Second)
	}
	platform := "vita"
	if d.host.IsLoopback() {
		platform = "host"
	}
	q := queue{dir, platform, map[string]bool{}, time.Now().Add(2 * time.Hour)}
	return q.areaLink(d, session)
}
