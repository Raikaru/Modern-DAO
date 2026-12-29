//go:build lab

package main

// Stock VitaCompanion 1.13 USB protocol, docs/usb.md and tools/vcusb.py.
// The station is a dedicated offline development console on a trusted
// cable. Stock serial messages are plaintext. A ping is not authentication.
import (
	"bytes"
	"crypto/rand"
	"encoding/binary"
	"errors"
	"io"
	"time"
)

const (
	vcPing    uint32 = 0
	vcCommand uint32 = 1
	vcGet     uint32 = 2
	vcPut     uint32 = 3
	vcStat    uint32 = 5
	vcMkdir   uint32 = 6
	vcRemove  uint32 = 7
	vcRename  uint32 = 8

	vcPiece          = 10 * usbBlock
	vcChunk          = 64 * 1024
	vcNoEntry uint32 = 0x80010002
	vcBox            = "ux0:data/dao-trail-qa/"
	vcApp            = "ux0:app/DAOQA0001/"
	vcWorld          = "ux0:data/dao-area/"
)

var (
	errVCReply   = errors.New("Waiting for the VitaCompanion USB reply. Leave VitaShell drive mode and close the previous panel.")
	errVCVersion = errors.New("The stock VitaCompanion 1.13 USB version and status checks did not pass.")
	errVCStation = errors.New("The stock driver answered. The test card marker did not match this PC. No test started.")
	errVCMissing = errors.New("missing QA file")
	errVCFolder  = errors.New("QA directory")
	errVCFile    = errors.New("The Vita could not access a required QA file.")
	errVCBlocked = errors.New("The installed QA title could not be verified. The panel left it unchanged.")
)

type vcFile byte

const (
	vcStation vcFile = iota
	vcSFO
	vcSelf
	vcBackup
	vcCandidate
	vcRequest
	vcActive
	vcDone
	vcStage
	vcResult
	vcPaused
	vcForestMesh
	vcForestCollision
	vcRuinsMesh
	vcRuinsCollision
	vcCityMesh
	vcCityCollision
)

// Commands, titles, paths and transfer limits are compiled into the PC
// program. No string from a job or the USB peer can select one.
var vcFiles = [...]struct {
	path  string
	limit int
}{
	vcStation:         {vcBox + "vitacompanion_usb.txt", 128},
	vcSFO:             {vcApp + "sce_sys/param.sfo", 8192},
	vcSelf:            {vcApp + "eboot.bin", 8 << 20},
	vcBackup:          {vcApp + "qa-previous.bin", 8 << 20},
	vcCandidate:       {vcApp + "qa-incoming.bin", 8 << 20},
	vcRequest:         {vcBox + "request.txt", 1535},
	vcActive:          {vcBox + "current.bin", 32},
	vcDone:            {vcBox + "done.txt", 128},
	vcStage:           {vcBox + "stage.bin", 5},
	vcResult:          {vcBox + "result.bin", 3 << 20},
	vcPaused:          {vcBox + "paused.txt", 64},
	vcForestMesh:      {vcWorld + "forest.dav", 0},
	vcForestCollision: {vcWorld + "forest.bin", 0},
	vcRuinsMesh:       {vcWorld + "ruins.dav", 0},
	vcRuinsCollision:  {vcWorld + "ruins.bin", 0},
	vcCityMesh:        {vcWorld + "denerim.dav", 0},
	vcCityCollision:   {vcWorld + "denerim.bin", 0},
}

type vcAction byte

const (
	vcVersion vcAction = iota
	vcStatus
	vcLaunch
	vcQuit
)

var vcActions = [...]string{"version", "usb status", "launch DAOQA0001", "quit DAOQA0001"}

type vcWire struct {
	port     usbPort
	sequence uint32
}

func newVCWire(p usbPort) *vcWire {
	var nonce [4]byte
	rand.Read(nonce[:])
	return &vcWire{p, binary.LittleEndian.Uint32(nonce[:])}
}

func (w *vcWire) write(data []byte) error {
	if _, err := writeUSBParts(data, w.port.Write); err != nil {
		return errUSBLost
	}
	return nil
}

func (w *vcWire) receive(out []byte) error {
	if _, err := io.ReadFull(w.port, out); err != nil {
		return errUSBLost
	}
	return nil
}

func (w *vcWire) response(op uint32) (uint64, error) {
	var data [32]byte
	if err := w.receive(data[:]); err != nil {
		return 0, err
	}
	le := binary.LittleEndian
	if string(data[:4]) != "VCR1" || le.Uint32(data[4:]) != w.sequence ||
		le.Uint32(data[12:]) != 0 || le.Uint64(data[24:]) != 0 {
		return 0, errVCReply
	}
	n := le.Uint64(data[16:])
	switch result := le.Uint32(data[8:]); result {
	case 0:
	case 1:
		if op == vcStat && n == 0 {
			return 0, errVCFolder
		}
		return 0, errVCFile
	case vcNoEntry:
		if n == 0 && (op == vcGet || op == vcStat || op == vcRemove) {
			return 0, errVCMissing
		}
		return 0, errVCFile
	default:
		return 0, errVCFile
	}
	if n != 0 && op != vcGet && op != vcStat && op != vcCommand {
		return 0, errVCReply
	}
	return n, nil
}

