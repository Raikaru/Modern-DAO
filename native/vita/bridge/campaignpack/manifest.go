// Package campaignpack describes one private campaign conversion. Game
// content is never accepted by the executable publisher or written to the
// title directory. Signed metadata names typed resources, not USB paths.
package campaignpack

import (
	"bytes"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"regexp"
	"sort"
	"strings"
	"time"
)

const (
	domain      = "DAOQA1-CONTENT\x00"
	IndexHeader = "DAO-CACHE-1\n"
	MaxManifest = 256 << 10
	MaxFile     = 48 << 20
	MaxBatch    = 512 << 20
	MaxPart     = 12 << 20
	MaxRaw      = 10 << 20
	MaxIndex    = 64 << 10
	MaxTTL      = 7 * 24 * time.Hour
)

var (
	ErrInvalid    = errors.New("unrecognized or incomplete campaign data")
	ErrUnverified = errors.New("campaign signature or publication period check failed")
	ErrPart       = errors.New("waiting for matching campaign data parts")
	shortName     = regexp.MustCompile("^[a-z0-9_-]{1,32}$")
	fingerprint   = regexp.MustCompile("^[0-9a-f]{64}$")
)

type entry struct {
	Name string `json:"resource"`
	Size int    `json:"size"`
	SHA  string `json:"sha256"`
}
type part struct {
	Size int    `json:"size"`
	Raw  int    `json:"raw"`
	SHA  string `json:"sha256"`
}
type manifest struct {
	Issued  int64   `json:"issued"`
	Expires int64   `json:"expires"`
	Entries []entry `json:"resources"`
	Parts   []part  `json:"parts"`
}

// Package is immutable after Open. The device only receives a locally
// formatted catalog and resources with verified contents.
type Package struct {
	index   []byte
	records []Record
	meta    manifest
	size    int
}

// Record never accepts caller-selected paths. Iterate with Package.Each.
type Record struct {
	entry  entry
	folder string
	index  bool
}

func (r Record) Folder() string   { return r.folder }
func (r Record) Resource() string { return r.entry.Name }
func (r Record) Name() string {
	_, name, sub := strings.Cut(r.entry.Name, "/")
	if sub {
		return name
	}
	return r.entry.Name
}
func (r Record) Bytes() int { return r.entry.Size }
func (r Record) Matches(b []byte) bool {
	return r.Bytes() == len(b) && digest(b) == r.entry.SHA
}
func (r Record) Catalog() bool  { return r.index }
func (p *Package) ID() string   { return digest(p.index)[:32] }
func (p *Package) Name() string { return "qa-content-" + p.ID() + ".dqi" }
func (p *Package) Count() int   { return len(p.records) }
func (p *Package) Size() int    { return p.size }
func (p *Package) Active(now time.Time) bool {
	return now.Unix() >= p.meta.Issued && now.Unix() < p.meta.Expires
}
func (p *Package) Issued() int64 { return p.meta.Issued }
func (p *Package) PartNames() []string {
	names := make([]string, len(p.meta.Parts))
	for i, part := range p.meta.Parts {
		names[i] = part.name()
	}
	return names
}
func (p part) name() string { return "qa-content-" + p.SHA + ".dqb" }
func digest(b []byte) string {
	sum := sha256.Sum256(b)
	return hex.EncodeToString(sum[:])
}

type rule struct {
	magic    string
	limit    int
	optional bool
}

var rules = map[string]rule{
	"start.txt":    {"DAO-START-1 ", 512, false},
	"core.tlk":     {"GFF V4.0", 32 << 20, false},
	"campaign.tlk": {"GFF V4.0", 32 << 20, false},
	"rules.dvi":    {"DVI", 8 << 20, false},
	"rules.dva":    {"DVA1", 8 << 20, false},
	"rules.dvm":    {"DVM1", 8 << 20, false},
	"rules.dvp":    {"DVP1", 8 << 20, false},
	"rules.dvg":    {"DVG1", MaxFile, false},
	"rules.dvs":    {"DVS1", MaxFile, false},
	"rules.dvc":    {"DVC1", MaxFile, false},
	"rules.dvo":    {"DVO1", 16 << 20, true},
	"rules.dve":    {"DVE1", 16 << 20, true},
}

