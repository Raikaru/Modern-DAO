//go:build lab

package main

import (
	"bytes"
	"context"
	"encoding/binary"
	"io"
	"testing"
	"time"
)

// A deliberately fragmented COM adapter. No ports, files or network access.
type framePort struct {
	t                 *testing.T
	request, response bytes.Buffer
	respond           func([]byte) []byte
	closed            bool
}

func (p *framePort) Write(b []byte) (int, error) {
	if p.closed || p.response.Len() != 0 || p.request.Len()+len(b) > usbBlock {
		p.t.Fatal("overlapping USB requests")
	}
	n, _ := p.request.Write(b[:min(len(b), 87)])
	if p.request.Len() == usbBlock {
		block := p.request.Next(usbBlock)
		if string(block[:4]) != "DTU1" || binary.LittleEndian.Uint32(block[4:]) == 0 {
			p.t.Fatal("missing request header")
		}
		p.response.Write(p.respond(block))
	}
	return n, nil
}

func (p *framePort) Read(b []byte) (int, error) {
	if p.closed {
		return 0, io.ErrClosedPipe
	}
	return p.response.Read(b[:min(len(b), 11)])
}
func (p *framePort) Close() error { p.closed = true; return nil }
func (p *framePort) SetDeadline(d time.Time) error {
	if p.closed || d.IsZero() {
		p.t.Fatal("unbounded or closed USB session")
	}
	return nil
}
func usbTestReply(req []byte, kind uint16, payload []byte) []byte {
	h := append([]byte(nil), req[:usbHeader]...)
	copy(h, "DTR1")
	binary.LittleEndian.PutUint16(h[12:], kind)
	binary.LittleEndian.PutUint16(h[14:], uint16(len(payload)))
	return append(h, payload...)
}

func TestUSBFrameRecovery(t *testing.T) {
	// Retire the handle after a mismatched reply. A later exchange must
	// discover its own port and use a new session from sequence zero.
	for _, mode := range []string{"stale", "reordered", "closed", "oversize", "full-block", "truncated"} {
		t.Run(mode, func(t *testing.T) {
			var ports []*framePort
			bus := usbBus{open: func(context.Context) (usbPort, error) {
				p := &framePort{t: t}
				ports = append(ports, p)
				p.respond = func(req []byte) []byte {
					if req[12] == usbStart {
						if !bytes.Equal(req[8:12], make([]byte, 4)) {
							t.Fatal("non-zero initial sequence")
						}
						return usbTestReply(req, usbAck, nil)
					}
					if req[12] != usbPoll {
						t.Fatal("expected read request")
					}
					ok := usbTestReply(req, usbData, []byte("abc"))
					if len(ports) > 1 {
						return ok
					}
					switch mode {
					case "stale":
						ok[4] ^= 1
					case "reordered":
						ok[8] ^= 1
					case "closed":
						return usbTestReply(req, 6, nil)
					case "oversize":
						return usbTestReply(req, usbData, make([]byte, usbReadMax+1))
					case "full-block":
						return usbTestReply(req, usbData, make([]byte, usbBlock-usbHeader))
					case "truncated":
						return ok[:usbHeader+1]
					}
					return ok
				}
				return p, nil
			}}
			defer bus.close()
			ctx := t.Context()
			conn, err := bus.connect(ctx)
			if err != nil {
				t.Fatal(err)
			}
			data := make([]byte, usbReadMax)
			expected := errUSBFrame
			if mode == "truncated" {
				expected = errUSBLost
			}
			if n, err := conn.Read(data); n != 0 || err != expected {
				t.Fatal("accepted invalid reply", n, err)
			}
			conn.Close()
			if !ports[0].closed {
				t.Fatal("kept an interrupted handle")
			}
			conn, err = bus.connect(ctx)
			if err != nil {
				t.Fatal(err)
			}
			defer conn.Close()
			if n, err := conn.Read(data); n != 3 || err != nil || string(data[:3]) != "abc" || len(ports) != 2 {
				t.Fatal("failed to resume on a clean port")
			}
		})
	}
}

func TestUSBWriteBoundary(t *testing.T) {
	payload := bytes.Repeat([]byte{0, 0x11, 0x13, 0x80, 0xff}, 199)
	var got bytes.Buffer
	var seq uint32
	port := &framePort{t: t, respond: func(b []byte) []byte {
		if binary.LittleEndian.Uint32(b[8:]) != seq {
			t.Fatal("request sequence")
		}
		op := binary.LittleEndian.Uint16(b[12:])
		size := int(binary.LittleEndian.Uint16(b[14:]))
		if seq == 0 && (op != usbStart || size != 0) || seq != 0 && (op != usbSend || size < 1 || size > usbBlock-usbHeader) {
			t.Fatal("request kind or size")
		}
		got.Write(b[usbHeader : usbHeader+size])
		if !bytes.Equal(b[usbHeader+size:], make([]byte, usbBlock-usbHeader-size)) {
			t.Fatal("non-zero padding")
		}
		seq++
		return usbTestReply(b, usbAck, nil)
	}}
	bus := usbBus{open: func(context.Context) (usbPort, error) { return port, nil }}
	defer bus.close()
	conn, err := bus.connect(t.Context())
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()
	n, err := conn.Write(payload)
	if err != nil || n != len(payload) || !bytes.Equal(got.Bytes(), payload) || seq != 4 {
		t.Fatal("incomplete transfer", n, err)
	}
}
