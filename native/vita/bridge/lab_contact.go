//go:build lab

package main

import (
	"context"
	"errors"
)

// A running poller is not evidence of a working device link. Only an
// complete response (including a refusal to launch) counts. Stock USB
// relies on the owner's cable and card label, without cryptographic pairing.
func (m *labMachine) observe(err error) error {
	if m.contact != nil && !errors.Is(err, context.Canceled) {
		var code responseCode
		m.contact(err == nil || errors.As(err, &code))
	}
	return err
}

func (m *labMachine) check(ctx context.Context) (deviceFlags, error) {
	flags, err := m.dev.check(ctx)
	return flags, m.observe(err)
}

func (m *labMachine) message(err error) string {
	if err == contentInvalid || err == contentPending || err == contentConflict {
		return err.Error()
	}
	if _, stock := m.dev.(*vcDevice); stock {
		return vcMessage(err)
	}
	if m.usb {
		switch err {
		case errUSBAbsent, errUSBMultiple, errUSBBusy, errUSBDriver, errUSBFrame, errUSBLost:
			return err.Error() + " Retrying automatically."
		case powerRequired:
			return "Tests paused for power. Use external power or charge the Vita to at least 50%. A USB cable alone may not charge it."
		case badPair, badPacket:
			return "The USB reply could not be verified. Keep the existing pairing. Retrying automatically."
		case context.DeadlineExceeded:
			return "The USB connection timed out. Retrying automatically."
		}
	}
	return labMessage(err)
}

// Before the first verified reply, record at most one observation per
// failure category per transport. No raw errors, addresses or device names.
// These historical notes never mark a stage, connection or test as passed.
func (m *labMachine) reportWaiting(s *labState, err error) error {
	transport := "wifi"
	category := string(classifyLink(err))
	if m.usb {
		if s.USBLinked {
			return nil
		}
		transport = "usb"
		switch err {
		case errUSBAbsent:
			category = "device"
		case errUSBDriver:
			category = "driver"
		case errUSBMultiple:
			category = "multiple"
		case errUSBBusy:
			category = "busy"
		case errUSBFrame:
			category = "framing"
		case errUSBLost:
			category = "lost"
		case errVCVersion:
			category = "version"
		case errVCStation:
			category = "card"
		case errVCBlocked:
			category = "title"
		case errVCFile:
			category = "files"
		case errVCReply:
			category = "framing"
		}
		if _, stock := m.dev.(*vcDevice); stock {
			transport = "vcusb"
		}
	} else if s.Linked {
		return nil
	}
	tag := transport + "-waiting-" + category
	if s.Waiting[tag] {
		return nil
	}
	if s.Waiting == nil {
		s.Waiting = make(map[string]bool)
	}
	note := map[string]string{"platform": m.platform, "transport": transport, "step": "waiting", "reason": category}
	if d, stock := m.dev.(*vcDevice); stock && validCardConfig(d.cardConfig) {
		note["card_config"] = d.cardConfig
	}
	if err := m.jsonReport(s.Baseline, tag, note); err != nil {
		return err
	}
	s.Waiting[tag] = true
	return m.save(s)
}
