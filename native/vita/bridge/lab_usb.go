//go:build lab

package main

import (
	"context"
	"crypto/rand"
	"encoding/binary"
	"errors"
	"io"
	"sync"
	"time"
)

// The Wi-Fi and USB transports both carry the original authenticated DAO
// records. USB framing is only for pacing and resynchronization. It cannot
// authorize a request or choose anything for the handheld to run.
type usbPort interface {
	io.ReadWriteCloser
	SetDeadline(time.Time) error
}

var (
	errUSBAbsent   = errors.New("Waiting for the Vita USB serial connection. Use a data cable and leave VitaShell USB drive mode.")
	errUSBMultiple = errors.New("More than one Vita USB serial interface is connected. Leave only the test Vita connected.")
	errUSBBusy     = errors.New("The Vita USB serial port is in use. Close other serial clients.")
	errUSBDriver   = errors.New("Windows could not open the Vita serial interface. Check USB Serial Device under Ports in Device Manager.")
	errUSBFrame    = errors.New("The device did not answer in DAO Trail USB mode. Check that the USB edition is active.")
	errUSBLost     = errors.New("Vita USB stopped responding. Waiting for the data cable to reconnect.")
)

const (
	usbHeader  = 16
	usbBlock   = 512
	usbReadMax = 4096 - usbHeader
	usbStart   = 1
	usbSend    = 2
	usbPoll    = 3
	usbAck     = 4
	usbData    = 5
)

// One worker owns each bus. Keep the exclusive device handle across short
// authenticated operations. After an interrupted exchange, discover the
// current serial interface again, since USB reconnection can renumber it.
type usbBus struct {
	open func(context.Context) (usbPort, error)
	port usbPort
	mu   sync.Mutex
}

func (b *usbBus) close() {
	b.mu.Lock()
	defer b.mu.Unlock()
	if b.port != nil {
		b.port.Close()
		b.port = nil
	}
}

type usbStream struct {
	bus      *usbBus
	port     usbPort
	stop     func() bool
	once     sync.Once
	token    uint32
	seq      uint32
	deadline time.Time
	broken   bool
}

func (b *usbBus) connect(ctx context.Context) (usbPort, error) {
	b.mu.Lock()
	if err := ctx.Err(); err != nil {
		b.mu.Unlock()
		return nil, err
	}
	if b.port == nil {
		attempt, cancel := context.WithTimeout(ctx, 5*time.Second)
		p, err := b.open(attempt)
		cancel()
		if err != nil {
			b.mu.Unlock()
			return nil, err
		}
		b.port = p
	}
	s := &usbStream{bus: b, port: b.port, deadline: time.Now().Add(4 * time.Second)}
	s.stop = context.AfterFunc(ctx, func() { s.port.Close() })
	var fresh [4]byte
	for s.token == 0 {
		rand.Read(fresh[:])
		s.token = binary.LittleEndian.Uint32(fresh[:])
	}
	if _, err := s.exchange(usbStart, nil); err != nil {
		s.Close()
		return nil, err
	}
	return s, nil
}

func (s *usbStream) Close() error {
	s.once.Do(func() {
		if !s.stop() || s.broken {
			s.port.Close()
			s.bus.port = nil
		}
		s.bus.mu.Unlock()
	})
	return nil
}

func (s *usbStream) SetDeadline(deadline time.Time) error {
	s.deadline = deadline
	return nil
}

func (s *usbStream) Write(p []byte) (int, error) {
	total := 0
	for len(p) > 0 {
		n := min(len(p), usbBlock-usbHeader)
		if _, err := s.exchange(usbSend, p[:n]); err != nil {
			return total, err
		}
		total += n
		p = p[n:]
	}
	return total, nil
}

func (s *usbStream) Read(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, nil
	}
	return s.exchange(usbPoll, p[:min(len(p), usbReadMax)])
}

// One outstanding request keeps the Windows CDC receive queue bounded.
// Every PC packet occupies exactly one 512-byte block. Every Vita response
// ends on a USB short packet, even for an exact multiple of 512 payload bytes.
func (s *usbStream) exchange(op uint16, data []byte) (int, error) {
	s.broken = true
	end := time.Now().Add(10 * time.Second)
	if s.deadline.Before(end) {
		end = s.deadline
	}
	if !time.Now().Before(end) || s.port.SetDeadline(end) != nil {
		return 0, errUSBLost
	}
	var block [usbBlock]byte
	copy(block[:], "DTU1")
	binary.LittleEndian.PutUint32(block[4:], s.token)
	binary.LittleEndian.PutUint32(block[8:], s.seq)
	binary.LittleEndian.PutUint16(block[12:], op)
	binary.LittleEndian.PutUint16(block[14:], uint16(len(data)))
	if op == usbSend {
		copy(block[usbHeader:], data)
	}
	if _, err := writeUSBParts(block[:], s.port.Write); err != nil {
		return 0, errUSBLost
	}
	var answer [usbHeader]byte
	if _, err := io.ReadFull(s.port, answer[:]); err != nil {
		return 0, errUSBLost
	}
	if string(answer[:4]) != "DTR1" || binary.LittleEndian.Uint32(answer[4:]) != s.token ||
		binary.LittleEndian.Uint32(answer[8:]) != s.seq {
		return 0, errUSBFrame
	}
	kind := binary.LittleEndian.Uint16(answer[12:])
	count := int(binary.LittleEndian.Uint16(answer[14:]))
	if op == usbPoll {
		if kind != usbData || count <= 0 || count > len(data) || (count+usbHeader)%usbBlock == 0 {
			return 0, errUSBFrame
		}
		if _, err := io.ReadFull(s.port, data[:count]); err != nil {
			return 0, errUSBLost
		}
	} else if kind != usbAck || count != 0 {
		return 0, errUSBFrame
	}
	s.seq++
	s.broken = false
	return count, nil
}
