//go:build lab && linux

package main

// Integration checks run only with the explicit local fixture tree built
// from source. No binary received from the inbox is executable on the host.

import (
	"archive/zip"
	"bufio"
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"image/png"
	"io"
	"net/netip"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"dao.local/vita/bridge/qapack"
)

const (
	appRoot = "ux0:app/DAOQA0001"
	appSelf = appRoot + "/eboot.bin"
	appSFO  = appRoot + "/sce_sys/param.sfo"
	box     = "ux0:data/dao-trail-qa"
)

type fixtureLab struct {
	*testing.T
	m                 *labMachine
	d                 companion
	dir, root, assets string
	key               ed25519.PrivateKey
	a, b              *qapack.Job
	clock             time.Time
}

func mustLab(t *testing.T, err error) {
	t.Helper()
	if err != nil {
		t.Fatal(err)
	}
}
func getLab(t *testing.T, file string) []byte {
	t.Helper()
	data, err := os.ReadFile(file)
	mustLab(t, err)
	return data
}
func putLab(t *testing.T, path string, b []byte) {
	t.Helper()
	mustLab(t, os.MkdirAll(filepath.Dir(path), 0700))
	mustLab(t, os.WriteFile(path, b, 0600))
}
func (l *fixtureLab) file(name string) string   { return filepath.Join(l.dir, name) }
func (l *fixtureLab) put(name string, b []byte) { l.Helper(); putLab(l.T, l.file(name), b) }
func (l *fixtureLab) remove(name string)        { l.Helper(); mustLab(l.T, os.Remove(l.file(name))) }
func (l *fixtureLab) get(name string) []byte    { l.Helper(); return getLab(l.T, l.file(name)) }
func (l *fixtureLab) exists(name string) bool {
	_, err := os.Lstat(l.file(name))
	return err == nil
}
func (l *fixtureLab) sign(vpk []byte, issued time.Time, commands ...string) (*qapack.Job, []byte) {
	l.Helper()
	raw, err := qapack.Sign(vpk, commands, l.key, issued, time.Hour)
	mustLab(l.T, err)
	j, err := qapack.Open(raw, l.m.pub, issued)
	mustLab(l.T, err)
	return j, raw
}
func (l *fixtureLab) state() *labState {
	l.Helper()
	s, err := l.m.load()
	mustLab(l.T, err)
	return s
}
func (l *fixtureLab) step() {
	l.Helper()
	_, err := l.m.step(l.Context())
	mustLab(l.T, err)
}
func (l *fixtureLab) runHost(j *qapack.Job) {
	l.Helper()
	if !l.exists("launch") || !l.exists("in-use") || !bytes.Equal(l.get(appSelf), j.Self) {
		l.Fatal("incorrect title, launch or build")
	}
	variant := "a-host"
	if j.Build == l.b.Build {
		variant = "b-host"
	} else if j.Build != l.a.Build {
		l.Fatal("unknown host build")
	}
	ctx, cancel := context.WithTimeout(l.Context(), 3*time.Minute)
	defer cancel()
	proc := exec.CommandContext(ctx, filepath.Join(l.root, variant, "dao_area_host"), l.assets, "--qa", l.file(box))
	proc.Dir = l.dir
	output, err := proc.CombinedOutput()
	if err != nil {
		l.Fatalf("local host mailbox exited %v %.100s", err, output)
	}
	if !l.exists(box+"/done.txt") || l.exists(box+"/request.txt") {
		l.Fatal("missing receipt or unconsumed request")
	}
	l.remove("launch")
	l.remove("in-use")
}
func (l *fixtureLab) summary(j *qapack.Job) jobReport {
	l.Helper()
	_, err := checkEvidence(l.m.mount, "host", j.ID, j)
	mustLab(l.T, err)
	var r jobReport
	mustLab(l.T, json.Unmarshal(getLab(l.T, filepath.Join(l.m.mount, "qa-"+j.ID+"-summary.json")), &r))
	if r.Platform != "host" || r.Job != j.ID || r.Build != j.Build || r.SHA256 != hexDigest(j.Self) {
		l.Fatal("incorrect report identity")
	}
	for _, v := range r.Runs {
		if v.File == "" {
			continue
		}
		data := getLab(l.T, filepath.Join(l.m.mount, v.File))
		if v.Hash != hexDigest(data) {
			l.Fatal("wrong result digest")
		}
		if strings.HasSuffix(v.File, ".png") {
			config, err := png.DecodeConfig(bytes.NewReader(data))
			mustLab(l.T, err)
			if config.Width != 960 || config.Height != 544 {
				l.Fatal("bad capture size")
			}
		}
	}
	return r
}

