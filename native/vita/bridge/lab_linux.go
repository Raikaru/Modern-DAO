//go:build lab

// The Linux lab build is an offline developer tool. Revalidate a local
// set of results without a device, an online drive, or a publisher secret.
package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"image/png"
	"io"
	"os"
	"path/filepath"
	"strings"

	"dao.local/vita/bridge/qapack"
)

func readReceipt(dir, receipt, name string, dst any) error {
	if !validID.MatchString(receipt) {
		return badLabState
	}
	b, err := readSmall(filepath.Join(dir, "qa-"+receipt+"-"+name+".json"), 128<<10)
	if err != nil {
		return fmt.Errorf("missing or oversized %s receipt", name)
	}
	decoder := json.NewDecoder(bytes.NewReader(b))
	decoder.DisallowUnknownFields()
	if decoder.Decode(dst) != nil || decoder.Decode(new(any)) != io.EOF {
		return fmt.Errorf("invalid %s receipt", name)
	}
	return nil
}

func checkRun(dir, platform, build, id, command string, r runRecord) error {
	preset, _, ok := trailCommand(id, command)
	if !ok || r.Preset != preset || r.ID != id || r.Build != build || !validID.MatchString(build) ||
		r.Started < 0 || r.Finished <= 0 {
		return errors.New("run identity mismatch")
	}
	if s := r.Stage; len(s) != 0 && (len(s) != 3 || s[0] < 0 || s[0] > 10 || s[1] < 0 || s[1] > 2 || s[2] < 0 || s[2] > 100) {
		return errors.New("invalid checkpoint")
	}
	name := "qa-" + strings.TrimPrefix(resultName(id, preset), "area-")
	switch r.Result {
	case "deployment-failed", "start-failed", "expired", "timeout", "interrupted", "launch-lost", "invalid-response", "invalid-receipt", "owner-stop":
		if r.File != "" || r.Hash != "" {
			return errors.New("unexpected file for an incomplete test")
		}
		return nil
	case "app-error":
		name = "qa-result-" + id + "-" + preset + ".txt"
	case "pass", "check-failed":
	default:
		return errors.New("unknown outcome")
	}
	if r.File != name || r.Started == 0 {
		return errors.New("result filename or time mismatch")
	}
	// The signed job and verified ID determine the path, never a field from
	// the synchronized folder.
	data, err := readSmall(filepath.Join(dir, name), maxImage)
	if err != nil || r.Hash != hexDigest(data) {
		return errors.New("missing or changed report")
	}
	if trailImage(preset) && r.Result != "app-error" {
		cfg, err := png.DecodeConfig(bytes.NewReader(data))
		if err != nil || cfg.Width != 960 || cfg.Height != 544 || r.Result != "pass" {
			return errors.New("wrong image dimensions or outcome")
		}
		buf := bytes.NewReader(data)
		if _, err = png.Decode(buf); err != nil || buf.Len() != 0 {
			return errors.New("incomplete or extended image")
		}
		return nil
	}
	_, failed, err := areaResponse(data, id, command, platform)
	if err != nil {
		return err
	}
	verdict := "pass"
	if failed {
		verdict = "app-error"
	} else if bytes.Contains(data, []byte(",FAIL\n")) {
		verdict = "check-failed"
	}
	if verdict != r.Result {
		return errors.New("measurement verdict mismatch")
	}
	return nil
}

