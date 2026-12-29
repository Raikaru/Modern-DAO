//go:build lab

package main

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"time"

	"dao.local/vita/bridge/qapack"
)

const (
	vcPolicy      = "DAOQA1-VCUSB-POWER-1"
	vcUSBText     = "USB on, connected, starts at boot.\n"
	vcVersionText = "vitacompanion 1.13\n"
)

type vcDevice struct {
	bus        *usbBus
	station    []byte
	pub        ed25519.PublicKey
	platform   string
	cardConfig string
	// The last verified original title and signed candidates authorized for
	// this station. Never replace an unknown installed executable.
	known  map[string]bool
	proofs string
}

func (d *vcDevice) session(ctx context.Context, fn func(*vcWire) error) error {
	b := d.bus
	b.mu.Lock()
	defer b.mu.Unlock()
	if ctx.Err() != nil {
		return ctx.Err()
	}
	if b.port == nil {
		attempt, cancel := context.WithTimeout(ctx, 5*time.Second)
		p, err := b.open(attempt)
		cancel()
		if err != nil {
			return err
		}
		b.port = p
	}
	p := b.port
	stop := context.AfterFunc(ctx, func() { p.Close() })
	w := newVCWire(p)
	err := d.verify(w)
	if err == nil {
		err = fn(w)
	}
	if !stop() || err != nil {
		p.Close()
		b.port = nil
	}
	if ctx.Err() != nil {
		return ctx.Err()
	}
	return err
}

func (d *vcDevice) verify(w *vcWire) error {
	if _, err := w.request(vcPing, 0, 0, 0); err != nil {
		return err
	}
	version, err := w.action(vcVersion)
	if err != nil {
		return err
	}
	if version != vcVersionText {
		return errVCVersion
	}
	status, err := w.action(vcStatus)
	if err != nil {
		return err
	}
	if status != vcUSBText {
		return errVCVersion
	}
	label, err := w.read(vcStation)
	if err == errVCMissing {
		return errVCStation
	}
	if err != nil {
		return err
	}
	if len(d.station) < 32 || !bytes.Equal(label, d.station) {
		return errVCStation
	}
	return nil
}

func vcTitle(w *vcWire) error {
	meta, err := w.read(vcSFO)
	if err == errVCMissing {
		return noInstall
	}
	if err != nil {
		return err
	}
	if !qapack.MatchesTitle(meta) {
		return errVCBlocked
	}
	return nil
}

func vcFlags(w *vcWire) (deviceFlags, error) {
	// The QA executable performs the battery check at launch. Stock
	// VitaCompanion cannot report charger state or enumerate running titles.
	flags := checksPowerInApp
	if err := vcTitle(w); err == nil {
		n, err := w.stat(vcSelf)
		if err != nil {
			return 0, err
		}
		if n < 0 {
			n, err = w.stat(vcBackup)
			if err != nil {
				return 0, err
			}
		}
		if n >= 4096 && n <= int64(vcFiles[vcSelf].limit) {
			flags |= hasTitle
		}
	} else if err != noInstall {
		return 0, err
	}
	packs := true
	for f := vcForestMesh; f <= vcCityCollision; f++ {
		n, err := w.stat(f)
		if err != nil {
			return 0, err
		}
		if n < 16 {
			packs = false
			break
		}
	}
	if packs {
		flags |= hasPacks
	}
	n, err := w.stat(vcPaused)
	if err != nil {
		return 0, err
	}
	if n >= 0 {
		flags |= hasPaused
	}
	return flags, nil
}

func (d *vcDevice) check(ctx context.Context) (deviceFlags, error) {
	var f deviceFlags
	err := d.session(ctx, func(w *vcWire) error {
		var err error
		f, err = vcFlags(w)
		return err
	})
	return f, err
}

func vcReady(w *vcWire) error {
	flags, err := vcFlags(w)
	if err != nil {
		return err
	}
	return flags.ready()
}

func vcCompatible(j *qapack.Job) bool {
	return validJob(j) && bytes.Count(j.Self, []byte(vcPolicy)) == 1
}
func (d *vcDevice) approved(j *qapack.Job) bool {
	return vcCompatible(j) && qapack.VerifiedExecutable(j, d.pub)
}