func newFixture(t *testing.T) *fixtureLab {
	t.Helper()
	root, assets := os.Getenv("TRAIL_LAB_FIXTURES"), os.Getenv("TRAIL_LAB_PACKS")
	if root == "" {
		t.Skip("build the optional localhost VitaCompanion fixture")
	}
	if !filepath.IsAbs(root) || !filepath.IsAbs(assets) {
		t.Fatal("provide absolute local build and area pack paths")
	}
	l := &fixtureLab{T: t, dir: t.TempDir(), root: root, assets: assets, clock: time.Now()}
	l.key = ed25519.NewKeyFromSeed(getLab(t, filepath.Join(root, "fixtures/debug.seed")))
	l.m = &labMachine{root: t.TempDir(), mount: t.TempDir(), platform: "host", pub: l.key.Public().(ed25519.PublicKey),
		now: func() time.Time { return l.clock }, progress: func(string) {}}
	putLab(t, filepath.Join(l.m.mount, "DAO-VITA-1.txt"), []byte(marker+"\n"))
	l.a, _ = l.sign(getLab(t, filepath.Join(root, "a-vita/dao-qa.vpk")), l.clock, "status", "forest-physics", "forest-walk")
	l.b, _ = l.sign(getLab(t, filepath.Join(root, "b-vita/dao-qa.vpk")), l.clock, "status", "denerim-physics", "ruins-walk")
	l.m.factory = l.a
	l.put("loopback-only", nil)
	rand.Read(l.d.key[:])
	l.put(box+"/pair.bin", l.d.key[:])
	l.put(appSelf, l.a.Self)
	z, err := zip.NewReader(bytes.NewReader(l.a.VPK), int64(len(l.a.VPK)))
	mustLab(t, err)
	sfo, err := z.Open("sce_sys/param.sfo")
	mustLab(t, err)
	data, err := io.ReadAll(sfo)
	mustLab(t, err)
	mustLab(t, sfo.Close())
	l.put(appSFO, data)
	for _, a := range areaNames {
		for _, suffix := range []string{".dav", ".bin"} {
			l.put("ux0:data/dao-area/"+a+suffix, make([]byte, 32))
		}
	}
	if os.Getenv("TRAIL_LAB_STOCK") == "1" {
		l.startStock()
		return l
	}
	if os.Getenv("TRAIL_LAB_USB") == "1" {
		l.startTestUSB()
		return l
	}
	// Local test key only. Its public half was pinned in the adapter at build time.
	cmd := exec.CommandContext(t.Context(), filepath.Join(root, "vc-host/trailcompanion"))
	cmd.Dir = l.dir
	cmd.Stderr = os.Stderr
	out, err := cmd.StdoutPipe()
	mustLab(t, err)
	mustLab(t, cmd.Start())
	t.Cleanup(func() { cmd.Process.Kill(); cmd.Wait() })
	line, err := bufio.NewReader(out).ReadString('\n')
	mustLab(t, err)
	l.d.endpoint = netip.MustParseAddrPort("127.0.0.1:" + strings.TrimSpace(line))
	l.m.dev = l.d
	return l
}

