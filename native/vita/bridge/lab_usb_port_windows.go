//go:build lab

package main

import (
	"context"
	"os"
	"runtime"
	"sync"
	"time"
	"unsafe"

	"golang.org/x/sys/windows"
)

// GUID_DEVINTERFACE_COMPORT (ntddser.h). Opening the active interface path
// directly avoids aliases such as COM17 being reassigned between enumeration
// and CreateFile. Obtain a fresh path on every reconnect.
var usbCOMClass = windows.GUID{
	Data1: 0x86e0d1e0, Data2: 0x8089, Data3: 0x11d0,
	Data4: [8]byte{0x9c, 0xe4, 0x08, 0x00, 0x3e, 0x30, 0x1f, 0x73},
}

func presentVitaCOM(ctx context.Context) (string, error) {
	devices, err := windows.SetupDiGetClassDevsEx(nil, "USB", 0, windows.DIGCF_PRESENT|windows.DIGCF_ALLCLASSES, 0, "")
	if err != nil {
		return "", errUSBDriver
	}
	defer devices.Close()
	var ids []string
	for i := 0; ; i++ {
		if err := ctx.Err(); err != nil {
			return "", err
		}
		device, err := devices.EnumDeviceInfo(i)
		if err == windows.ERROR_NO_MORE_ITEMS {
			break
		}
		if err != nil {
			return "", errUSBDriver
		}
		id, err := devices.DeviceInstanceID(device)
		if err != nil {
			return "", errUSBDriver
		}
		ids = append(ids, id)
	}
	return chooseVitaPort(ids, func(id string) ([]string, error) {
		paths, err := windows.CM_Get_Device_Interface_List(id, &usbCOMClass, windows.CM_GET_DEVICE_INTERFACE_LIST_PRESENT)
		if err == windows.ERROR_NO_SUCH_DEVICE_INTERFACE {
			return nil, nil
		}
		if err != nil {
			return nil, errUSBDriver
		}
		return paths, nil
	})
}

func usbOpenError(err error) error {
	switch err {
	case windows.ERROR_ACCESS_DENIED, windows.ERROR_SHARING_VIOLATION, windows.ERROR_BUSY, windows.ERROR_LOCK_VIOLATION:
		return errUSBBusy
	case windows.ERROR_FILE_NOT_FOUND, windows.ERROR_PATH_NOT_FOUND, windows.ERROR_DEVICE_NOT_CONNECTED, windows.ERROR_NO_SUCH_DEVICE:
		return errUSBAbsent
	}
	return errUSBDriver
}

// A Windows device call could outlive the caller's context. Bound the number
// of outstanding attempts during reconnect even if a driver stops responding.
var usbOpening sync.Mutex

func openUSBPort(ctx context.Context) (usbPort, error) {
	return awaitUSBOpen(ctx, func(ctx context.Context) (usbPort, error) {
		if !usbOpening.TryLock() {
			return nil, errUSBBusy
		}
		defer usbOpening.Unlock()
		path, err := presentVitaCOM(ctx)
		if err != nil {
			return nil, err
		}
		name, err := windows.UTF16PtrFromString(path)
		if err != nil {
			return nil, errUSBDriver
		}
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		h, err := windows.CreateFile(name, windows.GENERIC_READ|windows.GENERIC_WRITE, 0, nil, windows.OPEN_EXISTING, windows.FILE_FLAG_OVERLAPPED, 0)
		if err != nil {
			return nil, usbOpenError(err)
		}
		if err := ctx.Err(); err != nil {
			windows.CloseHandle(h)
			return nil, err
		}
		if err := configureVitaCOM(h); err != nil {
			windows.CloseHandle(h)
			return nil, errUSBDriver
		}
		return newUSBHandle(h)
	})
}

// Keep the port's baud and static control line settings. Only binary, 8N1
// framing is allowed. Disable software/hardware flow control, NUL stripping,
// parity replacement and abort-on-error regardless of prior terminal use.
func binaryVitaCOM(state windows.DCB) windows.DCB {
	const fBinary = 1
	flags := uint32(fBinary)
	if state.Flags&0x30 == windows.DTR_CONTROL_ENABLE {
		flags |= windows.DTR_CONTROL_ENABLE
	}
	if state.Flags&0x3000 == windows.RTS_CONTROL_ENABLE {
		flags |= windows.RTS_CONTROL_ENABLE
	}
	state.Flags = flags
	state.ByteSize, state.Parity, state.StopBits = 8, windows.NOPARITY, windows.ONESTOPBIT
	if state.XonChar == state.XoffChar {
		state.XonChar, state.XoffChar = 0x11, 0x13
	}
	return state
}

