//go:build lab

package main

import (
	"bytes"
	"context"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"strings"
	"time"

	"dao.local/vita/bridge/qapack"
)

const (
	idlePoll    = 12 * time.Second
	activePoll  = 2 * time.Second
	launchGrace = 45 * time.Second
	runBudget   = 6 * time.Minute
)

var holdTests = errors.New("Tests stopped after a startup or recovery failure. See the summary. Choose Pause then Resume to retry locally.")

type jobReceipt struct {
	Job      string `json:"job"`
	Build    string `json:"build"`
	ID       string `json:"receipt"`
	Platform string `json:"platform"`
	SHA256   string `json:"self_sha256"`
	Tests    int    `json:"tests"`
	Accepted int64  `json:"accepted_utc"`
}

type runRecord struct {
	ID       string `json:"run"`
	Build    string `json:"build"`
	Preset   string `json:"preset"`
	Result   string `json:"result"`
	File     string `json:"file,omitempty"`
	Hash     string `json:"sha256,omitempty"`
	Stage    []int  `json:"last_checkpoint,omitempty"`
	Started  int64  `json:"started_utc,omitempty"`
	Finished int64  `json:"finished_utc"`
}

type jobReport struct {
	jobReceipt
	Result   string      `json:"result"`
	Runs     []runRecord `json:"runs"`
	Rollback *runRecord  `json:"rollback,omitempty"`
	Finished int64       `json:"finished_utc"`
}

type flight struct {
	Report   jobReport
	Row      int
	Recovery bool
	Started  int64
	Retried  bool
	Stage    [5]byte
	Abort    string
}

func (m *labMachine) begin(s *labState, j *qapack.Job) error {
	receipt := jobReceipt{Job: j.ID, Build: j.Build, ID: j.ID, Platform: m.platform,
		SHA256: hexDigest(j.Self), Tests: len(j.Commands), Accepted: m.now().Unix()}
	// Only local troubleshooting can repeat a failed initial installation.
	// Give that attempt a fresh receipt so previous evidence stays immutable.
	if !s.Ready && s.Completed[j.ID] != "" {
		var nonce [16]byte
		rand.Read(nonce[:])
		receipt.ID = hex.EncodeToString(nonce[:])
	}
	s.Current = &flight{Report: jobReport{jobReceipt: receipt}}
	if err := m.save(s); err != nil {
		return err
	}
	return m.jsonReport(receipt.ID, "accepted", receipt)
}

func (m *labMachine) task(s *labState) (qaTask, error) {
	f := s.Current
	if f.Recovery {
		j, err := m.cached(s.Good)
		return qaTask{job: j, id: f.Report.ID, command: "status"}, err
	}
	j, err := m.cached(f.Report.Job)
	if err != nil || f.Row >= len(j.Commands) || j.Build != f.Report.Build || !validID.MatchString(f.Report.ID) {
		return qaTask{}, badLabState
	}
	source := *j
	source.ID = f.Report.ID
	return qaTask{job: j, id: source.RunID(f.Row), command: j.Commands[f.Row]}, nil
}