func TestLoopbackTransfer(t *testing.T) {
	l := newFixture(t)
	ctx := t.Context()
	flags, err := l.d.check(ctx)
	mustLab(t, err)
	if flags != hasTitle|hasPacks|hasPower {
		t.Fatal("bad initial status", flags)
	}
	if l.m.usb {
		l.usbNote("VERIFIED 00000000")
	} else if string(l.get(box+"/link-state.txt")) != "DAO-LINK-02 VERIFIED 00000000\n" {
		t.Fatal("missing local link confirmation")
	}
	wrong := l.d
	wrong.key[15] ^= 1
	if _, err := wrong.check(ctx); err == nil {
		t.Fatal("wrong pairing accepted")
	}
	if l.m.usb {
		l.usbNote("RECORD 00000000")
		l.put("battery-low", nil)
	} else if string(l.get(box+"/link-state.txt")) != "DAO-LINK-02 RECORD 00000000\n" {
		t.Fatal("missing local record error")
	}
	for name, code := range map[string]responseCode{"on-battery": powerRequired, "in-use": occupied, box + "/paused.txt": ownerPaused} {
		l.put(name, nil)
		if err := l.d.ensure(ctx, l.b); err != code {
			t.Fatal(name, err)
		}
		l.remove(name)
	}
	l.remove("ux0:data/dao-area/ruins.dav")
	if err := l.d.ensure(ctx, l.a); err != noPacks {
		t.Fatal(err)
	}
	l.put("ux0:data/dao-area/ruins.dav", make([]byte, 32))
	sfo := l.get(appSFO)
	l.put(appSFO, []byte("wrong test title"))
	if err := l.d.ensure(ctx, l.b); err != rejected {
		t.Fatal("SFO pin", err)
	}
	l.put(appSFO, sfo)
	broken := *l.b
	broken.SelfSignature = bytes.Clone(broken.SelfSignature)
	broken.SelfSignature[1] ^= 1
	if err := l.d.ensure(ctx, &broken); err != rejected {
		t.Fatal("signature pin", err)
	}
	c, err := l.d.call(ctx, ensureLab, certificate(l.b))
	mustLab(t, err)
	if err := c.result(); err != sendBuild {
		t.Fatal(err)
	}
	mustLab(t, c.send(l.b.Self[:4096]))
	c.close() // disconnect mid-upload
	_, err = l.d.check(ctx)
	mustLab(t, err)
	if !bytes.Equal(l.get(appSelf), l.a.Self) || l.exists(appRoot+"/qa-incoming.bin") {
		t.Fatal("partial upload installed")
	}
	mustLab(t, os.Rename(l.file(appSelf), l.file(appRoot+"/qa-previous.bin")))
	mustLab(t, l.d.ensure(ctx, l.a))
	if !bytes.Equal(l.get(appSelf), l.a.Self) {
		t.Fatal("interrupted rename was not repaired")
	}
	mustLab(t, l.d.ensure(ctx, l.b))
	if !bytes.Equal(l.get(appSelf), l.b.Self) || !bytes.Equal(l.get(appRoot+"/qa-previous.bin"), l.a.Self) {
		t.Fatal("wrong update")
	}
	task := qaTask{l.a, l.a.RunID(0), "status"}
	if err := l.d.play(ctx, task); err != notStaged {
		t.Fatal("started wrong build", err)
	}
	task = qaTask{l.b, l.b.RunID(0), "status"}
	l.put("refuse-launch", nil)
	if err := l.d.play(ctx, task); err != launchFailed || l.exists(box+"/request.txt") {
		t.Fatal("failed launch left a request", err)
	}
	l.remove("refuse-launch")
	mustLab(t, l.d.play(ctx, task))
	mustLab(t, l.d.play(ctx, task))
	if err := l.d.cancelRun(ctx, l.a.ID); err != rejected || l.exists("cancelled") {
		t.Fatal("unrelated cancellation")
	}
	l.put(box+"/stage.bin", []byte{'T', 1, 7, 1, 60})
	obs, err := l.d.collect(ctx, task)
	mustLab(t, err)
	if !obs.running || obs.stage[4] != 60 {
		t.Fatal("missing checkpoint")
	}
	l.put(box+"/paused.txt", nil)
	if _, err = l.d.collect(ctx, task); err != ownerPaused {
		t.Fatal("owner pause ignored")
	}
	mustLab(t, l.d.unpause(ctx))
	l.runHost(l.b)
	mustLab(t, l.d.play(ctx, task))
	obs, err = l.d.collect(ctx, task)
	mustLab(t, err)
	if _, failed, err := areaResponse(obs.data, task.id, "status", "host"); err != nil || failed || l.exists("launch") {
		t.Fatal("lost or repeated task", err)
	}
	l.put(box+"/done.txt", []byte(fmt.Sprintf("DAOQA1 %s %s vita %d\n", task.id, l.b.Build, len(obs.data))))
	if _, err = l.d.collect(ctx, task); err != badPacket {
		t.Fatal("host reported as Vita", err)
	}
	mustLab(t, l.d.ensure(ctx, l.a))
}

// Drop the launch response once, after the device has committed the ID.
type lostAck struct{ companion }

func (l lostAck) play(ctx context.Context, t qaTask) error {
	if err := l.companion.play(ctx, t); err != nil {
		return err
	}
	return io.ErrUnexpectedEOF
}

func (l *fixtureLab) complete(j *qapack.Job) {
	l.Helper()
	l.step()
	for i := range j.Commands {
		l.step()
		if state := l.state(); state.Current == nil || state.Current.Row != i || state.Current.Recovery {
			l.Fatal("unexpected scheduler transition")
		}
		l.runHost(j)
		l.step()
	}
	mustLab(l.T, l.m.flush(l.Context()))
	if r := l.summary(j); r.Result != "pass" || len(r.Runs) != len(j.Commands) {
		l.Fatal("incomplete test", r)
	}
}