// A later job might share its executable with its predecessor. The backup
// on the Vita can therefore survive many completed jobs and cache prunes.
// Keep only the signed identity (32 bytes of hex plus a 64-byte signature)
// on the PC. Recheck it against the entire file from USB before trusting it.
func (d *vcDevice) remember(j *qapack.Job) error {
	if !d.approved(j) {
		return rejected
	}
	hash := hexDigest(j.Self)
	if d.known[hash] {
		return nil
	}
	if d.proofs != "" {
		proof := append([]byte(j.Build), j.SelfSignature...)
		if os.MkdirAll(d.proofs, 0700) != nil || saveFile(filepath.Join(d.proofs, hash+".sig"), proof) != nil {
			return localDisk
		}
	}
	d.known[hash] = true
	return nil
}

func (d *vcDevice) trusted(data []byte) bool {
	hash := hexDigest(data)
	if d.known[hash] {
		return true
	}
	if d.proofs == "" {
		return false
	}
	const n = 32 + ed25519.SignatureSize
	proof, err := readSmall(filepath.Join(d.proofs, hash+".sig"), n)
	if err != nil || len(proof) != n {
		return false
	}
	j := qapack.Job{Build: string(proof[:32]), Self: data, SelfSignature: proof[32:]}
	return bytes.Count(data, []byte(vcPolicy)) == 1 && qapack.VerifiedExecutable(&j, d.pub)
}

func (d *vcDevice) knownFile(w *vcWire, f vcFile) ([]byte, error) {
	data, err := w.read(f)
	if err != nil {
		return nil, err
	}
	if !d.trusted(data) {
		return nil, errVCBlocked
	}
	return data, nil
}

func (d *vcDevice) ensure(ctx context.Context, j *qapack.Job) error {
	if err := d.remember(j); err != nil {
		return err
	}
	return d.session(ctx, func(w *vcWire) error {
		if err := vcReady(w); err != nil {
			return err
		}
		running, err := d.knownFile(w, vcSelf)
		if err == errVCMissing {
			// A previous swap may have stopped between renames.
			if _, err = d.knownFile(w, vcBackup); err != nil {
				return err
			}
			if err = w.move(vcBackup, vcSelf); err != nil {
				return err
			}
			running, err = d.knownFile(w, vcSelf)
		}
		if err != nil {
			return err
		}
		if bytes.Equal(running, j.Self) {
			return nil
		}
		// The upstream put command uses .part, then removes its destination.
		// Only use it for the scratch image. Read the full image back before
		// either rename and keep a working copy through every interruption.
		scratch, err := d.knownFile(w, vcCandidate)
		if err != nil && err != errVCMissing {
			return err
		}
		if !bytes.Equal(scratch, j.Self) {
			if err = w.put(vcCandidate, j.Self); err != nil {
				return err
			}
		}
		if err = vcReady(w); err != nil {
			return err
		}
		old, err := d.knownFile(w, vcSelf)
		if err != nil {
			return err
		}
		if !bytes.Equal(old, running) {
			return errVCBlocked
		}
		if _, err = d.knownFile(w, vcBackup); err == nil {
			if err = w.remove(vcBackup); err != nil {
				return err
			}
		} else if err != errVCMissing {
			return err
		}
		if err = w.move(vcSelf, vcBackup); err != nil {
			return err
		}
		if err = w.move(vcCandidate, vcSelf); err != nil {
			// Only an explicit operation refusal is a known failure. A lost
			// reply could mean the swap already happened. Recheck on reconnect.
			if err == errVCFile {
				if n, e := w.stat(vcSelf); e == nil && n < 0 {
					if e = w.move(vcBackup, vcSelf); e != nil {
						return e
					}
					return ioFailure
				}
			}
			return err
		}
		candidate, err := d.knownFile(w, vcSelf)
		if err != nil {
			return err
		}
		if !bytes.Equal(candidate, j.Self) {
			return errVCBlocked
		}
		return nil
	})
}

func vcCurrent(w *vcWire, id string) (bool, error) {
	raw, err := w.read(vcActive)
	if err == errVCMissing {
		return false, nil
	}
	if err != nil {
		return false, err
	}
	if !validID.Match(raw) {
		return false, errVCBlocked
	}
	return string(raw) == id, nil
}

