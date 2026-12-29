// Package qapack verifies signed, offline DAO Trail QA builds and job lists.
// The bridge is responsible for validating the grammar of every command.
package qapack

import (
	"bytes"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha256"
	"crypto/sha512"
	"encoding/binary"
	"encoding/hex"
	"errors"
	"fmt"
	"strings"
	"time"
)

const (
	MaxBytes    = 8 << 20
	MaxCommands = 32
	// DAOQA1, run and build IDs, spaces and LF consume 74 bytes of 1535.
	MaxCommandBytes = 1461
	MaxTTL          = 7 * 24 * time.Hour
	VPKName         = "dao-qa.vpk"
	jobTag          = "DAOQA1-JOB\x00"
	selfTag         = "DAOQA1-SELF\x00"
)

// Job contains authenticated data. Issued and Expires are UTC Unix seconds.
type Job struct {
	ID, Build       string
	Commands        []string
	VPK, Self       []byte
	SelfSignature   []byte
	Issued, Expires int64
}

func (j *Job) Name() string { return "qa-" + j.ID + ".daq" }

// RunID is stable across retries. Repeated commands at different positions
// have distinct IDs. Out-of-range indices return the empty string.
func (j *Job) RunID(index int) string {
	if index < 0 || index >= len(j.Commands) {
		return ""
	}
	sum := sha256.Sum256(append([]byte("DAOQA1-RUN\x00"+j.ID), byte(index)))
	return hex.EncodeToString(sum[:16])
}

func validHex(s string, n int) bool {
	if len(s) != 2*n || strings.Trim(s, "0") == "" {
		return false
	}
	for _, c := range []byte(s) {
		if !(c >= '0' && c <= '9' || c >= 'a' && c <= 'f') {
			return false
		}
	}
	return true
}

// ParsePublicKey decodes the publisher's pinned lowercase hex public key.
func ParsePublicKey(s string) (ed25519.PublicKey, error) {
	if !validHex(s, ed25519.PublicKeySize) {
		return nil, errors.New("invalid publisher public key")
	}
	key, err := hex.DecodeString(s)
	return ed25519.PublicKey(key), err
}

func validCommand(s string) bool {
	if len(s) == 0 || len(s) > MaxCommandBytes || s[0] == ' ' || s[len(s)-1] == ' ' || strings.Contains(s, "  ") {
		return false
	}
	for _, c := range []byte(s) {
		if !(c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '-' || c == ',' || c == ' ') {
			return false
		}
	}
	return true
}

func selfMessage(build string, self []byte) []byte {
	digest := sha512.Sum512(self)
	return append([]byte(selfTag+build), digest[:]...)
}

// VerifiedExecutable rechecks the exact executable at the USB transfer
// boundary. The caller must still admit the complete signed job first.
func VerifiedExecutable(j *Job, key ed25519.PublicKey) bool {
	return j != nil && len(key) == ed25519.PublicKeySize && validHex(j.Build, 16) &&
		len(j.Self) > 4096 && len(j.Self) <= MaxBytes &&
		ed25519.Verify(key, selfMessage(j.Build, j.Self), j.SelfSignature)
}

func validWindow(issued, expires int64) bool {
	return issued > 0 && expires > issued && expires-issued <= int64(MaxTTL/time.Second)
}

// Sign is for trusted local builds only. It checks the VPK before signing and
// draws a new job ID on every call. Never sign a received or unreviewed VPK.
func Sign(vpk []byte, commands []string, key ed25519.PrivateKey, issued time.Time, ttl time.Duration) ([]byte, error) {
	if len(key) != ed25519.PrivateKeySize || !ed25519.NewKeyFromSeed(key.Seed()).Equal(key) {
		return nil, errors.New("invalid publisher private key")
	}
	start := issued.Unix()
	end := start + int64(ttl/time.Second)
	if ttl%time.Second != 0 || !validWindow(start, end) {
		return nil, errors.New("job lifetime must be 1 second to 7 days, in whole seconds")
	}
	if len(commands) == 0 || len(commands) > MaxCommands {
		return nil, errors.New("expected 1 to 32 commands")
	}
	var id [16]byte
	for id == [16]byte{} {
		if _, err := rand.Read(id[:]); err != nil {
			return nil, err
		}
	}
	data := append([]byte(jobTag), id[:]...)
	data = binary.LittleEndian.AppendUint64(data, uint64(start))
	data = binary.LittleEndian.AppendUint64(data, uint64(end))
	data = append(data, byte(len(commands)))
	for i, command := range commands {
		if !validCommand(command) {
			return nil, fmt.Errorf("invalid characters, spacing or length in command %d", i+1)
		}
		data = binary.LittleEndian.AppendUint16(data, uint16(len(command)))
		data = append(data, command...)
	}
	if len(vpk) > MaxBytes-len(data)-2*ed25519.SignatureSize {
		return nil, errors.New("QA package exceeds size limit")
	}
	self, build, err := inspectVPK(vpk)
	if err != nil {
		return nil, err
	}
	data = append(data, ed25519.Sign(key, selfMessage(build, self))...)
	data = append(data, vpk...)
	return append(data, ed25519.Sign(key, data)...), nil
}