func TestLoopbackWorkflow(t *testing.T) {
	l := newFixture(t)
	ctx := t.Context()
	l.m.probe = l.b
	l.step()
	l.m.dev = lostAck{l.d}
	if _, err := l.m.step(ctx); err != io.ErrUnexpectedEOF {
		t.Fatal("did not lose launch ACK", err)
	}
	l.m.dev = l.d
	l.m.cache = nil // a fresh process reads only the on-disk state
	l.step()
	l.runHost(l.a)
	markerFile := filepath.Join(l.m.mount, "DAO-VITA-1.txt")
	mustLab(t, os.Rename(markerFile, markerFile+".offline"))
	l.step()
	for range l.a.Commands[1:] {
		l.step()
		l.runHost(l.a)
		l.step()
	}
	if err := l.m.flush(ctx); err != syncOffline || !l.state().Ready {
		t.Fatal("offline spool", err)
	}
	mustLab(t, os.Rename(markerFile+".offline", markerFile))
	mustLab(t, l.m.flush(ctx))
	if r := l.summary(l.a); r.Result != "pass" || len(r.Runs) != 3 {
		t.Fatal("first launch", r)
	}
	l.complete(l.b)
	if l.state().Good != l.b.ID || !bytes.Equal(l.get(appSelf), l.b.Self) {
		t.Fatal("second build not installed")
	}
	j, raw := l.sign(l.a.VPK, l.clock, "ruins-render", "denerim-photo "+samplePlan)
	file := filepath.Join(l.m.mount, j.Name())
	putLab(t, file, raw[:len(raw)/2])
	l.step()
	if l.state().Current != nil {
		t.Fatal("accepted a partial file")
	}
	putLab(t, file, raw)
	l.complete(j)
	l.m.cache = nil
	l.step()
	if s := l.state(); s.Current != nil || s.Good != j.ID || len(s.Completed) != 3 {
		t.Fatal("duplicate job", s)
	}
	t.Log("verified baseline, installed update, fixed and recorded captures, physics CSV, rendering CSV and inbox deduplication")
}

func TestLoopbackCrashRecovery(t *testing.T) {
	l := newFixture(t)
	ctx := t.Context()
	l.complete(l.a)
	bad, raw := l.sign(l.b.VPK, l.clock, "status", "forest-physics")
	putLab(t, filepath.Join(l.m.mount, bad.Name()), raw)
	l.step()
	l.step()
	l.put(box+"/stage.bin", []byte{'T', 1, 7, 2, 62})
	l.step()
	l.remove("launch")
	l.remove("in-use") // title exited before its receipt
	l.clock = l.clock.Add(launchGrace)
	l.step()
	if !l.exists("cancelled") || !l.state().Current.Recovery {
		t.Fatal("missing crash detection")
	}
	l.step()
	l.runHost(l.a)
	l.step()
	mustLab(t, l.m.flush(ctx))
	report := l.summary(bad)
	if report.Result != "interrupted" || report.Rollback == nil || report.Rollback.Result != "pass" ||
		report.Rollback.Build != l.a.Build || len(report.Runs) != 1 || report.Runs[0].Stage[2] != 62 ||
		l.state().Good != l.a.ID || l.state().Hold {
		t.Fatal("failed recovery", report)
	}
	l.remove("cancelled")
	hung, raw := l.sign(l.b.VPK, l.clock, "status")
	putLab(t, filepath.Join(l.m.mount, hung.Name()), raw)
	l.step()
	l.step()
	l.clock = l.clock.Add(runBudget)
	l.step()
	if !l.exists("cancelled") || l.exists("in-use") {
		t.Fatal("watchdog did not stop the test")
	}
	l.put("refuse-launch", nil)
	l.step()
	mustLab(t, l.m.flush(ctx))
	report = l.summary(hung)
	if report.Result != "timeout" || report.Rollback == nil || report.Rollback.Result != "start-failed" ||
		!l.state().Hold || l.state().Good != l.a.ID {
		t.Fatal("missing recovery stop", report)
	}
	if _, err := l.m.step(ctx); err != holdTests {
		t.Fatal("system continued after failed rollback", err)
	}
	l.remove("refuse-launch")
	mustLab(t, l.m.resume(ctx))
	l.step()
	if l.state().Current.Report.ID == l.a.ID || l.state().Current.Report.Job != l.a.ID {
		t.Fatal("unsafe startup retry")
	}
	t.Log("saved checkpoint, restored original build, triggered bounded hang timeout, halted on failed recovery")
}