func (m *labMachine) finish(s *labState, t qaTask, outcome string, payload []byte) error {
	f := s.Current
	r := &f.Report
	when := m.now().Unix()
	preset, _, _ := strings.Cut(t.command, " ")
	run := runRecord{ID: t.id, Build: t.job.Build, Preset: preset, Result: outcome, Started: f.Started, Finished: when}
	if f.Stage[0] == 'T' {
		run.Stage = []int{int(f.Stage[2]), int(f.Stage[3]), int(f.Stage[4])}
	}
	if len(payload) != 0 {
		name := strings.TrimPrefix(resultName(t.id, preset), "area-")
		if outcome == "app-error" {
			name = "result-" + t.id + "-" + preset + ".txt"
		}
		run.File = "qa-" + name
		run.Hash = hexDigest(payload)
		if err := m.out(run.File, payload); err != nil {
			return err
		}
	}
	f.Started = 0
	f.Retried = false
	f.Stage = [5]byte{}
	f.Abort = ""
	if f.Recovery {
		r.Rollback = &run
		s.Hold = outcome != "pass"
		if s.Hold {
			s.Last = "Recovery failed. Testing paused."
		} else {
			s.Last = "Previous build restored and checked."
		}
	} else {
		r.Runs = append(r.Runs, run)
		if outcome == "pass" {
			f.Row++
			if f.Row < len(t.job.Commands) {
				return m.save(s)
			}
			s.Ready = true
			s.Good = r.Job
			s.Last = fmt.Sprintf("Passed %d tests on build %.8s.", len(r.Runs), r.Build)
			r.Result = "pass"
		} else {
			r.Result = outcome
			if s.Ready {
				// Do not admit more work until the last passing build
				// has been restored and actually answered a new status run.
				f.Recovery = true
				return m.save(s)
			}
			s.Last = "The installation check failed."
			s.Hold = true
		}
	}
	r.Finished = when
	if err := m.jsonReport(r.ID, "summary", r); err != nil {
		return err
	}
	s.Completed[r.Job] = r.Result
	s.Current = nil
	if err := m.save(s); err != nil {
		return err
	}
	m.prune(s)
	return nil
}

func (m *labMachine) record(s *labState, t qaTask, raw []byte) error {
	out, failed, err := areaResponse(raw, t.id, t.command, m.platform)
	if err != nil {
		return m.finish(s, t, "invalid-response", nil)
	}
	outcome := "pass"
	preset, _, _ := strings.Cut(t.command, " ")
	if failed {
		outcome = "app-error"
	} else if !trailImage(preset) && bytes.Contains(out, []byte(",FAIL\n")) {
		outcome = "check-failed"
	}
	return m.finish(s, t, outcome, out)
}

func (m *labMachine) abort(ctx context.Context, s *labState, t qaTask, reason string) error {
	s.Current.Abort = reason
	if err := m.save(s); err != nil {
		return err
	}
	// The module only allows cancellation of the exact recorded run.
	if err := m.observe(m.dev.cancelRun(ctx, t.id)); err != nil && err != rejected && err != unknownRun {
		return err
	}
	return m.finish(s, t, reason, nil)
}

func (m *labMachine) poll(ctx context.Context, s *labState, t qaTask) error {
	f := s.Current
	if f.Abort != "" {
		return m.abort(ctx, s, t, f.Abort)
	}
	o, err := m.dev.collect(ctx, t)
	m.observe(err)
	elapsed := m.now().Sub(time.Unix(f.Started, 0))
	switch err {
	case unknownRun:
		// A lost acknowledgment can mean the request never arrived.
		// If the device has no record at all, reissue the SAME ID within
		// the grace period. Existing IDs are idempotent on the device.
		if elapsed >= launchGrace || f.Retried {
			return m.finish(s, t, "launch-lost", nil)
		}
		f.Retried = true
		f.Started = 0
		return m.save(s)
	case badPacket, ioFailure, rejected:
		return m.abort(ctx, s, t, "invalid-receipt")
	case nil:
	default:
		// A busy shell may suspend the companion. Keep the flight record
		// until authenticated contact resumes, even past the deadline.
		return err
	}
	if len(o.data) > 0 {
		return m.record(s, t, o.data)
	}
	if o.stage != [5]byte{} && o.stage != f.Stage {
		f.Stage = o.stage
		if err := m.save(s); err != nil {
			return err
		}
	}
	if elapsed >= runBudget {
		return m.abort(ctx, s, t, "timeout")
	}
	if elapsed >= launchGrace && !o.running {
		return m.abort(ctx, s, t, "interrupted")
	}
	return nil
}