func configureVitaCOM(h windows.Handle) error {
	// Match the VitaCompanion USB client. MAXDWORD/MAXDWORD returns whatever
	// is buffered or waits up to one second for the first byte.
	const maxDWORD = ^uint32(0)
	if err := windows.SetupComm(h, 1<<18, 1<<18); err != nil {
		return err
	}
	var current windows.DCB
	current.DCBlength = uint32(unsafe.Sizeof(current))
	if err := windows.GetCommState(h, &current); err != nil {
		return err
	}
	if binary := binaryVitaCOM(current); binary != current {
		if err := windows.SetCommState(h, &binary); err != nil {
			return err
		}
	}
	timeouts := windows.CommTimeouts{
		ReadIntervalTimeout: maxDWORD, ReadTotalTimeoutMultiplier: maxDWORD,
		ReadTotalTimeoutConstant: 1000, WriteTotalTimeoutConstant: 20000,
	}
	if err := windows.SetCommTimeouts(h, &timeouts); err != nil {
		return err
	}
	return windows.PurgeComm(h, windows.PURGE_RXABORT|windows.PURGE_TXABORT|windows.PURGE_RXCLEAR|windows.PURGE_TXCLEAR)
}

type usbDirection struct {
	sync.Mutex // serialize one direction while allowing simultaneous Read and Write
	event      windows.Handle
	pending    bool // pending and stopped are protected by usbHandle.mu
	stopped    error
}

type usbHandle struct {
	h         windows.Handle
	r, w      usbDirection
	mu        sync.Mutex
	deadline  time.Time
	timer     *time.Timer
	closed    bool
	closeOnce sync.Once
}

func newUSBHandle(h windows.Handle) (usbPort, error) {
	p := &usbHandle{h: h}
	for _, dir := range []*usbDirection{&p.r, &p.w} {
		event, err := windows.CreateEvent(nil, 1, 0, nil)
		if err != nil {
			p.Close()
			return nil, errUSBDriver
		}
		dir.event = event
	}
	return p, nil
}

// p.mu covers both submission and cancellation. This prevents a request
// from slipping in between the cancellation check and the kernel call.
func (p *usbHandle) interrupt(reason error) {
	cancel := false
	for _, dir := range []*usbDirection{&p.r, &p.w} {
		if dir.pending && dir.stopped == nil {
			dir.stopped = reason
			cancel = true
		}
	}
	if cancel {
		windows.CancelIoEx(p.h, nil)
	}
}

func (p *usbHandle) expired() bool {
	return !p.deadline.IsZero() && !time.Now().Before(p.deadline)
}

func (p *usbHandle) SetDeadline(t time.Time) error {
	p.mu.Lock()
	defer p.mu.Unlock()
	if p.closed {
		return os.ErrClosed
	}
	if p.timer != nil {
		p.timer.Stop()
		p.timer = nil
	}
	p.deadline = t
	if p.expired() {
		p.interrupt(os.ErrDeadlineExceeded)
	} else if !t.IsZero() {
		p.timer = time.AfterFunc(time.Until(t), func() {
			p.mu.Lock()
			defer p.mu.Unlock()
			// An earlier timer may already be running during an extension.
			if !p.closed && p.expired() {
				p.interrupt(os.ErrDeadlineExceeded)
			}
		})
	}
	return nil
}

func (p *usbHandle) Close() error {
	var err error
	p.closeOnce.Do(func() {
		p.mu.Lock()
		p.closed = true
		if p.timer != nil {
			p.timer.Stop()
		}
		p.interrupt(os.ErrClosed)
		p.mu.Unlock()
		// CancelIoEx requests cancellation. Both operations must finish
		// before releasing the events, the data buffers or the port.
		for _, dir := range []*usbDirection{&p.r, &p.w} {
			dir.Lock()
			if dir.event != 0 {
				windows.CloseHandle(dir.event)
			}
			dir.Unlock()
		}
		err = windows.CloseHandle(p.h)
	})
	return err
}

func (p *usbHandle) transfer(dir *usbDirection, b []byte) (int, error) {
	var done uint32
	ov := windows.Overlapped{HEvent: dir.event}
	var pins runtime.Pinner
	pins.Pin(&ov)
	pins.Pin(&b[0])
	defer pins.Unpin()

	p.mu.Lock()
	if p.closed {
		p.mu.Unlock()
		return 0, os.ErrClosed
	}
	if p.expired() {
		p.mu.Unlock()
		return 0, os.ErrDeadlineExceeded
	}
	submit := windows.ReadFile
	if dir == &p.w {
		submit = windows.WriteFile
	}
	err := submit(p.h, b, &done, &ov)
	if err != windows.ERROR_IO_PENDING {
		p.mu.Unlock()
		return int(done), err
	}
	dir.pending, dir.stopped = true, nil
	p.mu.Unlock()

	err = windows.GetOverlappedResult(p.h, &ov, &done, true)
	p.mu.Lock()
	dir.pending = false
	if dir.stopped != nil && (err == windows.ERROR_OPERATION_ABORTED || (done == 0 && err == nil)) {
		err = dir.stopped
	}
	p.mu.Unlock()
	return int(done), err
}

func (p *usbHandle) Read(b []byte) (int, error) {
	p.r.Lock()
	defer p.r.Unlock()
	return readUSBPart(b, func(part []byte) (int, error) {
		return p.transfer(&p.r, part)
	}, func() bool {
		p.mu.Lock()
		defer p.mu.Unlock()
		return !p.deadline.IsZero() && !p.expired()
	})
}

func (p *usbHandle) Write(b []byte) (int, error) {
	p.w.Lock()
	defer p.w.Unlock()
	return writeUSBParts(b, func(part []byte) (int, error) {
		return p.transfer(&p.w, part)
	})
}