func (w *vcWire) request(op uint32, first, second byte, size uint64) (uint64, error) {
	var text string
	f, g := vcFile(first), vcFile(second)
	switch op {
	case vcPing:
	case vcCommand:
		if int(first) >= len(vcActions) {
			return 0, badPacket
		}
		text = vcActions[first]
	case vcGet, vcPut, vcStat, vcRemove, vcRename:
		if int(f) >= len(vcFiles) {
			return 0, badPacket
		}
		spec := vcFiles[f]
		text = spec.path
		switch op {
		case vcGet:
			if spec.limit == 0 || size == 0 || size > uint64(spec.limit)+1 {
				return 0, badPacket
			}
		case vcPut:
			if (f != vcCandidate && f != vcRequest && f != vcActive) || size == 0 || size > uint64(spec.limit) {
				return 0, badPacket
			}
		case vcRemove:
			if f != vcRequest && f != vcActive && f != vcDone && f != vcStage && f != vcPaused && f != vcBackup && f != vcCandidate {
				return 0, badPacket
			}
		case vcRename:
			if !(f == vcSelf && g == vcBackup || (f == vcBackup || f == vcCandidate) && g == vcSelf) {
				return 0, badPacket
			}
			text += "\x00" + vcFiles[g].path
		}
	default:
		return 0, badPacket
	}
	if size != 0 && op != vcPut && op != vcGet {
		return 0, badPacket
	}
	return w.header(op, text, size)
}

// Only request and contentRequest construct the text of a USB packet.
// Neither accepts paths or executable commands from an incoming job.
func (w *vcWire) header(op uint32, text string, size uint64) (uint64, error) {
	var b [usbBlock]byte
	if len(text) >= len(b)-32 {
		return 0, badPacket
	}
	budget := 20 * time.Second
	if op == vcPing {
		budget = 2 * time.Second
	}
	if w.port.SetDeadline(time.Now().Add(budget)) != nil {
		return 0, errUSBLost
	}
	w.sequence++
	copy(b[:], "VCU1")
	le := binary.LittleEndian
	le.PutUint32(b[4:], w.sequence)
	le.PutUint32(b[8:], op)
	le.PutUint64(b[16:], size)
	copy(b[32:], text)
	if err := w.write(b[:]); err != nil {
		return 0, err
	}
	return w.response(op)
}

// The upstream sender pipelines two 5120-byte pieces. Acknowledge each
// immediately. It sends a trailing byte only on exact block boundaries.
func (w *vcWire) stream(n uint64, limit int) ([]byte, error) {
	if n > uint64(limit) {
		return nil, errVCReply
	}
	out := make([]byte, int(n))
	var ack [usbBlock]byte
	copy(ack[:], "VCA1")
	for i := 0; i < len(out); i += vcPiece {
		if w.port.SetDeadline(time.Now().Add(20*time.Second)) != nil {
			return nil, errUSBLost
		}
		if err := w.receive(out[i:min(i+vcPiece, len(out))]); err != nil {
			return nil, err
		}
		if err := w.write(ack[:]); err != nil {
			return nil, err
		}
	}
	if n > 0 && n%usbBlock == 0 {
		var tail [1]byte
		if w.receive(tail[:]) != nil || tail[0] != 0 {
			return nil, errVCReply
		}
	}
	return out, nil
}

func (w *vcWire) action(which vcAction) (string, error) {
	n, err := w.request(vcCommand, byte(which), 0, 0)
	if err != nil {
		return "", err
	}
	out, err := w.stream(n, 512)
	return string(out), err
}
func (w *vcWire) stat(f vcFile) (int64, error) {
	n, err := w.request(vcStat, byte(f), 0, 0)
	if err == errVCMissing {
		return -1, nil
	}
	if n > 1<<36 {
		return -1, errVCReply
	}
	return int64(n), err
}
func (w *vcWire) read(f vcFile) ([]byte, error) {
	if int(f) >= len(vcFiles) {
		return nil, badPacket
	}
	maxBytes := vcFiles[f].limit
	n, err := w.request(vcGet, byte(f), 0, uint64(maxBytes)+1)
	if err != nil {
		return nil, err
	}
	return w.stream(n, maxBytes)
}
func (w *vcWire) remove(f vcFile) error {
	_, err := w.request(vcRemove, byte(f), 0, 0)
	if err == errVCMissing {
		return nil
	}
	return err
}
func (w *vcWire) move(from, to vcFile) error {
	_, err := w.request(vcRename, byte(from), byte(to), 0)
	return err
}

func (w *vcWire) put(f vcFile, data []byte) error {
	if _, err := w.request(vcPut, byte(f), 0, uint64(len(data))); err != nil {
		return err
	}
	if err := w.putBytes(data); err != nil {
		return err
	}
	found, err := w.read(f)
	if err != nil {
		return err
	}
	if !bytes.Equal(found, data) {
		return errVCFile
	}
	return nil
}

func (w *vcWire) putBytes(data []byte) error {
	for left := data; len(left) > 0; {
		count := min(len(left), vcChunk)
		part := left[:count]
		if count%usbBlock != 0 {
			part = make([]byte, count+usbBlock-count%usbBlock)
			copy(part, left[:count])
		}
		if w.port.SetDeadline(time.Now().Add(20*time.Second)) != nil {
			return errUSBLost
		}
		if err := w.write(part); err != nil {
			return err
		}
		left = left[count:]
	}
	if _, err := w.response(vcPut); err != nil {
		return err
	}
	return nil
}