func (d *vcDevice) play(ctx context.Context, t qaTask) error {
	if !d.approved(t.job) || !validID.MatchString(t.id) {
		return rejected
	}
	if _, _, ok := trailCommand(t.id, t.command); !ok {
		return rejected
	}
	line := []byte("DAOQA1 " + t.id + " " + t.job.Build + " " + t.command + "\n")
	if len(line) >= trialLineLimit {
		return rejected
	}
	return d.session(ctx, func(w *vcWire) error {
		if same, err := vcCurrent(w, t.id); err != nil || same {
			return err
		}
		if err := vcReady(w); err != nil {
			return err
		}
		code, err := d.knownFile(w, vcSelf)
		if err != nil {
			return err
		}
		if !bytes.Equal(code, t.job.Self) {
			return notStaged
		}
		if err = w.remove(vcDone); err != nil {
			return err
		}
		if t.command != "status" {
			if err = w.remove(vcStage); err != nil {
				return err
			}
		}
		if err = w.put(vcRequest, line); err != nil {
			return err
		}
		if err = w.put(vcActive, []byte(t.id)); err != nil {
			return err
		}
		// Never blindly repeat a launch with an ambiguous acknowledgment.
		res, err := w.action(vcLaunch)
		if err != nil {
			return err
		}
		switch res {
		case "Launched.\n", "Launched (close the open app to start it).\n":
			return nil
		default:
			if strings.HasPrefix(res, "Error:") {
				if err = w.remove(vcRequest); err != nil {
					return err
				}
				if err = w.remove(vcActive); err != nil {
					return err
				}
				return launchFailed
			}
			return errVCReply
		}
	})
}

func (d *vcDevice) collect(ctx context.Context, t qaTask) (qaObservation, error) {
	var o qaObservation
	if !validID.MatchString(t.id) || t.job == nil {
		return o, rejected
	}
	err := d.session(ctx, func(w *vcWire) error {
		if n, err := w.stat(vcPaused); err != nil {
			return err
		} else if n >= 0 {
			return ownerPaused
		}
		if same, err := vcCurrent(w, t.id); err != nil {
			return err
		} else if !same {
			return unknownRun
		}
		done, err := w.read(vcDone)
		if err == errVCMissing {
			// The upstream protocol has no app-running query. A claimed test
			// without a result gets the full run budget. An unclaimed request
			// gets only the launch grace period.
			pending, e := w.stat(vcRequest)
			if e != nil {
				return e
			}
			o.running = pending < 0
			stage, e := w.read(vcStage)
			if e == nil {
				if len(stage) != 5 || stage[0] != 'T' || stage[1] != 1 || stage[2] > 10 || stage[3] > 2 || stage[4] > 100 {
					return badPacket
				}
				copy(o.stage[:], stage)
			} else if e != errVCMissing {
				return e
			}
			return nil
		}
		if err != nil {
			return err
		}
		prefix := "DAOQA1 " + t.id + " " + t.job.Build + " " + d.platform + " "
		if !bytes.HasPrefix(done, []byte(prefix)) || !bytes.HasSuffix(done, []byte("\n")) {
			return badPacket
		}
		maxSize := maxResponse
		if p, _, _ := strings.Cut(t.command, " "); trailImage(p) {
			maxSize = maxImage
		}
		size, ok := decimal(string(done[len(prefix):len(done)-1]), 1, maxSize)
		if !ok {
			return badPacket
		}
		payload, err := w.read(vcResult)
		if err != nil {
			return err
		}
		if len(payload) != size {
			return badPacket
		}
		o.data = payload
		return nil
	})
	return o, err
}

func (d *vcDevice) cancelRun(ctx context.Context, id string) error {
	if !validID.MatchString(id) {
		return rejected
	}
	return d.session(ctx, func(w *vcWire) error {
		if same, err := vcCurrent(w, id); err != nil {
			return err
		} else if !same {
			return unknownRun
		}
		if err := vcTitle(w); err != nil {
			return err
		}
		done, err := w.stat(vcDone)
		if err != nil {
			return err
		}
		paused, err := w.stat(vcPaused)
		if err != nil {
			return err
		}
		if done < 0 && paused < 0 {
			if _, err := w.action(vcQuit); err != nil {
				return err
			}
		}
		if err := w.remove(vcRequest); err != nil {
			return err
		}
		return w.remove(vcActive)
	})
}
func (d *vcDevice) unpause(ctx context.Context) error {
	return d.session(ctx, func(w *vcWire) error { return w.remove(vcPaused) })
}
func vcMessage(err error) string {
	switch err {
	case errVCReply, errVCVersion, errVCStation, errVCFile, errVCBlocked:
		return err.Error()
	case ownerPaused:
		return "Paused by the Vita. Check for Circle or a battery below 50%. Charge before resuming."
	case errUSBAbsent, errUSBMultiple, errUSBBusy, errUSBDriver, errUSBLost:
		return err.Error() + " Retrying automatically."
	case noInstall, noPacks, holdTests, badLabState, localDisk, syncOffline, pendingReport:
		return err.Error()
	}
	var code responseCode
	if errors.As(err, &code) {
		return code.Error()
	}
	return "Waiting for the official VitaCompanion USB reply. Retrying automatically."
}
