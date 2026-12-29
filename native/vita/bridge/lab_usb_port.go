//go:build lab

package main

import (
	"context"
	"io"
	"os"
	"strings"
)

// USB device instance IDs are bus\hardware\instance. Match whole hardware
// fields, including the standard revision and composite interface qualifiers.
// Never match text in a friendly name or in the device's serial number.
func vitaUSBInstance(id string) bool {
	bus, rest, ok := strings.Cut(id, `\`)
	if !ok || !strings.EqualFold(bus, "USB") {
		return false
	}
	hardware, instance, ok := strings.Cut(rest, `\`)
	if !ok || instance == "" || strings.ContainsAny(instance, "\\\x00") {
		return false
	}
	fields := strings.Split(strings.ToUpper(hardware), "&")
	if len(fields) < 2 || fields[0] != "VID_054C" || fields[1] != "PID_1338" {
		return false
	}
	var rev, mi bool
	for _, field := range fields[2:] {
		switch {
		case !rev && strings.HasPrefix(field, "REV_") && len(field) == 8:
			rev = true
			field = field[4:]
		case !mi && strings.HasPrefix(field, "MI_") && len(field) == 5:
			mi = true
			field = field[3:]
		default:
			return false
		}
		for _, c := range field {
			if !(c >= '0' && c <= '9' || c >= 'A' && c <= 'F') {
				return false
			}
		}
	}
	return true
}

// A composite device can expose the USB parent and a child serial function.
// Count only present COM interfaces. A matching node with no COM interface
// helps distinguish a driver problem from an unplugged Vita.
func chooseVitaPort(ids []string, interfaces func(string) ([]string, error)) (string, error) {
	var path string
	missing := errUSBAbsent
	for _, id := range ids {
		if !vitaUSBInstance(id) {
			continue
		}
		missing = errUSBDriver
		paths, err := interfaces(id)
		if err != nil {
			return "", err
		}
		for _, candidate := range paths {
			if candidate == "" {
				return "", errUSBDriver
			}
			if path != "" {
				return "", errUSBMultiple
			}
			path = candidate
		}
	}
	if path == "" {
		return "", missing
	}
	return path, nil
}

// SetupAPI and CreateFile have no context parameter. The unbuffered handoff
// gives the worker responsibility for closing a late handle after cancellation.
// Once handed off, the caller can keep the port across request contexts.
func awaitUSBOpen(ctx context.Context, open func(context.Context) (usbPort, error)) (usbPort, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	type result struct {
		port usbPort
		err  error
	}
	ready := make(chan result)
	go func() {
		port, err := open(ctx)
		select {
		case ready <- result{port, err}:
		case <-ctx.Done():
			if port != nil {
				port.Close()
			}
		}
	}()
	select {
	case <-ctx.Done():
		return nil, ctx.Err()
	case r := <-ready:
		if err := ctx.Err(); err != nil {
			if r.port != nil {
				r.port.Close()
			}
			return nil, err
		}
		return r.port, r.err
	}
}

// A zero-byte completion of a timed serial read is an idle poll.
// Packet assembly belongs to the caller, so return partial reads immediately.
func readUSBPart(b []byte, read func([]byte) (int, error), wait func() bool) (int, error) {
	for len(b) > 0 {
		n, err := read(b)
		if n != 0 || err != nil {
			return n, err
		}
		if !wait() {
			return 0, os.ErrDeadlineExceeded
		}
	}
	return 0, nil
}

// Do not resend bytes accepted by a short write or spin on a stalled driver.
func writeUSBParts(b []byte, write func([]byte) (int, error)) (int, error) {
	written := 0
	for written < len(b) {
		n, err := write(b[written:])
		if n < 0 || n > len(b)-written {
			return written, io.ErrShortWrite
		}
		written += n
		if err != nil {
			return written, err
		}
		if n == 0 {
			return written, os.ErrDeadlineExceeded
		}
	}
	return written, nil
}