func TestLoopbackQueueValidation(t *testing.T) {
	l := newFixture(t)
	ctx := t.Context()
	l.complete(l.a)
	stale, raw := l.sign(l.b.VPK, l.clock.Add(-time.Hour*3), "status")
	putLab(t, filepath.Join(l.m.mount, stale.Name()), raw)
	bad, raw := l.sign(l.b.VPK, l.clock, "status", "forest-unsupported")
	putLab(t, filepath.Join(l.m.mount, bad.Name()), raw)
	future, raw := l.sign(l.b.VPK, l.clock.Add(8*time.Hour), "status")
	putLab(t, filepath.Join(l.m.mount, future.Name()), raw)
	j, raw := l.sign(l.b.VPK, l.clock, "status", "ruins-physics")
	putLab(t, filepath.Join(l.m.mount, "qa-"+sampleID+".daq"), raw)
	invalid := bytes.Clone(raw)
	invalid[len(invalid)-5] ^= 1
	putLab(t, filepath.Join(l.m.mount, j.Name()), invalid)
	l.step()
	if l.state().Current != nil || l.exists("launch") {
		t.Fatal("accepted stale, future, malformed, mismatched or unsigned job")
	}
	putLab(t, filepath.Join(l.m.mount, j.Name()), raw)
	l.step()
	l.step()
	l.runHost(l.b)
	l.step()
	l.clock = l.clock.Add(2 * time.Hour)
	l.step()
	if !l.state().Current.Recovery || l.exists("launch") {
		t.Fatal("dispatched after expiry")
	}
	l.step()
	l.runHost(l.a)
	l.step()
	mustLab(t, l.m.flush(ctx))
	if l.summary(j).Result != "expired" {
		t.Fatal("expiry not reported")
	}
	stop, raw := l.sign(l.b.VPK, l.clock, "forest-walk")
	putLab(t, filepath.Join(l.m.mount, stop.Name()), raw)
	l.step()
	l.step()
	l.put(box+"/paused.txt", []byte("PAUSED\n"))
	if _, err := l.m.step(ctx); err != ownerPaused {
		t.Fatal("ignored local stop")
	}
	mustLab(t, l.m.resume(ctx))
	l.step()
	l.step()
	l.runHost(l.a)
	l.step()
	mustLab(t, l.m.flush(ctx))
	if l.summary(stop).Result != "owner-stop" {
		t.Fatal("owner stop lost")
	}
}

func TestLoopbackFullTour(t *testing.T) {
	if os.Getenv("TRAIL_LAB_LONG") != "1" {
		t.Skip("set TRAIL_LAB_LONG=1 to include a timed 1800-frame recording")
	}
	l := newFixture(t)
	l.complete(l.a)
	trial, raw := l.sign(l.b.VPK, l.clock, "denerim-tour "+samplePlan)
	putLab(t, filepath.Join(l.m.mount, trial.Name()), raw)
	l.complete(trial)
}

func TestLoopbackRclone(t *testing.T) {
	if os.Getenv("TRAIL_LAB_RCLONE") != "1" {
		t.Skip("optional rclone local backend test")
	}
	l := newFixture(t)
	l.complete(l.a)
	replica := t.TempDir()
	syncFiles := func(src, dest string) {
		t.Helper()
		// The local backend needs neither a remote configuration nor a login.
		cmd := exec.CommandContext(t.Context(), "rclone", "copy", "--config", os.DevNull,
			"--no-traverse", "--include", "qa-*", src, dest)
		if out, err := cmd.CombinedOutput(); err != nil {
			t.Fatalf("rclone %v %.200s", err, out)
		}
	}
	j, raw := l.sign(l.b.VPK, l.clock, "denerim-physics", "forest-walk")
	putLab(t, filepath.Join(replica, j.Name()), raw)
	syncFiles(replica, l.m.mount)
	l.complete(j)
	syncFiles(l.m.mount, replica)
	l.m.mount = replica
	r := l.summary(j)
	if r.Result != "pass" || len(r.Runs) != 2 {
		t.Fatal("round trip failed")
	}
	t.Log("local rclone copy verified signed build, measurements, capture and digests")
}

