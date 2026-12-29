//go:build lab

package main

import (
	"bytes"
	"crypto/ed25519"
	"errors"
	"flag"
	"fmt"
	"io"
	"path/filepath"
	"strings"

	"dao.local/vita/bridge/qapack"
)

// The developer supplies the original signed jobs from the release
// directory. The report directory is never searched for issuers or jobs.
func setupJob(path string, pub ed25519.PublicKey) (*qapack.Job, error) {
	parts := inboxName.FindStringSubmatch(filepath.Base(path))
	if parts == nil {
		return nil, errors.New("expected the original qa-<id>.daq filename")
	}
	data, err := readSmall(path, qapack.MaxBytes)
	if err != nil {
		return nil, errors.New("missing original startup job")
	}
	job, err := qapack.OpenCached(data, pub, parts[1])
	if err != nil || !validJob(job) {
		return nil, errors.New("could not verify the original startup job")
	}
	return job, nil
}

func setupCommand(out io.Writer, args []string) error {
	f := flag.NewFlagSet("trail-results setup", flag.ContinueOnError)
	f.SetOutput(io.Discard)
	pub := f.String("pub", "", "pinned public key")
	a := f.String("baseline", "", "original signed baseline")
	b := f.String("update", "", "original signed update")
	root := f.String("reports", "", "local report folder")
	platform := f.String("platform", "vita", "vita or host")
	requireUSB := f.Bool("usb", false, "require the first link and the USB-specific setup receipts")
	requireVC := f.Bool("vcusb", false, "require stock VitaCompanion USB and the application power check")
	firstID := f.String("baseline-receipt", "", "explicit baseline retry, if needed")
	secondID := f.String("update-receipt", "", "explicit update retry, if needed")
	if f.Parse(args) != nil || f.NArg() != 0 || *root == "" || *pub == "" || *a == "" || *b == "" ||
		(*platform != "host" && *platform != "vita") || (*requireUSB && *requireVC) {
		return errors.New("usage: trail-results setup -pub HEX -baseline FIRST.daq -update SECOND.daq -reports DIR [-platform vita|host] [-usb|-vcusb] [-baseline-receipt ID] [-update-receipt ID]")
	}
	key, err := qapack.ParsePublicKey(*pub)
	if err != nil {
		return err
	}
	first, err := setupJob(*a, key)
	if err != nil {
		return err
	}
	second, err := setupJob(*b, key)
	if err != nil {
		return err
	}
	if *requireVC {
		link, err := readSetupLink(*root, first.ID, *platform, "linked")
		if err != nil || link.Transport != "vcusb" {
			return errors.New("expected stock VitaCompanion USB evidence")
		}
	}
	return checkSetup(out, *root, *platform, first, second, *firstID, *secondID, *requireUSB)
}

type setupLink struct {
	Platform  string `json:"platform"`
	Step      string `json:"step"`
	Power     *bool  `json:"external_power"`
	Title     *bool  `json:"title"`
	Areas     *bool  `json:"area_files"`
	Transport string `json:"transport"`
	Reserve   *bool  `json:"battery_reserve"`
	Version   string `json:"version"`
	Policy    string `json:"power_policy"`
	Station   *bool  `json:"station"`
}

func readSetupLink(dir, id, platform, name string) (setupLink, error) {
	var link setupLink
	if err := readReceipt(dir, id, name, &link); err != nil {
		return setupLink{}, err
	}
	if link.Step != "linked" || link.Platform != platform || link.Title == nil || link.Areas == nil {
		return setupLink{}, errors.New("incomplete or mismatched link receipt")
	}
	if link.Transport == "vcusb" {
		if name != "linked" || link.Version != "1.13" || link.Policy != "qa-app" || link.Station == nil || !*link.Station ||
			link.Power != nil || link.Reserve != nil {
			return setupLink{}, errors.New("inconsistent stock USB policy or station receipt")
		}
		return link, nil
	}
	if link.Power == nil || link.Version != "" || link.Policy != "" || link.Station != nil {
		return setupLink{}, errors.New("missing power flag or mixed transport evidence")
	}
	if link.Transport == "usb" {
		if link.Reserve == nil || (*link.Reserve && *link.Power) {
			return setupLink{}, errors.New("inconsistent USB power flags")
		}
	} else if link.Transport != "" || link.Reserve != nil || name == "usb-linked" {
		return setupLink{}, errors.New("unrecognized transport or power fields")
	}
	return link, nil
}