func (m *labMachine) launch(ctx context.Context, s *labState, t qaTask) error {
	f := s.Current
	if !f.Recovery && t.job.ID != m.factory.ID && (m.probe == nil || t.job.ID != m.probe.ID) {
		if now := m.now().Unix(); now < t.job.Issued || now >= t.job.Expires {
			return m.finish(s, t, "expired", nil)
		}
	}
	flags, err := m.check(ctx)
	if err != nil {
		return err
	}
	if err = flags.ready(); err != nil {
		return err
	}
	if err = m.observe(m.dev.ensure(ctx, t.job)); err != nil {
		if err == rejected || err == ioFailure {
			return m.finish(s, t, "deployment-failed", nil)
		}
		return err
	}
	if ctx.Err() != nil {
		return ctx.Err()
	}
	f.Started = m.now().Unix()
	if err = m.save(s); err != nil {
		return err
	}
	err = m.observe(m.dev.play(ctx, t))
	switch err {
	case powerRequired, ownerPaused, occupied, noInstall, noPacks, notStaged:
		f.Started = 0
		if saveErr := m.save(s); saveErr != nil {
			return saveErr
		}
	case launchFailed, ioFailure, rejected:
		return m.finish(s, t, "start-failed", nil)
	}
	return err
}

// Perform one durable transition. Once a job is admitted its network drive
// may disappear without losing the build, results, or rollback capability.
func (m *labMachine) step(ctx context.Context) (time.Duration, error) {
	s, err := m.load()
	if err != nil {
		return idlePoll, err
	}
	if s.Hold {
		return idlePoll, holdTests
	}
	if s.Current == nil {
		// These two one-time receipts distinguish a completed VitaShell
		// transfer from a running module. Never disclose network settings.
		if !s.Staged {
			if err = m.jsonReport(s.Baseline, "staged", map[string]string{"platform": m.platform, "build": m.factory.Build, "step": "staged"}); err != nil {
				return idlePoll, err
			}
			s.Staged = true
			if err = m.save(s); err != nil {
				return idlePoll, err
			}
		}
		if m.usb && !s.USBStaged {
			if err = m.jsonReport(s.Baseline, "usb-staged", map[string]string{"platform": m.platform, "step": "staged", "transport": "usb"}); err != nil {
				return idlePoll, err
			}
			s.USBStaged = true
			if err = m.save(s); err != nil {
				return idlePoll, err
			}
		}
		if m.usb && m.areaChecked && !s.USBAreaChecked {
			if err = m.jsonReport(s.Baseline, "usb-area-checked", map[string]string{"platform": m.platform, "step": "area-checked", "transport": "usb"}); err != nil {
				return idlePoll, err
			}
			s.USBAreaChecked = true
			if err = m.save(s); err != nil {
				return idlePoll, err
			}
		}
		flags, err := m.check(ctx)
		if err != nil {
			if ctx.Err() == nil {
				if saveErr := m.reportWaiting(s, err); saveErr != nil {
					return idlePoll, saveErr
				}
			}
			return idlePoll, err
		}
		if _, stock := m.dev.(*vcDevice); stock && !s.Linked {
			// The upstream link is plaintext. Record the actual checks,
			// without manufacturing charger or authenticated-link evidence.
			report := map[string]any{"platform": m.platform, "step": "linked", "transport": "vcusb",
				"version": "1.13", "power_policy": "qa-app", "title": flags&hasTitle != 0,
				"area_files": flags&hasPacks != 0, "station": true}
			if err = m.jsonReport(s.Baseline, "linked", report); err != nil {
				return idlePoll, err
			}
			s.Linked, s.USBLinked = true, true
			if err = m.save(s); err != nil {
				return idlePoll, err
			}
		}
		if m.usb && !s.USBLinked {
			if err = m.jsonReport(s.Baseline, "usb-linked", map[string]any{"platform": m.platform, "step": "linked", "transport": "usb", "external_power": flags&hasPower != 0, "battery_reserve": flags&hasUSBReserve != 0, "title": flags&hasTitle != 0, "area_files": flags&hasPacks != 0}); err != nil {
				return idlePoll, err
			}
			s.USBLinked = true
			if err = m.save(s); err != nil {
				return idlePoll, err
			}
		}
		if !s.Linked {
			report := map[string]any{"platform": m.platform, "step": "linked", "external_power": flags&hasPower != 0, "title": flags&hasTitle != 0, "area_files": flags&hasPacks != 0}
			if m.usb {
				report["transport"] = "usb"
				report["battery_reserve"] = flags&hasUSBReserve != 0
			}
			if err = m.jsonReport(s.Baseline, "linked", report); err != nil {
				return idlePoll, err
			}
			s.Linked = true
			if err = m.save(s); err != nil {
				return idlePoll, err
			}
		}
		if err = flags.ready(); err != nil {
			return idlePoll, err
		}
		job, err := m.nextJob(ctx, s)
		if err != nil {
			return idlePoll, err
		}
		if job == nil {
			if staged, err := m.nextContent(ctx, s); staged || err != nil {
				return idlePoll, err
			}
			m.progress(strings.TrimSpace(s.Last + " Ready for signed DAO Trail tests."))
			return idlePoll, nil
		}
		if ctx.Err() != nil {
			return idlePoll, ctx.Err()
		}
		return 0, m.begin(s, job)
	}
	f := s.Current
	t, err := m.task(s)
	if err != nil {
		return idlePoll, err
	}
	preset, _, _ := strings.Cut(t.command, " ")
	status := fmt.Sprintf("Build %.8s   •   Test %d of %d   •   %s", t.job.Build, f.Row+1, len(t.job.Commands), preset)
	if f.Recovery {
		status = fmt.Sprintf("Restoring build %.8s and checking startup.", t.job.Build)
	}
	if f.Stage[0] == 'T' {
		status += fmt.Sprintf("   %d%%", f.Stage[4])
	}
	m.progress(status)
	if ctx.Err() != nil {
		return activePoll, ctx.Err()
	}
	if f.Started != 0 {
		return activePoll, m.poll(ctx, s, t)
	}
	return activePoll, m.launch(ctx, s, t)
}

