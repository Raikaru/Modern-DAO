//go:build lab

package main

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"os"
	"testing"
	"time"

	"golang.org/x/sys/windows"
)

func TestUSBPortConfiguration(t *testing.T) {
	const lines = windows.DTR_CONTROL_ENABLE | windows.RTS_CONTROL_ENABLE
	dcb := binaryVitaCOM(windows.DCB{BaudRate: 9600, Flags: 0x3fff&^0x3030 | lines, ByteSize: 7, Parity: windows.EVENPARITY})
	if dcb.BaudRate != 9600 || dcb.Flags != 1|lines || dcb.XonChar == dcb.XoffChar ||
		dcb.ByteSize != 8 || dcb.Parity != windows.NOPARITY || dcb.StopBits != windows.ONESTOPBIT {
		t.Fatal("port does not preserve raw binary data or existing line settings")
	}
	if d := binaryVitaCOM(windows.DCB{Flags: windows.DTR_CONTROL_HANDSHAKE | windows.RTS_CONTROL_HANDSHAKE}); d.Flags != 1 {
		t.Fatal("hardware flow control still enabled")
	}
	if usbOpenError(windows.ERROR_ACCESS_DENIED) != errUSBBusy || usbOpenError(windows.ERROR_FILE_NOT_FOUND) != errUSBAbsent ||
		usbOpenError(windows.ERROR_INVALID_DATA) != errUSBDriver {
		t.Fatal("wrong open error mapping")
	}
}

// Drive the real overlapped transfer and cancellation code on a local byte
// pipe. This test never enumerates devices, opens COM ports or needs a Vita.
func testUSBPipe(t *testing.T) (*usbHandle, windows.Handle) {
	t.Helper()
	path := windows.StringToUTF16Ptr(fmt.Sprintf(`\\.\pipe\dao-lab-test-%d-%d`, os.Getpid(), time.Now().UnixNano()))
	server, err := windows.CreateNamedPipe(path, windows.PIPE_ACCESS_DUPLEX|windows.FILE_FLAG_FIRST_PIPE_INSTANCE,
		windows.PIPE_TYPE_BYTE|windows.PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { windows.CloseHandle(server) })
	client, err := windows.CreateFile(path, windows.GENERIC_READ|windows.GENERIC_WRITE, 0, nil, windows.OPEN_EXISTING, windows.FILE_FLAG_OVERLAPPED, 0)
	if err != nil {
		t.Fatal(err)
	}
	port, err := newUSBHandle(client)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { port.Close() })
	if err := windows.ConnectNamedPipe(server, nil); err != nil && err != windows.ERROR_PIPE_CONNECTED {
		t.Fatal(err)
	}
	return port.(*usbHandle), server
}

func TestUSBPortWindowsIO(t *testing.T) {
	p, server := testUSBPipe(t)
	if err := p.SetDeadline(time.Now().Add(2 * time.Second)); err != nil {
		t.Fatal(err)
	}
	block := bytes.Repeat([]byte{0x00, 0x11, 0x13, 0x80, 0xff, 0, 1, 2}, 64)
	if n, err := p.Write(block); err != nil || n != len(block) {
		t.Fatalf("client write %d, %v", n, err)
	}
	var n uint32
	got := make([]byte, 512)
	if err := windows.ReadFile(server, got, &n, nil); err != nil || n != 512 || !bytes.Equal(got, block) {
		t.Fatalf("server read %d, %v", n, err)
	}
	if err := windows.WriteFile(server, block[:19], &n, nil); err != nil {
		t.Fatal(err)
	}
	clear(got)
	if n, err := p.Read(got); err != nil || n != 19 || !bytes.Equal(got[:19], block[:19]) {
		t.Fatalf("partial read %d, %v", n, err)
	}
	if err := p.SetDeadline(time.Now().Add(50 * time.Millisecond)); err != nil {
		t.Fatal(err)
	}
	if n, err := p.Read(got); n != 0 || !errors.Is(err, os.ErrDeadlineExceeded) {
		t.Fatalf("deadline %d, %v", n, err)
	}
	if err := p.SetDeadline(time.Time{}); err != nil {
		t.Fatal(err)
	}
	if err := windows.WriteFile(server, block, &n, nil); err != nil {
		t.Fatal(err)
	}
	if _, err := io.ReadFull(p, got); err != nil || !bytes.Equal(got, block) {
		t.Fatalf("reuse after deadline: %v", err)
	}
}

func TestUSBPortWindowsCancel(t *testing.T) {
	p, _ := testUSBPipe(t)
	done := make(chan error, 2)
	go func() { _, err := p.Read(make([]byte, 512)); done <- err }()
	go func() { _, err := p.Write(make([]byte, 1<<20)); done <- err }()
	end := time.Now().Add(3 * time.Second)
	for {
		p.mu.Lock()
		blocked := p.r.pending && p.w.pending
		p.mu.Unlock()
		if blocked {
			break
		}
		if time.Now().After(end) {
			t.Fatal("expected pending read and write")
		}
		time.Sleep(time.Millisecond)
	}
	if err := p.Close(); err != nil {
		t.Fatal(err)
	}
	for range 2 {
		if err := <-done; !errors.Is(err, os.ErrClosed) {
			t.Fatalf("Close did not interrupt transfer: %v", err)
		}
	}
	if err := p.SetDeadline(time.Time{}); !errors.Is(err, os.ErrClosed) {
		t.Fatal("closed handle accepted a deadline")
	}
}