// Older profiles can carry Wi-Fi history. The separate USB observations
// establish that the drive was prepared and a serial status reply arrived.
// Waiting notes can never replace either observation.
func checkUSBSetup(dir, id, platform string) error {
	var staged struct {
		Platform  string `json:"platform"`
		Step      string `json:"step"`
		Transport string `json:"transport"`
	}
	if err := readReceipt(dir, id, "usb-staged", &staged); err != nil {
		return err
	}
	if staged.Step != "staged" || staged.Platform != platform || staged.Transport != "usb" {
		return errors.New("incomplete or mismatched USB staging receipt")
	}
	_, err := readSetupLink(dir, id, platform, "usb-linked")
	return err
}

func checkSetup(out io.Writer, dir, platform string, first, second *qapack.Job, firstID, secondID string, requireUSB bool) error {
	if !validJob(first) || !validJob(second) || first.ID == second.ID ||
		first.Build == second.Build || bytes.Equal(first.Self, second.Self) ||
		strings.Join(first.Commands, "\n") != "status\nforest-physics\nforest-walk" ||
		strings.Join(second.Commands, "\n") != "status\ndenerim-physics\nruins-walk" {
		return errors.New("expected the two distinct startup builds and their original test lists")
	}
	if firstID == "" {
		firstID = first.ID
	}
	if secondID == "" {
		secondID = second.ID
	}
	if (platform != "host" && platform != "vita") || firstID == secondID || !validID.MatchString(firstID) || !validID.MatchString(secondID) {
		return errors.New("invalid startup platform or receipt IDs")
	}
	var staged struct {
		Platform string `json:"platform"`
		Step     string `json:"step"`
		Build    string `json:"build"`
	}
	if err := readReceipt(dir, first.ID, "staged", &staged); err != nil {
		return err
	}
	if staged.Step != "staged" || staged.Platform != platform || staged.Build != first.Build {
		return errors.New("staging receipt does not match this baseline and platform")
	}
	fmt.Fprintln(out, platform, "  staging receipt verified")
	linked, err := readSetupLink(dir, first.ID, platform, "linked")
	if err != nil {
		return err
	}
	if requireUSB && linked.Transport != "usb" {
		return errors.New("the first paired reply was not over USB")
	}
	if linked.Transport == "usb" {
		if err := checkUSBSetup(dir, first.ID, platform); err != nil {
			return err
		}
		fmt.Fprintln(out, "USB drive and serial link verified  battery reserve", *linked.Reserve)
	}
	// These flags describe the first reply only. A user can connect power
	// or finish installing the title before the first test starts.
	if linked.Transport == "vcusb" {
		if !vcCompatible(first) || !vcCompatible(second) {
			return errors.New("missing QA power policy")
		}
		for _, step := range []string{"staged", "area-checked"} {
			var note struct{ Platform, Step, Transport string }
			if err := readReceipt(dir, first.ID, "usb-"+step, &note); err != nil || note.Platform != platform || note.Step != step || note.Transport != "usb" {
				return errors.New("missing stock USB setup evidence")
			}
		}
		fmt.Fprintf(out, "stock VitaCompanion 1.13 USB  plaintext  power checked by QA app  title %t  areas %t\n", *linked.Title, *linked.Areas)
	} else {
		fmt.Fprintf(out, "initial link  power %t  title %t  area files %t\n", *linked.Power, *linked.Title, *linked.Areas)
	}
	var last int64
	for _, batch := range []struct {
		name, id string
		job      *qapack.Job
	}{
		{"baseline", firstID, first}, {"update", secondID, second},
	} {
		report, err := checkEvidence(dir, platform, batch.id, batch.job)
		if err != nil {
			return fmt.Errorf("%s: %w", batch.name, err)
		}
		if report.Result != "pass" {
			return fmt.Errorf("%s did not pass (%s)", batch.name, report.Result)
		}
		if report.Accepted < last {
			return errors.New("startup reports do not establish baseline before update")
		}
		last = report.Accepted
		for _, row := range report.Runs {
			if row.Started < last || row.Finished < row.Started || row.Finished > report.Finished {
				return errors.New("startup reports do not establish sequential launches")
			}
			last = row.Finished
		}
		last = report.Finished
		fmt.Fprintln(out, batch.name, "  3/3 results verified")
	}
	fmt.Fprintln(out, platform, "  setup passed with two distinct signed builds")
	return nil
}