func TestLoopbackReleaseKit(t *testing.T) {
	kitPath := os.Getenv("TRAIL_LAB_KIT")
	if kitPath == "" {
		t.Skip("requires the exact local release kit and a matching loopback adapter")
	}
	l := newFixture(t)
	kit, err := openKit(kitPath)
	mustLab(t, err)
	if !bytes.Equal(l.a.Self, kit.base.Self) || !bytes.Equal(l.b.Self, kit.probe.Self) {
		t.Fatal("local builds and kit differ")
	}
	l.m.factory, l.m.probe, l.m.pub = kit.base, kit.probe, kit.pub
	var queued *qapack.Job
	if candidate := os.Getenv("TRAIL_LAB_ACCEPTANCE"); candidate != "" {
		// Rehearse the precise submitted job without running any downloaded
		// code. The fixture only has host binaries for these two builds.
		raw, err := readSmall(candidate, qapack.MaxBytes)
		mustLab(t, err)
		queued, err = qapack.Open(raw, kit.pub, l.clock)
		mustLab(t, err)
		presets := getLab(t, "../companion/presets/acceptance.txt")
		if queued.Name() != filepath.Base(candidate) || !bytes.Equal(queued.Self, kit.base.Self) ||
			strings.Join(queued.Commands, "\n")+"\n" != string(presets) {
			t.Fatal("expected the exact baseline acceptance job")
		}
		// An early arrival in the local inbox must wait for both startup
		// batches. Check that the response remains tied to the submitted ID.
		putLab(t, filepath.Join(l.m.mount, queued.Name()), raw)
	}
	l.complete(kit.base)
	l.complete(kit.probe)
	if queued != nil {
		l.complete(queued)
		l.step()
		s := l.state()
		if s.Current != nil || s.Good != queued.ID || s.Hold || !s.Ready || len(s.Completed) != 3 {
			t.Fatal("unexpected state following the queued job")
		}
		mustLab(t, checkSetup(io.Discard, l.m.mount, "host", kit.base, kit.probe, "", "", l.m.usb))
		t.Log("two starter batches preceded the exact four-request inbox job, simulation only")
		return
	}
	l.step()
	if s := l.state(); s.Current != nil || s.Good != kit.probe.ID || s.Hold || !s.Ready {
		t.Fatal("not ready after update")
	}
	mustLab(t, checkSetup(io.Discard, l.m.mount, "host", kit.base, kit.probe, "", "", l.m.usb))
	t.Log("six startup tasks passed using the final signed jobs, simulation only")
}

func TestLoopbackSetupEvidence(t *testing.T) {
	l := newFixture(t)
	local := t.TempDir()
	first, a := l.sign(l.a.VPK, l.clock, l.a.Commands...)
	second, b := l.sign(l.b.VPK, l.clock, l.b.Commands...)
	l.m.factory, l.m.probe = first, second
	firstFile, secondFile := filepath.Join(local, first.Name()), filepath.Join(local, second.Name())
	putLab(t, firstFile, a)
	putLab(t, secondFile, b)
	args := []string{"setup", "-pub", hex.EncodeToString(l.m.pub), "-baseline", firstFile, "-update", secondFile, "-reports", l.m.mount}
	host := append(append([]string(nil), args...), "-platform", "host")
	mustFail := func(args []string) {
		t.Helper()
		if err := checkFiles(io.Discard, args); err == nil {
			t.Fatal("accepted incomplete or mismatched setup")
		}
	}
	mustFail(host)
	l.complete(first)
	mustFail(host)
	l.complete(second)
	mustFail(args) // host results must never pass the hardware check
	var buf bytes.Buffer
	mustLab(t, checkFiles(&buf, host))
	if !strings.Contains(buf.String(), "setup passed with two distinct signed builds") {
		t.Fatal("missing setup summary")
	}
	if checkSetup(io.Discard, l.m.mount, "host", first, first, "", "", false) == nil ||
		checkSetup(io.Discard, l.m.mount, "host", second, first, "", "", false) == nil {
		t.Fatal("accepted an invalid pair")
	}
	mustFail(append(host, "-update-receipt", first.ID))
	link := filepath.Join(l.m.mount, "qa-"+first.ID+"-linked.json")
	raw := getLab(t, link)
	usb := append(append([]string(nil), host...), "-usb")
	stock := append(append([]string(nil), host...), "-vcusb")
	mustFail(append(usb, "-vcusb"))
	_, usingStock := l.m.dev.(*vcDevice)
	if !usingStock {
		mustFail(stock)
	}
	if usingStock {
		mustFail(usb)
		mustLab(t, checkFiles(io.Discard, stock))
		for field, wrong := range map[string]any{
			"version": "1.12", "station": false, "transport": "usb",
			"external_power": true, "battery_reserve": true, "power_policy": "unknown",
		} {
			var receipt map[string]any
			mustLab(t, json.Unmarshal(raw, &receipt))
			receipt[field] = wrong
			modified, err := json.Marshal(receipt)
			mustLab(t, err)
			putLab(t, link, modified)
			mustFail(stock)
		}
		putLab(t, link, raw)
		for _, kind := range []string{"usb-staged", "usb-area-checked"} {
			name := filepath.Join(l.m.mount, "qa-"+first.ID+"-"+kind+".json")
			data := getLab(t, name)
			mustLab(t, os.Remove(name))
			mustFail(stock)
			putLab(t, name, data)
		}
		mustLab(t, checkFiles(io.Discard, stock))
	} else if l.m.usb {
		mustLab(t, checkFiles(io.Discard, usb))
		for _, kind := range []string{"usb-staged", "usb-linked"} {
			name := filepath.Join(l.m.mount, "qa-"+first.ID+"-"+kind+".json")
			record := getLab(t, name)
			mustLab(t, os.Remove(name))
			mustFail(usb)
			putLab(t, name, bytes.Replace(record, []byte(`"usb"`), []byte(`"wifi"`), 1))
			mustFail(usb)
			putLab(t, name, bytes.Replace(record, []byte(`"host"`), []byte(`"vita"`), 1))
			mustFail(usb)
			putLab(t, name, record)
		}
		putLab(t, link, []byte(`{"platform":"host","step":"linked","external_power":true,"title":true,"area_files":true}`))
		mustFail(usb)
		var status map[string]any
		mustLab(t, json.Unmarshal(raw, &status))
		status["external_power"], status["battery_reserve"] = true, true
		inconsistent, err := json.Marshal(status)
		mustLab(t, err)
		putLab(t, link, inconsistent)
		mustFail(usb)
		delete(status, "battery_reserve")
		incomplete, err := json.Marshal(status)
		mustLab(t, err)
		putLab(t, link, incomplete)
		mustFail(usb)
		putLab(t, link, raw)
		mustLab(t, checkFiles(io.Discard, usb))
	} else {
		mustFail(usb)
	}
	mustLab(t, os.Remove(link))
	putLab(t, filepath.Join(l.m.mount, "qa-link-0000000000000000.json"), []byte("{\"link\":\"refused\"}\n"))
	mustFail(host)
	putLab(t, link, []byte("{\"platform\":\"host\",\"step\":\"linked\"}\n"))
	mustFail(host)
	putLab(t, link, raw)
	result := l.summary(second)
	path := filepath.Join(l.m.mount, "qa-"+second.ID+"-summary.json")
	original := getLab(t, path)
	result.Runs[0].Started = result.Finished + 1
	altered, err := json.Marshal(result)
	mustLab(t, err)
	putLab(t, path, altered)
	mustFail(host)
	putLab(t, path, original)
	mustLab(t, os.Remove(filepath.Join(l.m.mount, result.Runs[2].File)))
	mustFail(host)
}

