//go:build lab

package main

import (
	"bytes"
	"context"
	"errors"
	"io"
	"os"
	"testing"
	"time"
)

func TestUSBPortSelector(t *testing.T) {
	const parent = `USB\VID_054C&PID_1338\device`
	const child = `usb\vid_054c&pid_1338&mi_00\function`
	const other = `USB\VID_054C&PID_1338&REV_0100\other`
	unrelated := []string{
		`USB\VID_054C&PID_13380\device`, `USB\VID_054C&PID_1337\device`,
		`USB\VID_154C&PID_1338\device`, `BTHENUM\VID_054C&PID_1338\device`,
		`USB\VID_0000&PID_0000\VID_054C&PID_1338`, `USB\VID_054C&PID_1338`,
		`USB\VID_054C&PID_1338&MI_FG\child`, `USB\VID_054C&PID_1338&REV_12345\other`,
		`USB\VID_054C&PID_1338&PID_1234\child`, `USB\VID_054C&PID_1338\a\b`,
	}
	devices := map[string][]string{parent: nil, child: {"first"}, other: {"second"}}
	lookup := func(id string) ([]string, error) {
		paths, ok := devices[id]
		if !ok {
			t.Fatalf("inspected unrelated device %q", id)
		}
		return paths, nil
	}
	check := func(ids []string, want string, wantErr error) {
		t.Helper()
		got, err := chooseVitaPort(ids, lookup)
		if got != want || !errors.Is(err, wantErr) {
			t.Fatalf("got %q, %v; want %q, %v", got, err, want, wantErr)
		}
	}
	check(unrelated, "", errUSBAbsent)
	check([]string{parent}, "", errUSBDriver)
	check(append(unrelated, parent, child), "first", nil)
	check([]string{child, other}, "", errUSBMultiple)
	devices[child] = []string{"first", "second"}
	check([]string{child}, "", errUSBMultiple)
	devices[child] = []string{"renumbered"}
	check([]string{child}, "renumbered", nil)
}

type usbPortStub struct{ closed chan struct{} }

func (s *usbPortStub) SetDeadline(time.Time) error { return nil }
func (s *usbPortStub) Read([]byte) (int, error)    { return 0, io.EOF }
func (s *usbPortStub) Write(b []byte) (int, error) { return len(b), nil }
func (s *usbPortStub) Close() error                { close(s.closed); return nil }

func TestUSBPortOpenCancellation(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	late := &usbPortStub{make(chan struct{})}
	started, release, done := make(chan struct{}), make(chan struct{}), make(chan error, 1)
	go func() {
		_, err := awaitUSBOpen(ctx, func(context.Context) (usbPort, error) {
			close(started)
			<-release
			return late, nil
		})
		done <- err
	}()
	<-started
	cancel()
	if _, err := awaitUSBOpen(ctx, func(context.Context) (usbPort, error) {
		t.Error("pre-canceled open performed discovery")
		return nil, errUSBAbsent
	}); !errors.Is(err, context.Canceled) {
		t.Fatal("pre-canceled open returned the wrong error")
	}
	select {
	case err := <-done:
		if !errors.Is(err, context.Canceled) {
			t.Fatalf("open returned %v", err)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("cancellation waited on blocked open")
	}
	close(release)
	select {
	case <-late.closed:
	case <-time.After(2 * time.Second):
		t.Fatal("leaked a late port")
	}

	ctx, cancel = context.WithCancel(context.Background())
	live := &usbPortStub{make(chan struct{})}
	got, err := awaitUSBOpen(ctx, func(context.Context) (usbPort, error) { return live, nil })
	cancel()
	if err != nil || got != live {
		t.Fatal("successful port was not handed off")
	}
	select {
	case <-live.closed:
		t.Fatal("port lifetime tied to initial request")
	default:
		got.Close()
	}
}

func TestUSBPortPartialTransfers(t *testing.T) {
	packet := bytes.Repeat([]byte{0, 0x11, 0x13, 0xff}, 128)
	var wire bytes.Buffer
	n, err := writeUSBParts(packet, func(b []byte) (int, error) {
		return wire.Write(b[:min(len(b), 17)])
	})
	if err != nil || n != 512 || !bytes.Equal(wire.Bytes(), packet) {
		t.Fatal("short writes corrupted packet")
	}
	n, err = writeUSBParts(packet, func([]byte) (int, error) { return 7, io.ErrClosedPipe })
	if n != 7 || !errors.Is(err, io.ErrClosedPipe) {
		t.Fatal("lost partial write count")
	}
	n, err = writeUSBParts(packet, func([]byte) (int, error) { return 0, nil })
	if n != 0 || !errors.Is(err, os.ErrDeadlineExceeded) {
		t.Fatal("unbounded stalled write")
	}

	polls := 0
	buf := make([]byte, 512)
	n, err = readUSBPart(buf, func(b []byte) (int, error) {
		polls++
		if polls == 1 {
			return 0, nil
		}
		return wire.Read(b[:21])
	}, func() bool { return true })
	if err != nil || n != 21 || polls != 2 || !bytes.Equal(buf[:21], packet[:21]) {
		t.Fatal("lost partial read following idle poll")
	}
	n, err = readUSBPart(buf, func([]byte) (int, error) { return 0, nil }, func() bool { return false })
	if n != 0 || !errors.Is(err, os.ErrDeadlineExceeded) {
		t.Fatal("idle poll produced EOF or no progress")
	}
}
