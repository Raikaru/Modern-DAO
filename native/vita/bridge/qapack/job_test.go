package qapack

import (
	"bytes"
	"crypto/ed25519"
	"crypto/sha512"
	"encoding/binary"
	"encoding/hex"
	"slices"
	"strings"
	"testing"
	"time"
)

const testBuild = "0123456789abcdef0123456789abcdef"

func testKey(t *testing.T) (ed25519.PublicKey, ed25519.PrivateKey) {
	t.Helper()
	pub, key, err := ed25519.GenerateKey(nil)
	if err != nil {
		t.Fatal(err)
	}
	return pub, key
}

func TestEnvelope(t *testing.T) {
	pub, key := testKey(t)
	app := fixture(t)
	now := time.Unix(1700000000, 0)
	rows := []string{"status", "status", "denerim-tour 960 8 1 1 4 90,0,-1000,0,100,0"}
	data, err := Sign(app, rows, key, now, MaxTTL)
	if err != nil {
		t.Fatal(err)
	}
	j, err := Open(data, pub, now)
	if err != nil {
		t.Fatal(err)
	}
	if !validHex(j.ID, 16) || j.Name() != "qa-"+j.ID+".daq" || j.Build != testBuild ||
		!slices.Equal(rows, j.Commands) || !bytes.Equal(j.VPK, app) || !bytes.Equal(j.Self, testSelf()) ||
		j.Issued != now.Unix() || j.Expires != now.Add(MaxTTL).Unix() {
		t.Fatal("job did not preserve the signed fields")
	}
	hash := sha512.Sum512(j.Self)
	message := append([]byte("DAOQA1-SELF\x00"+testBuild), hash[:]...)
	if len(message) != 108 || !ed25519.Verify(pub, message, j.SelfSignature) {
		t.Fatal("wrong detached handheld signature")
	}
	if j.RunID(-1) != "" || j.RunID(len(rows)) != "" || !validHex(j.RunID(0), 16) || j.RunID(0) == j.RunID(1) {
		t.Fatal("wrong run ID derivation")
	}
	known := Job{ID: testBuild, Commands: rows}
	if known.RunID(0) != "0676452972e48b8970e2026888d943cc" {
		t.Fatal("run ID format changed")
	}
	for _, outside := range []time.Time{now.Add(-time.Second), now.Add(MaxTTL)} {
		if _, err := Open(data, pub, outside); err == nil {
			t.Fatal("accepted non-current job")
		}
	}
	if _, err := Open(data, pub, now.Add(MaxTTL-time.Nanosecond)); err != nil {
		t.Fatal(err)
	}
	cached, err := OpenCached(data, pub, j.ID)
	if err != nil || cached.RunID(0) != j.RunID(0) {
		t.Fatal("retry changed run ID")
	}
	next, err := Sign(app, rows, key, now, MaxTTL)
	if err != nil {
		t.Fatal(err)
	}
	other, err := Open(next, pub, now)
	if err != nil || other.ID == j.ID || other.RunID(0) == j.RunID(0) {
		t.Fatal("publisher reused a job ID")
	}
	for _, id := range []string{"", other.ID, strings.Repeat("0", 32)} {
		if _, err := OpenCached(data, pub, id); err == nil {
			t.Fatal("accepted unrecognized cached job")
		}
	}
	clear(data)
	if !bytes.Equal(j.VPK, app) || !ed25519.Verify(pub, message, j.SelfSignature) {
		t.Fatal("job aliases caller buffer")
	}
}

func TestSignatureCoverage(t *testing.T) {
	pub, key := testKey(t)
	other, _ := testKey(t)
	now := time.Unix(1700000000, 0)
	data, err := Sign(fixture(t), []string{"status"}, key, now, time.Minute)
	if err != nil {
		t.Fatal(err)
	}
	for _, k := range []ed25519.PublicKey{nil, pub[:31], other, make([]byte, 32)} {
		if _, err := Open(data, k, now); err == nil {
			t.Fatal("accepted wrong key")
		}
	}
	// Flip one bit in each byte. Even malformed embedded archives must fail
	// authentication before any parsing.
	for i := range data {
		data[i] ^= 1
		_, err := Open(data, pub, now)
		if err == nil || err.Error() != "invalid QA job signature" {
			t.Fatalf("signature did not protect byte %d", i)
		}
		data[i] ^= 1
	}
	for _, d := range [][]byte{nil, data[:len(data)-1], append(data, 0), make([]byte, MaxBytes+1)} {
		if _, err := Open(d, pub, now); err == nil {
			t.Fatal("accepted invalid envelope size")
		}
	}
	const first = len(jobTag)
	for _, change := range []func([]byte){
		func(d []byte) { d[0] = 0 },
		func(d []byte) { clear(d[first : first+16]) },
		func(d []byte) { clear(d[first+16 : first+24]) },
		func(d []byte) {
			binary.LittleEndian.PutUint64(d[first+24:], uint64(now.Add(MaxTTL+time.Second).Unix()))
		},
		func(d []byte) { d[first+32] = 33 },
		func(d []byte) { d[first+33] = 255 },
		func(d []byte) { d[first+35] = '\n' },
		func(d []byte) { d[first+41] ^= 1 },                       // detached signature
		func(d []byte) { d[first+41+ed25519.SignatureSize] ^= 1 }, // VPK
	} {
		body := bytes.Clone(data[:len(data)-ed25519.SignatureSize])
		change(body)
		if _, err := Open(append(body, ed25519.Sign(key, body)...), pub, now); err == nil {
			t.Fatal("accepted signed malformed envelope")
		}
	}
}

func TestLimits(t *testing.T) {
	pub, key := testKey(t)
	parsed, err := ParsePublicKey(hex.EncodeToString(pub))
	if err != nil || !parsed.Equal(pub) {
		t.Fatal("public key hex")
	}
	for _, text := range []string{"", "00", strings.Repeat("0", 64), strings.Repeat("A", 64), strings.Repeat("z", 64)} {
		if _, err := ParsePublicKey(text); err == nil {
			t.Fatal("accepted invalid public key")
		}
	}
	app := fixture(t)
	now := time.Unix(1700000000, 0)
	max := strings.Repeat("a", MaxCommandBytes)
	rows := make([]string, MaxCommands)
	for i := range rows {
		rows[i] = max
	}
	data, err := Sign(app, rows, key, now, time.Second)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := Open(data, pub, now); err != nil {
		t.Fatal(err)
	}
	for _, commands := range [][]string{
		nil, {""}, {" status"}, {"status "}, {"a  b"}, {"a/b"}, {"A"},
		{"a\x00"}, {"a\n"}, {"a\t"}, {"é"}, {max + "a"}, append(rows, "status"),
	} {
		if _, err := Sign(app, commands, key, now, time.Hour); err == nil {
			t.Fatal("accepted invalid command list")
		}
	}
	for _, ttl := range []time.Duration{0, -time.Second, time.Millisecond, MaxTTL + time.Second} {
		if _, err := Sign(app, rows, key, now, ttl); err == nil {
			t.Fatal("accepted invalid lifetime")
		}
	}
	for _, badKey := range []ed25519.PrivateKey{nil, key[:33], make([]byte, 64)} {
		if _, err := Sign(app, rows, badKey, now, time.Hour); err == nil {
			t.Fatal("accepted invalid private key")
		}
	}
}