func TestLoopbackEvidence(t *testing.T) {
	l := newFixture(t)
	l.complete(l.a)
	j, raw := l.sign(l.b.VPK, l.clock, "denerim-physics", "forest-photo "+samplePlan)
	file := filepath.Join(l.m.mount, j.Name())
	putLab(t, file, raw)
	l.complete(j)
	args := []string{"-job", file, "-id", j.ID, "-pub", hex.EncodeToString(l.m.pub), "-reports", l.m.mount}
	if err := checkFiles(io.Discard, args); err == nil {
		t.Fatal("accepted host output as a Vita")
	}
	args = append(args, "-platform", "host")
	var result bytes.Buffer
	plans := filepath.Join(t.TempDir(), "requests")
	mustLab(t, checkFiles(&result, append(args, "-plans", plans)))
	if got := string(getLab(t, filepath.Join(plans, "area-request-"+j.RunID(1)+"-forest-photo.txt"))); got != "DAOV1 "+j.RunID(1)+" forest-photo "+samplePlan+"\n" {
		t.Fatal("recording mismatch")
	}
	if !strings.Contains(result.String(), "2/2 tests  pass") {
		t.Fatal("no verified summary")
	}
	r := l.summary(j)
	picture := filepath.Join(l.m.mount, r.Runs[1].File)
	original := getLab(t, picture)
	putLab(t, picture, original[:64])
	if err := checkFiles(io.Discard, args); err == nil {
		t.Fatal("accepted a truncated image")
	}
	putLab(t, picture, original)
	mutate := func(r jobReport) {
		b, err := json.Marshal(r)
		mustLab(t, err)
		putLab(t, filepath.Join(l.m.mount, "qa-"+j.ID+"-summary.json"), b)
		if err := checkFiles(io.Discard, args); err == nil {
			t.Fatal("accepted altered results")
		}
	}
	changed := r
	changed.Runs = changed.Runs[:1]
	mutate(changed)
	r.Runs[0].File = "../unexpected"
	mutate(r)
}

