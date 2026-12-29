package campaignpack

import (
	"bytes"
	"compress/zlib"
	"crypto/ed25519"
	"encoding/binary"
	"encoding/json"
	"errors"
	"hash/crc32"
	"io"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"time"
)

var waypoint = regexp.MustCompile("^[A-Za-z0-9_-]{1,128}$")

func startResource(data []byte) (string, error) {
	for _, c := range data {
		if c != '\n' && c != '\r' && c != '\t' && (c < ' ' || c >= 127) {
			return "", ErrInvalid
		}
	}
	f := strings.Fields(string(data))
	if (len(f) != 8 && !(len(f) == 9 && f[8] == "placed-actors")) ||
		f[0] != "DAO-START-1" || !shortName.MatchString(f[1]) || !waypoint.MatchString(f[2]) {
		return "", ErrInvalid
	}
	words := uint64(0)
	for i, s := range f[3:8] {
		v, err := strconv.ParseUint(s, 10, 32)
		if err != nil || strconv.FormatUint(v, 10) != s {
			return "", ErrInvalid
		}
		if i > 0 {
			words |= v
		}
	}
	if words == 0 {
		return "", ErrInvalid
	}
	return f[1], nil
}

type validation struct {
	paired    map[string]bool
	start     string
	bin       string
	size, crc uint32
}

func (v *validation) accept(name string, b []byte) error {
	rule, _, ok := classify(name)
	if !ok || len(b) < len(rule.magic)+4 || len(b) > rule.limit || !bytes.HasPrefix(b, []byte(rule.magic)) {
		return ErrInvalid
	}
	le := binary.LittleEndian
	switch {
	case name == "start.txt":
		key, err := startResource(b)
		if err != nil {
			return err
		}
		v.start = key
	case name == "rules.dvi":
		if b[3] < '3' || b[3] > '5' {
			return ErrInvalid
		}
	case strings.HasSuffix(name, ".daw"):
		if len(b) < 40 || le.Uint32(b[8:]) < 1 || le.Uint32(b[8:]) > 3 {
			return ErrInvalid
		}
		h := crc32.NewIEEE()
		h.Write(b[:36])
		h.Write([]byte{0, 0, 0, 0})
		h.Write(b[40:])
		if le.Uint32(b[36:]) != h.Sum32() {
			return ErrInvalid
		}
	case strings.HasSuffix(name, ".bin"):
		if len(b) < 16 || v.bin != "" {
			return ErrInvalid
		}
		v.bin = strings.TrimSuffix(name, ".bin")
		v.size, v.crc = uint32(len(b)), crc32.ChecksumIEEE(b)
	case strings.HasSuffix(name, ".dav"):
		if len(b) < 136 || le.Uint32(b[8:]) < 2 || le.Uint32(b[8:]) > 5 ||
			v.bin != strings.TrimSuffix(name, ".dav") || le.Uint32(b[124:]) != v.size ||
			le.Uint32(b[128:]) != v.crc {
			return ErrInvalid
		}
		if v.paired == nil {
			v.paired = map[string]bool{}
		}
		v.paired[strings.TrimPrefix(v.bin, "scenes/")] = true
		v.bin = ""
	}
	return nil
}
func (v *validation) finish() error {
	if !v.paired[v.start] || v.bin != "" {
		return ErrInvalid
	}
	return nil
}