// Return the only permitted extension for an entry and its grouping.
// Keep collision/graphics pairs together. All worlds share a small
// directory so the handheld needs just one lookup for the area root.
func classify(name string) (rule, string, bool) {
	if r, ok := rules[name]; ok {
		return r, name, true
	}
	prefix, leaf, ok := strings.Cut(name, "/")
	if !ok {
		return rule{}, "", false
	}
	key, ext, ok := strings.Cut(leaf, ".")
	if !ok || !shortName.MatchString(key) {
		return rule{}, "", false
	}
	switch {
	case prefix == "areas" && ext == "daw":
		return rule{"DAOWORLD", 16 << 20, false}, "areas", true
	case prefix == "scenes" && ext == "dav":
		return rule{"DAOVITA\x00", MaxFile, false}, "scene-" + key, true
	case prefix == "scenes" && ext == "bin":
		return rule{"DCPK\x01\x00\x00\x00", 16 << 20, false}, "scene-" + key, true
	case prefix == "scenes" && ext == "dpl":
		return rule{"DPL1", 4 << 20, false}, "scene-" + key, true
	}
	return rule{}, "", false
}

func (m manifest) compile() (*Package, error) {
	if len(m.Entries) == 0 || len(m.Entries) > 1200 || len(m.Parts) == 0 ||
		len(m.Parts) > 1+MaxBatch/MaxRaw {
		return nil, ErrInvalid
	}
	p := &Package{meta: m}
	groups := map[string][]entry{}
	var last string
	set := make(map[string]bool)
	for _, file := range m.Entries {
		r, label, ok := classify(file.Name)
		if !ok || file.Name <= last || file.Size < len(r.magic)+4 || file.Size > r.limit ||
			file.Size > MaxBatch-p.size || !fingerprint.MatchString(file.SHA) {
			return nil, ErrInvalid
		}
		last = file.Name
		set[file.Name] = true
		p.size += file.Size
		groups[label] = append(groups[label], file)
	}
	for name, r := range rules {
		if !r.optional && !set[name] {
			return nil, ErrInvalid
		}
	}
	total := 0
	for i, chunk := range m.Parts {
		if chunk.Size < 1 || chunk.Size > MaxPart || !fingerprint.MatchString(chunk.SHA) ||
			chunk.Raw <= 0 || chunk.Raw > MaxRaw || (i < len(m.Parts)-1 && chunk.Raw != MaxRaw) ||
			chunk.Raw > MaxBatch-total {
			return nil, ErrInvalid
		}
		total += chunk.Raw
	}
	if total != p.size {
		return nil, ErrInvalid
	}
	labels := make([]string, 0, len(groups))
	for label := range groups {
		labels = append(labels, label)
	}
	sort.Strings(labels)
	var index bytes.Buffer
	index.WriteString(IndexHeader)
	roots := make(map[string]string)
	scenes := 0
	for _, label := range labels {
		entries := groups[label]
		if strings.HasPrefix(label, "scene-") {
			id := strings.TrimPrefix(label, "scene-")
			if len(entries) < 2 || len(entries) > 3 || !set["areas/"+id+".daw"] ||
				!set["scenes/"+id+".dav"] || !set["scenes/"+id+".bin"] {
				return nil, ErrInvalid
			}
			scenes++
		}
		h := sha256.New()
		for _, e := range entries {
			fmt.Fprintf(h, "%s %d %s\n", e.Name, e.Size, e.SHA)
		}
		roots[label] = hex.EncodeToString(h.Sum(nil))
		fmt.Fprintf(&index, "%s %s\n", label, roots[label])
	}
	if scenes < 1 || scenes > 256 || index.Len() > MaxIndex {
		return nil, ErrInvalid
	}
	p.index = index.Bytes()
	for _, file := range m.Entries {
		_, label, _ := classify(file.Name)
		p.records = append(p.records, Record{entry: file, folder: roots[label]})
	}
	return p, nil
}

// Open authenticates the entire descriptor before parsing any names or
// sizes. The independent domain keeps this separate from executable jobs.
func Open(b []byte, key ed25519.PublicKey, now time.Time) (*Package, error) {
	if len(b) > MaxManifest || len(b) <= len(domain)+ed25519.SignatureSize ||
		len(key) != ed25519.PublicKeySize || bytes.Equal(key, make([]byte, len(key))) {
		return nil, ErrUnverified
	}
	end := len(b) - ed25519.SignatureSize
	if !ed25519.Verify(key, b[:end], b[end:]) || !bytes.HasPrefix(b, []byte(domain)) {
		return nil, ErrUnverified
	}
	var m manifest
	raw := b[len(domain):end]
	if json.Unmarshal(raw, &m) != nil {
		return nil, ErrInvalid
	}
	canonical, err := json.Marshal(m)
	if err != nil || !bytes.Equal(canonical, raw) {
		return nil, ErrInvalid
	}
	if m.Issued <= 0 || m.Expires <= m.Issued || m.Expires-m.Issued > int64(MaxTTL/time.Second) ||
		now.Unix() < m.Issued || now.Unix() >= m.Expires {
		return nil, ErrUnverified
	}
	return m.compile()
}