// Test the same acceptance batch a developer can submit after commissioning.
// This fixture uses only its disposable signer and private host data.
func TestLoopbackAcceptance(t *testing.T) {
	if os.Getenv("TRAIL_LAB_LONG") != "1" {
		t.Skip("opt in to a second timed 1800-frame walk")
	}
	l := newFixture(t)
	l.complete(l.a)
	lines := string(getLab(t, "../companion/presets/acceptance.txt"))
	job, raw := l.sign(l.b.VPK, l.clock, strings.Split(strings.TrimSuffix(lines, "\n"), "\n")...)
	name := filepath.Join(l.m.mount, job.Name())
	putLab(t, name, raw)
	l.complete(job)
	plans := filepath.Join(t.TempDir(), "requests")
	var log bytes.Buffer
	args := []string{"-job", name, "-id", job.ID, "-pub", hex.EncodeToString(l.m.pub), "-reports", l.m.mount, "-platform", "host", "-plans", plans}
	mustLab(t, checkFiles(&log, args))
	r := l.summary(job)
	if len(r.Runs) != 4 || r.Runs[3].Preset != "denerim-tour" {
		t.Fatal("incomplete acceptance batch")
	}
	cmd := exec.CommandContext(t.Context(), "python3", "-B", "../area/pace/report.py", "--source", "desktop",
		"--requests", plans, "--packs", l.assets, filepath.Join(l.m.mount, r.Runs[3].File))
	if out, err := cmd.CombinedOutput(); err != nil {
		t.Fatalf("scoring %v %.320s", err, out)
	}
	t.Log("status, Ruins physics, Denerim photo and Denerim tour verified with the existing pace scorer")
}

// Run the real polling loop at its shipping intervals. Only the OS launch
// callback is simulated. The worker must progress without test-side calls
// to begin, step, flush, resume or any other scheduler operation.
func TestLoopbackUnattended(t *testing.T) {
	if os.Getenv("TRAIL_LAB_LONG") != "1" {
		t.Skip("opt in to the uninterrupted panel worker test")
	}
	l := newFixture(t)
	remote, raw := l.sign(l.a.VPK, l.clock, "status", "denerim-walk")
	l.m.probe = l.b
	l.m.now = time.Now
	ctx, cancel := context.WithTimeout(t.Context(), 2*time.Minute)
	stopped := make(chan struct{})
	go func() { defer close(stopped); l.m.run(ctx) }()
	defer func() { cancel(); <-stopped }()
	tick := time.NewTicker(50 * time.Millisecond)
	defer tick.Stop()
	jobs := []*qapack.Job{l.a, l.b, remote}
	current, index, launches := 0, 0, 0
	for current < len(jobs) {
		select {
		case <-ctx.Done():
			t.Fatalf("worker stopped at batch %d, run %d", current, index)
		case <-tick.C:
		}
		expected := jobs[current]
		if l.exists("launch") {
			if index >= len(expected.Commands) {
				t.Fatal("unexpected extra launch")
			}
			want := "DAOQA1 " + expected.RunID(index) + " " + expected.Build + " " + expected.Commands[index] + "\n"
			if string(l.get(box+"/request.txt")) != want {
				t.Fatal("unexpected test sequence")
			}
			l.runHost(expected)
			launches++
			index++
		}
		path := filepath.Join(l.m.mount, "qa-"+expected.ID+"-summary.json")
		if _, err := os.Stat(path); err != nil {
			continue
		}
		if index != len(expected.Commands) {
			t.Fatal("premature summary")
		}
		current++
		index = 0
		if current == 2 {
			// Arrival of the first independent job after both local checks.
			putLab(t, filepath.Join(l.m.mount, remote.Name()), raw)
		}
	}
	for {
		select {
		case <-ctx.Done():
			t.Fatal("worker did not finish publishing")
		case <-tick.C:
		}
		files, err := os.ReadDir(filepath.Join(l.m.root, "out"))
		mustLab(t, err)
		if len(files) == 0 {
			break
		}
	}
	cancel()
	<-stopped
	for _, j := range jobs {
		if r := l.summary(j); r.Result != "pass" {
			t.Fatal("failed report")
		}
	}
	for _, kind := range []string{"staged", "linked"} {
		file := filepath.Join(l.m.mount, "qa-"+l.a.ID+"-"+kind+".json")
		if len(getLab(t, file)) == 0 {
			t.Fatal("missing startup receipt")
		}
	}
	if launches != 8 || l.state().Good != remote.ID || l.exists("launch") {
		t.Fatal("lost or duplicated request")
	}
	t.Log("uninterrupted run completed 8 tests, 2 executable switches and all 3 verified summaries")
}