func checkEvidence(dir, platform, receipt string, j *qapack.Job) (jobReport, error) {
	var first jobReceipt
	var r jobReport
	if !validJob(j) || (platform != "host" && platform != "vita") {
		return r, badLabState
	}
	if err := readReceipt(dir, receipt, "accepted", &first); err != nil {
		return r, err
	}
	if err := readReceipt(dir, receipt, "summary", &r); err != nil {
		return r, err
	}
	if first != r.jobReceipt || r.Job != j.ID || r.ID != receipt || r.Build != j.Build ||
		r.Platform != platform || r.SHA256 != hexDigest(j.Self) || r.Tests != len(j.Commands) ||
		r.Accepted <= 0 || r.Finished <= 0 || len(r.Runs) == 0 || len(r.Runs) > r.Tests {
		return r, errors.New("identity, platform, acceptance or build mismatch")
	}
	source := *j
	source.ID = r.ID
	for i, row := range r.Runs {
		if err := checkRun(dir, platform, j.Build, source.RunID(i), j.Commands[i], row); err != nil {
			return r, fmt.Errorf("test %d: %w", i+1, err)
		}
		if i != len(r.Runs)-1 && row.Result != "pass" {
			return r, errors.New("additional test after failure")
		}
	}
	if r.Result != r.Runs[len(r.Runs)-1].Result || r.Result == "pass" && (len(r.Runs) != r.Tests || r.Rollback != nil) {
		return r, errors.New("inconsistent or incomplete job")
	}
	if r.Rollback != nil {
		if err := checkRun(dir, platform, r.Rollback.Build, r.ID, "status", *r.Rollback); err != nil {
			return r, fmt.Errorf("recovery: %w", err)
		}
	}
	return r, nil
}

func checkFiles(report io.Writer, args []string) error {
	if len(args) > 0 && args[0] == "setup" {
		return setupCommand(report, args[1:])
	}
	f := flag.NewFlagSet("trail-results", flag.ContinueOnError)
	f.SetOutput(io.Discard)
	pub := f.String("pub", "", "pinned public key")
	path := f.String("job", "", "previously published local job")
	expected := f.String("id", "", "trusted job ID")
	retry := f.String("receipt", "", "explicit local retry ID")
	dir := f.String("reports", "", "local report folder")
	plans := f.String("plans", "", "new local recording folder for the pace scorer")
	platform := f.String("platform", "vita", "vita or host")
	if f.Parse(args) != nil || f.NArg() != 0 || *dir == "" || *path == "" || !validID.MatchString(*expected) || *pub == "" {
		return errors.New("usage: trail-results -pub HEX -job TRUSTED.daq -id ID -reports DIR [-platform vita|host] [-receipt RETRY_ID] [-plans NEW_DIR]")
	}
	key, err := qapack.ParsePublicKey(*pub)
	if err != nil {
		return err
	}
	raw, err := readSmall(*path, qapack.MaxBytes)
	if err != nil {
		return errors.New("cannot read the local published job")
	}
	// This is an archived job authenticated by its known issue ID. No
	// data from this tool can enter the dispatch queue.
	j, err := qapack.OpenCached(raw, key, *expected)
	if err != nil {
		return err
	}
	receipt := j.ID
	if *retry != "" {
		receipt = *retry
	}
	r, err := checkEvidence(*dir, *platform, receipt, j)
	if err != nil {
		return err
	}
	if *plans != "" {
		// Reconstruct the original input lines using only the signed job.
		// Require a new folder so unrelated requests cannot be replaced.
		if err := os.Mkdir(*plans, 0700); err != nil {
			return errors.New("choose a new local folder for plans")
		}
		for i, row := range r.Runs {
			if !requiresPlan(row.Preset) {
				continue
			}
			name := "area-request-" + row.ID + "-" + row.Preset + ".txt"
			line := []byte("DAOV1 " + row.ID + " " + j.Commands[i] + "\n")
			if err := saveFile(filepath.Join(*plans, name), line); err != nil {
				return err
			}
		}
	}
	fmt.Fprintf(report, "%s  build %s  %d/%d tests  %s\n", r.Platform, r.Build, len(r.Runs), r.Tests, r.Result)
	for _, row := range r.Runs {
		fmt.Fprintf(report, "  %-18s %s", row.Preset, row.Result)
		if len(row.Stage) == 3 {
			fmt.Fprintf(report, "  checkpoint %d, area %d, %d%%", row.Stage[0], row.Stage[1], row.Stage[2])
		}
		fmt.Fprintln(report)
	}
	if r.Rollback != nil {
		fmt.Fprintf(report, "  recovery status on %s  %s\n", r.Rollback.Build, r.Rollback.Result)
	}
	if r.Result != "pass" {
		return errors.New("test failure recorded")
	}
	return nil
}

func main() {
	if err := checkFiles(os.Stdout, os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}