// Publish accepts the names found by a local conversion tool and rejects
// anything outside the fixed file grammar. The caller publishes the signed
// descriptor last. A failed conversion cannot leave a usable partial batch.
func Publish(names []string, read func(string, int) ([]byte, error), put func(string, []byte) error,
	key ed25519.PrivateKey, issued time.Time, ttl time.Duration) (*Package, error) {
	if len(key) != ed25519.PrivateKeySize || !ed25519.NewKeyFromSeed(key.Seed()).Equal(key) ||
		issued.Unix() <= 0 || ttl <= 0 || ttl%time.Second != 0 || ttl > MaxTTL {
		return nil, ErrUnverified
	}
	if len(names) == 0 || len(names) > 1200 {
		return nil, ErrInvalid
	}
	m := manifest{Issued: issued.Unix(), Expires: issued.Add(ttl).Unix()}
	order := append([]string(nil), names...)
	sort.Strings(order)
	var valid validation
	var buffer bytes.Buffer
	emitted := map[string]bool{}
	flush := func() error {
		var packed bytes.Buffer
		w := zlib.NewWriter(&packed)
		if _, err := w.Write(buffer.Bytes()); err != nil {
			return err
		}
		if err := w.Close(); err != nil {
			return err
		}
		chunk := part{packed.Len(), buffer.Len(), digest(packed.Bytes())}
		if chunk.Size > MaxPart {
			return ErrInvalid
		}
		m.Parts = append(m.Parts, chunk)
		buffer.Reset()
		if emitted[chunk.name()] {
			return nil
		}
		emitted[chunk.name()] = true
		return put(chunk.name(), packed.Bytes())
	}
	total := 0
	for i, name := range order {
		r, _, ok := classify(name)
		if !ok || (i > 0 && order[i-1] == name) {
			return nil, ErrInvalid
		}
		data, err := read(name, r.limit)
		if err != nil {
			return nil, err
		}
		if total+len(data) > MaxBatch || valid.accept(name, data) != nil {
			return nil, ErrInvalid
		}
		total += len(data)
		m.Entries = append(m.Entries, entry{name, len(data), digest(data)})
		for len(data) > 0 {
			n := min(len(data), MaxRaw-buffer.Len())
			buffer.Write(data[:n])
			data = data[n:]
			if buffer.Len() == MaxRaw {
				if err = flush(); err != nil {
					return nil, err
				}
			}
		}
	}
	if err := valid.finish(); err != nil {
		return nil, err
	}
	if buffer.Len() > 0 {
		if err := flush(); err != nil {
			return nil, err
		}
	}
	raw, err := json.Marshal(m)
	if err != nil {
		return nil, err
	}
	body := append([]byte(domain), raw...)
	body = append(body, ed25519.Sign(key, body)...)
	verified, err := Open(body, key.Public().(ed25519.PublicKey), issued)
	if err != nil {
		return nil, err
	}
	if err = put(verified.Name(), body); err != nil {
		return nil, err
	}
	return verified, nil
}

// ReadPart must read only the named flat file. A digest is checked before
// inflation and the plain-text length is bounded independently.
type ReadPart func(name string, limit int) ([]byte, error)

func (p part) decode(read ReadPart) ([]byte, error) {
	b, err := read(p.name(), p.Size)
	if err != nil {
		return nil, errors.Join(ErrPart, err)
	}
	if len(b) != p.Size || digest(b) != p.SHA {
		return nil, ErrPart
	}
	src := bytes.NewReader(b)
	r, err := zlib.NewReader(src)
	if err != nil {
		return nil, ErrInvalid
	}
	raw, err := io.ReadAll(io.LimitReader(r, int64(p.Raw)+1))
	closed := r.Close()
	if err != nil || closed != nil || len(raw) != p.Raw || src.Len() != 0 {
		return nil, ErrInvalid
	}
	return raw, nil
}

// Each checks the logical file hash across part boundaries. A publisher's
// catalog is reconstructed locally and delivered only after every content
// record passed. The receiving station preflights once before USB staging.
func (p *Package) Each(read ReadPart, visit func(Record, []byte) error) error {
	if p == nil || len(p.records) == 0 || read == nil || visit == nil {
		return ErrInvalid
	}
	var valid validation
	var partBytes []byte
	var pos int
	for _, r := range p.records {
		b := make([]byte, r.Bytes())
		for left := b; len(left) > 0; {
			if len(partBytes) == 0 {
				if pos == len(p.meta.Parts) {
					return ErrInvalid
				}
				raw, err := p.meta.Parts[pos].decode(read)
				if err != nil {
					return err
				}
				pos++
				partBytes = raw
			}
			n := copy(left, partBytes)
			left = left[n:]
			partBytes = partBytes[n:]
		}
		if !r.Matches(b) || valid.accept(r.entry.Name, b) != nil {
			return ErrInvalid
		}
		if err := visit(r, b); err != nil {
			return err
		}
	}
	if pos != len(p.meta.Parts) || len(partBytes) != 0 || valid.finish() != nil {
		return ErrInvalid
	}
	catalog := Record{entry: entry{p.ID() + ".idx", len(p.index), digest(p.index)}, index: true}
	return visit(catalog, bytes.Clone(p.index))
}
