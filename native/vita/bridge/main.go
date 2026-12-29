// DAO Physics hardware benchmark. A foreground Windows console client.
// Only the owner supplies a device address. The synchronized folder carries
// fixed benchmark names and validated CSVs, never programs or pairing data.
package main

import (
	"bufio"
	"bytes"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
	"time"
)

const marker = "DAO Physics - private linked benchmark folder. Protocol DAOB1."

func checkFolder(dir string) error {
	if !filepath.IsAbs(dir) {
		return errors.New("enter the full path to the mounted DAO Vita Bench folder")
	}
	b, err := readSmall(filepath.Join(dir, "DAO-VITA-1.txt"), 128)
	if err != nil || strings.TrimSpace(string(b)) != marker {
		return errors.New("folder marker missing. Refresh the cloud mount and select DAO Vita Bench itself")
	}
	return nil
}

func publish(path string, data []byte) error {
	return publishLimited(path, data, maxResponse)
}

func publishLimited(path string, data []byte, limit int64) error {
	if int64(len(data)) > limit {
		return errors.New("report is too large to publish")
	}
	file, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0600)
	if err != nil {
		return err
	}
	_, writeErr := file.Write(data)
	err = file.Close()
	if writeErr != nil {
		return writeErr
	}
	if err != nil {
		return err
	}
	// Some synchronized drives have delayed readback after Close.
	for i := 0; i < 5; i++ {
		got, err := readSmall(path, limit)
		if err == nil && bytes.Equal(data, got) {
			return nil
		}
		time.Sleep(500 * time.Millisecond)
	}
	return errors.New("could not verify the written file on this drive")
}

type queue struct {
	dir, platform string
	seen          map[string]bool
	deadline      time.Time
}

func (q *queue) next() (string, string, error) {
	entries, err := os.ReadDir(q.dir)
	if err != nil {
		return "", "", err
	}
	for _, entry := range entries {
		m := requestFile.FindStringSubmatch(entry.Name())
		if m == nil || q.seen[m[1]] {
			continue
		}
		id, preset := m[1], m[2]
		name := filepath.Join(q.dir, "result-"+id+"-"+preset+".csv")
		if _, err = os.Lstat(name); err == nil {
			q.seen[id] = true
			continue
		} else if !errors.Is(err, os.ErrNotExist) {
			return "", "", err
		}
		b, err := readSmall(filepath.Join(q.dir, entry.Name()), 96)
		// Partial downloads will be retried on the next poll.
		if err == nil && strings.TrimSpace(string(b)) == "DAOB1 "+id+" "+preset {
			return id, preset, nil
		}
	}
	return "", "", nil
}

func (q *queue) link(d device, session string) error {
	stamp := func() string { return "DAOB1 " + q.platform + " " + time.Now().UTC().Format("20060102T150405Z") }
	if err := publish(filepath.Join(q.dir, "online-"+session+".txt"), []byte(stamp()+"\n")); err != nil {
		return fmt.Errorf("cannot write to DAO Vita Bench: %w", err)
	}
	fmt.Println("Linked. Leave this window and DAO Physics open. Press Cross on the Vita to finish.")
	completed := 0
	defer func() {
		fmt.Printf("Link closed after %d tests. Press Cross if the app is still open.\n", completed)
		if err := publish(filepath.Join(q.dir, "closed-"+session+".txt"), []byte(fmt.Sprintf("%s %d\n", stamp(), completed))); err != nil {
			fmt.Println("Could not confirm the closing marker on the synchronized drive.")
		}
	}()
	last := time.Now()
	for completed < 24 && time.Now().Before(q.deadline) {
		id, preset, err := q.next()
		if err != nil {
			return fmt.Errorf("cannot read the synchronized folder: %w", err)
		}
		if id != "" {
			fmt.Printf("Running %s...\n", preset)
			data, err := d.sample(id, preset)
			if err != nil {
				return err
			}
			failed, err := validate(data, id, preset, q.platform)
			if err != nil {
				return err
			}
			name := "result-" + id + "-" + preset + ".csv"
			if err = publish(filepath.Join(q.dir, name), data); err != nil {
				// Preserve this result beside the local helper if a mount goes offline.
				if exe, e := os.Executable(); e == nil {
					backup := filepath.Join(filepath.Dir(exe), name)
					if publish(backup, data) == nil {
						fmt.Println("A local copy is next to this program.")
					}
				}
				return fmt.Errorf("could not save the report to the synchronized drive: %w", err)
			}
			fmt.Printf("Saved %s, %d of 18 checks failed.\n", preset, failed)
			q.seen[id] = true
			completed++
			last = time.Now()
			continue
		}
		if time.Since(last) >= 20*time.Second {
			if !d.ready(session) {
				break
			}
			last = time.Now()
		}
		time.Sleep(4 * time.Second)
	}
	return nil
}

func readLine(in *bufio.Reader, prompt string) (string, error) {
	fmt.Print(prompt + " ")
	s, err := in.ReadString('\n')
	if err != nil && len(s) == 0 {
		return "", io.EOF
	}
	return strings.Trim(strings.TrimSpace(s), "\""), nil
}

func run(in *bufio.Reader) error {
	fmt.Println("DAO Physics 1.01 | Local Vita benchmark link")
	fmt.Println("Use trusted private Wi-Fi. Pairing is unencrypted. No port forwarding.")
	app, err := loadPackage()
	if err != nil {
		return err
	}
	fmt.Println("Open DAO Vita Bench in File Explorer, then copy its full address.")
	var dir string
	for {
		dir, err = readLine(in, "Paste that folder path and press Enter:")
		if err != nil {
			return err
		}
		if err = checkFolder(dir); err == nil {
			break
		}
		fmt.Println(err)
	}
	fmt.Println("Start FTP in VitaShell with SELECT.")
	var d device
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
		pair, err := freshID()
		if err != nil {
			return err
		}
		fmt.Println("Copying DAO Physics and verifying both files ...")
		if err = stage(address, app, pair); err != nil {
			return fmt.Errorf("FTP transfer failed. Check the Wi-Fi connection and VitaShell address before installing. %w", err)
		}
		d = device{address.Addr(), pair}
		break
	}
	session, err := freshID()
	if err != nil {
		return err
	}
	fmt.Println("Verified. Stop FTP. Install ux0:data/dao-physics/dao-physics.vpk in VitaShell.")
	fmt.Println("If DAO Physics 1.01 is already installed, just launch it.")
	fmt.Println("After all three passes press Triangle to link. Waiting up to 12 minutes ...")
	until := time.Now().Add(12 * time.Minute)
	for !d.ready(session) {
		if time.Now().After(until) {
			return errors.New("no paired app. Check Wi-Fi, version 1.01 and Triangle")
		}
		time.Sleep(3 * time.Second)
	}
	platform := "vita"
	if d.host.IsLoopback() {
		platform = "host"
	}
	q := queue{dir, platform, map[string]bool{}, time.Now().Add(2 * time.Hour)}
	return q.link(d, session)
}

func consoleMain() {
	in := bufio.NewReader(os.Stdin)
	start := run
	if areaDigest != "" {
		start = runArea
	}
	err := start(in)
	if err != nil {
		fmt.Println("Stopped.", err)
	}
	readLine(in, "Press Enter to close.")
	if err != nil {
		os.Exit(1)
	}
}