// Open accepts fresh jobs, including the instant of issue and excluding
// the instant of expiry. Only the fixed size limit precedes authentication.
func Open(data []byte, key ed25519.PublicKey, now time.Time) (*Job, error) {
	return open(data, key, now.Unix(), "")
}

// OpenCached is only for rollback using an already accepted local copy. Pass
// the ID from the manager's durable acceptance record, never an inbox name.
// It verifies both signatures and the job lifetime but permits expired jobs.
func OpenCached(data []byte, key ed25519.PublicKey, acceptedID string) (*Job, error) {
	if !validHex(acceptedID, 16) {
		return nil, errors.New("missing accepted QA job ID")
	}
	return open(data, key, 0, acceptedID)
}

func open(data []byte, key ed25519.PublicKey, now int64, acceptedID string) (*Job, error) {
	const headerSize = len(jobTag) + 16 + 8 + 8 + 1
	if len(data) > MaxBytes || len(data) < headerSize+2*ed25519.SignatureSize ||
		len(key) != ed25519.PublicKeySize || allZero(key) {
		return nil, errors.New("invalid QA job size or publisher key")
	}
	end := len(data) - ed25519.SignatureSize
	if !ed25519.Verify(key, data[:end], data[end:]) {
		return nil, errors.New("invalid QA job signature")
	}
	if !bytes.HasPrefix(data, []byte(jobTag)) {
		return nil, errors.New("unknown QA job format")
	}
	data = data[len(jobTag):end]
	j := &Job{
		ID:      hex.EncodeToString(data[:16]),
		Issued:  int64(binary.LittleEndian.Uint64(data[16:])),
		Expires: int64(binary.LittleEndian.Uint64(data[24:])),
	}
	n := int(data[32])
	data = data[33:]
	if !validHex(j.ID, 16) || !validWindow(j.Issued, j.Expires) || n < 1 || n > MaxCommands {
		return nil, errors.New("invalid QA job header")
	}
	if acceptedID != "" {
		if j.ID != acceptedID {
			return nil, errors.New("cached QA job ID does not match")
		}
	} else if now < j.Issued || now >= j.Expires {
		return nil, errors.New("QA job is outside its validity window")
	}
	for i := 0; i < n; i++ {
		if len(data) < 2 {
			return nil, errors.New("missing QA command")
		}
		size := int(binary.LittleEndian.Uint16(data))
		data = data[2:]
		if size > len(data) || !validCommand(string(data[:size])) {
			return nil, fmt.Errorf("invalid QA command %d", i+1)
		}
		j.Commands = append(j.Commands, string(data[:size]))
		data = data[size:]
	}
	if len(data) <= ed25519.SignatureSize {
		return nil, errors.New("missing signed QA build")
	}
	j.SelfSignature = bytes.Clone(data[:ed25519.SignatureSize])
	j.VPK = bytes.Clone(data[ed25519.SignatureSize:])
	var err error
	j.Self, j.Build, err = inspectVPK(j.VPK)
	if err != nil {
		return nil, err
	}
	if !ed25519.Verify(key, selfMessage(j.Build, j.Self), j.SelfSignature) {
		return nil, errors.New("invalid QA application signature")
	}
	return j, nil
}

func allZero(b []byte) bool {
	for _, x := range b {
		if x != 0 {
			return false
		}
	}
	return true
}