// Only the local UI can clear Circle or the recovery stop. A stopped job
// stays failed. A fresh startup check must pass before the queue reopens.
func (m *labMachine) resume(ctx context.Context) error {
	s, err := m.load()
	if err != nil {
		return err
	}
	flags, err := m.check(ctx)
	if err != nil {
		return err
	}
	if flags&hasPaused != 0 {
		if s.Current != nil && s.Current.Started != 0 {
			s.Current.Abort = "owner-stop"
			if err = m.save(s); err != nil {
				return err
			}
		}
		if err = m.observe(m.dev.unpause(ctx)); err != nil {
			return err
		}
	}
	if s.Hold {
		s.Hold = false
		s.Ready = false
		s.Good = m.factory.ID
		return m.save(s)
	}
	return nil
}

func labMessage(err error) string {
	var code responseCode
	if errors.As(err, &code) {
		return code.Error()
	}
	switch err {
	case badLabState, localDisk, holdTests, syncOffline, pendingReport:
		return err.Error()
	default:
		return classifyLink(err).message() + " Retrying automatically."
	}
}

func (m *labMachine) run(ctx context.Context) {
	for ctx.Err() == nil {
		delay, err := m.step(ctx)
		if ctx.Err() != nil {
			return
		}
		if syncErr := m.flush(ctx); syncErr != nil && err == nil {
			err = syncErr
		}
		if err != nil {
			m.progress(m.message(err))
			if delay <= 0 {
				delay = activePoll
			}
			if err == ownerPaused || err == holdTests || err == badLabState {
				delay = idlePoll
			}
		}
		select {
		case <-ctx.Done():
			return
		case <-time.After(delay):
		}
	}
}
