"""Worker launched by run.py inside a new Xvfb session."""
from contextlib import ExitStack
import ctypes as c
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

from PIL import Image, ImageStat
from controls import Controls
from report import EXTRA_CYCLES, SUSTAINED_SECONDS, require

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from play_linux import prepare


class Nvml:
    """Optional, low-rate device-wide measurements. No driver settings change."""

    def __init__(self):
        self.lib = c.CDLL("libnvidia-ml.so.1")
        self.dev = c.c_void_p()
        require(self.lib.nvmlInit_v2() == 0, "NVML initialization failed")
        require(self.lib.nvmlDeviceGetHandleByIndex_v2(0, c.byref(self.dev)) == 0, "No GPU 0")

    def sample(self):
        stats = (c.c_uint * 2)()
        clock, power = c.c_uint(), c.c_uint()
        require(self.lib.nvmlDeviceGetUtilizationRates(self.dev, stats) == 0, "GPU utilization unavailable")
        require(self.lib.nvmlDeviceGetClockInfo(self.dev, 0, c.byref(clock)) == 0, "GPU clock unavailable")
        require(self.lib.nvmlDeviceGetPowerUsage(self.dev, c.byref(power)) == 0, "GPU power unavailable")
        return dict(busy=stats[0], mem_busy=stats[1], clock=clock.value, power=power.value / 1000)


def cpu_seconds(pid):
    # /proc/<pid>/stat fields 14 and 15, after the parenthesized task name.
    fields = Path("/proc", str(pid), "stat").read_text().rsplit(")", 1)[1].split()
    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


def memory_kib(pid):
    """Linux reports resident pages and the process high-water mark in KiB."""
    lines = Path("/proc", str(pid), "status").read_text().splitlines()
    values = {key: int(rest.split()[0]) for line in lines for key, _, rest in (line.partition(":"),)
              if key in ("VmRSS", "VmHWM") and rest.strip().endswith(" kB")}
    require(values.get("VmRSS", 0) > 0 and values.get("VmHWM", 0) > 0, "Missing resident memory")
    return values["VmRSS"], values["VmHWM"]


def check_physics(pid, expected):
    """Inspect the running process as well as the linker dependencies."""
    names = {Path(line.split(maxsplit=5)[-1]).name for line in Path("/proc", str(pid), "maps").read_text().splitlines()
             if "/" in line}
    legacy = {n for n in names if n.startswith(("libPhysX", "libNxCharacter", "libNxCooking"))}
    if expected == "BOX3D":
        require(not legacy, "Box3D loaded a PhysX module")
    elif expected == "PHYSX":
        require(any(n.startswith("libPhysXCore") for n in legacy), "Reference did not load the PhysX core")
    else:
        raise ValueError("Unknown physics provider")
    return sorted(legacy)


def profile(options, destination, w, h):
    game, trees, build, saves = (Path(options[k]) for k in ("game", "trees", "build", "saves"))
    require(len(list(saves.glob("*/Saves/*/savegame.das"))) == 1, "Use exactly one save per case")
    engine, physics = prepare(build, game, trees, destination, saves)
    user = destination / "UserData/BioWare/Dragon Age"
    # A tarball with epoch timestamps can make the save invisible to Resume.
    for item in (user / "Characters").rglob("*"):
        if item.stat().st_mtime < 1000000000:
            os.utime(item, None)
    ini = user / "Settings/DragonAge.ini"
    text = ini.read_text(encoding="ascii")
    text = text.replace("Width=1280", f"Width={w}").replace("Height=800", f"Height={h}")
    text = text.replace("DisableIntroMovies=0", "DisableIntroMovies=1")
    text = text.replace("[GameOptions]", "[GameOptions]\nShowTutorials=0")
    ini.write_text(text, encoding="ascii", newline="\r\n")
    return engine, physics, ini


def environment(options, dst, home):
    cache = dst.parent.parent / "cache"
    cache.mkdir(mode=0o700, exist_ok=True)
    inherit = ("PATH", "LANG", "DISPLAY", "XAUTHORITY", "TERM", "TZ", "LC_ALL",
               "XDG_RUNTIME_DIR", "LD_LIBRARY_PATH", "VK_ICD_FILENAMES", "VK_DRIVER_FILES",
               "LP_NUM_THREADS")
    env = {key: os.environ[key] for key in inherit if key in os.environ}
    if options.get("compare_revisions"):
        local = str(Path(options["build"]) / "engine/vulkan")
        env["LD_LIBRARY_PATH"] = os.pathsep.join(filter(None, [local, env.get("LD_LIBRARY_PATH")]))
    env.update(HOME=str(home), DAO_TREE_CACHE=options["trees"], SDL_VIDEODRIVER="x11",
               DAO_BENCH_DIR=str(dst), VK_INSTANCE_LAYERS="VK_LAYER_DAO_benchmark",
               VK_LAYER_PATH=options["layer"], SDL_AUDIODRIVER="dummy", DXVK_HUD="",
               DXVK_LOG_PATH=str(dst), DXVK_LOG_LEVEL="info", DXVK_WSI_DRIVER="SDL2",
               XDG_CACHE_HOME=str(cache), DXVK_SHADER_CACHE_PATH=str(cache),
               DXVK_STATE_CACHE_PATH=str(cache), __GL_SHADER_DISK_CACHE_PATH=str(cache))
    if options.get("counts") and options["backend"] == "direct":
        env["DAO_VK_TRACE"] = "1"
    if options.get("training"):
        profiles = dst / "profiles"
        profiles.mkdir(mode=0o700)
        # Separate the game and renderer modules and keep both outside the checkout.
        env["LLVM_PROFILE_FILE"] = str(profiles / "hot-%m.profraw")
    return env


def image_status(im):
    # The campaign HUD has a red portrait ring. The inventory replaces it
    # with a dimmed portrait and has a bright right-hand equipment page.
    w, h = im.size
    patch = im.crop((0, 0, min(160, w // 8), min(210, h // 4)))
    pixels = patch.get_flattened_data() if hasattr(patch, "get_flattened_data") else patch.getdata()
    red = sum(r > 120 and r > g * 2 and b < 78 for r, g, b in pixels)
    page = im.crop((w // 2 + 80, h // 2 - 75, w // 2 + 330, h // 2 + 135))
    grey = round(ImageStat.Stat(page.convert("L")).mean[0])
    stats = ImageStat.Stat(im.resize((128, 76)).convert("L"))
    return dict(red=red, page=grey, mean=round(stats.mean[0]), spread=round(stats.stddev[0]))


def in_game(status, uhd=False):
    return status["red"] > 110 and status["spread"] > (15 if uhd else 20)


def in_inventory(status, uhd=False):
    return status["red"] < 105 and status["page"] > 104 and status["spread"] > (16 if uhd else 30)


class Trial:
    def __init__(self, dst, options):
        self.dst = dst
        self.options = options
        self.gpu = Nvml() if options["nvml"] else None
        self.w, self.h = map(int, options["resolution"].split("x"))
        self.work = self.dst / "profile"
        self.engine, home, self.ini = profile(options, self.work, self.w, self.h)
        self.env = environment(options, self.dst, home)
        self.meta = {k: options[k] for k in ("area", "resolution", "tag", "backend", "quick")}
        self.meta.update(warm=7 if options.get("movement") else 5, seconds=16, snapshots={}, windows={})
        if options.get("training"):
            self.meta.update(training=True, seconds=8)
        elif options.get("sustained"):
            self.meta["seconds"] = SUSTAINED_SECONDS
        self.controls = None

    def alive(self):
        if self.game.poll() is not None:
            raise RuntimeError(f"Game exited with code {self.game.returncode}. Check {self.dst / 'game.log'}")

    def wait(self, condition, limit, description):
        end = time.monotonic() + limit
        while time.monotonic() < end:
            self.alive()
            if condition():
                return
            time.sleep(.045)
        raise TimeoutError(description)

    def assess(self, image):
        return image_status(image)

    def snapshot(self, key):
        target = self.dst / "frame.raw"
        target.unlink(missing_ok=True)
        (self.dst / "capture").touch()
        self.wait(target.exists, 60, "GPU readback")
        data = target.read_bytes()
        target.unlink()
        w, h, fmt, idx = struct.unpack_from("=4Q", data)
        require(fmt in (37, 43, 44, 50) and (w, h) == (self.w, self.h), "Unexpected frame format or size")
        channels = "BGRA" if fmt in (44, 50) else "RGBA"
        im = Image.frombytes("RGBA", (w, h), data[32:], "raw", channels).convert("RGB")
        status = self.assess(im)
        if key == "loading":
            im.resize((512, 320)).save(self.dst / "last.jpg", quality=92)
        elif key in ("check_inventory", "check_game"):
            view = key.removeprefix("check_")
            self.meta.setdefault("inventory_checks", []).append(dict(view=view, frame=idx, **status))
            im.resize((512, 320)).save(self.dst / f"{key}.jpg", quality=92)
        else:
            im.save(self.dst / (key + ".jpg"), quality=94, subsampling=0)
            self.meta["snapshots"][key] = dict(frame=idx, **status)
        return status

    def click_resume(self):
        log = self.dst / "frames.csv"
        self.wait(log.exists, 60, "Vulkan device creation")
        self.wait(lambda: log.stat().st_size > 250, 45, "First presents")
        if self.options.get("compare_revisions"):
            # Two Linux builds have the same library name. Verify which
            # executable and shared object actually ran before timing.
            pid = Path("/proc", str(self.game.pid))
            library = self.engine.parent / "vulkan/libdao_game_vulkan.so"
            maps = (pid / "maps").read_text().splitlines()
            loaded = {line.split(maxsplit=5)[5] for line in maps if line.endswith("/libdao_game_vulkan.so")}
            require(self.engine.samefile(pid / "exe") and len(loaded) == 1 and library.samefile(loaded.pop()),
                    "The game loaded a different build than requested")
            self.meta["binary_sha256"] = [hashlib.sha256(p.read_bytes()).hexdigest()
                                           for p in (self.engine, library)]
        # A software renderer may need over a second to poll a single key
        # event. Keep its smoke-test inputs down through several polls.
        software = "bench: device=llvmpipe" in (self.dst / "game.log").read_text(errors="replace")
        time.sleep(6.2 if software else 2.4)
        require(self.snapshot("menu")["spread"] > 18, "Blank main menu")
        self.controls = Controls(software)
        # The default menu is anchored to the lower-right edge at both sizes.
        self.controls.click(self.w - 73, self.h - 402)
        self.controls.move(110, self.h // 2)

    def resume(self):
        self.click_resume()
        time.sleep(3.5)
        for _ in range(12):
            if in_game(self.snapshot("loading"), self.w == 3840):
                return
            time.sleep(1.5)
        raise RuntimeError("Could not identify the party HUD after Resume")

    def window(self, label):
        # The game's fixed-size book occupies less of a UHD frame. The
        # equipment page and portrait checks stay at their native size.
        check = in_inventory if label == "inventory" else in_game
        require(check(self.snapshot(label), self.w == 3840), f"Wrong view before {label}")
        warm = 7 if label in ("turn", "running") else 5
        seconds = self.meta["seconds"]
        if self.meta["quick"]:
            warm, seconds = (4 if label == "turn" else 1.1), 2.5
        time.sleep(warm)
        self.measure(label, seconds)
        require(check(self.snapshot(label + "_end"), self.w == 3840), f"Lost the {label} view")

    def measure(self, label, seconds):
        self.alive()
        samples = []
        provider = self.options.get("check_physics")
        rss = []
        if provider:
            self.meta["provider"] = provider
            self.meta["physics_modules"] = check_physics(self.game.pid, provider)
        start = time.monotonic_ns()
        cpu_start = cpu_seconds(self.game.pid)
        deadline = start + seconds * 1e9
        while True:
            self.alive()
            if self.gpu:
                samples.append(self.gpu.sample())
            if provider:
                rss.append(memory_kib(self.game.pid))
            remaining = (deadline - time.monotonic_ns()) / 1e9
            if remaining <= 0:
                break
            time.sleep(min(.5, remaining))
        end = time.monotonic_ns()
        busy = cpu_seconds(self.game.pid) - cpu_start
        self.meta["windows"][label] = dict(start=start, end=end, process_seconds=busy, samples=samples)
        if provider:
            require(self.meta["physics_modules"] == check_physics(self.game.pid, provider),
                    "Physics modules changed during measurement")
            self.meta["windows"][label]["resident_kib"] = [v for v, _ in rss]
            self.meta["windows"][label]["peak_kib"] = max(peak for _, peak in rss)

    def run_in_circle(self):
        # A continuous turn limits travel in these saves. Review the character
        # pose and route in the captures, especially if using a different save.
        require(in_game(self.snapshot("rest")), "Missing party before movement")
        with ExitStack() as release:
            keys = ["w", "a"]
            for key in keys:
                self.controls.key(key, True)
                release.callback(self.controls.key, key, False)
            self.meta["movement"] = dict(held=keys, start=time.monotonic_ns())
            time.sleep(1.25)
            self.window("running")
            self.meta["movement"]["end"] = time.monotonic_ns()
        time.sleep(1.8)
        require(in_game(self.snapshot("stopped")), "Missing party after movement")

    def drive(self):
        self.resume()
        ctl = self.controls
        ctl.move(110, self.h // 2)
        time.sleep(1.8)
        if self.options.get("movement"):
            self.run_in_circle()
            return
        self.window("idle")
        ctl.key("i")
        ctl.move(110, self.h // 2)
        time.sleep(2.4)
        self.window("inventory")
        ctl.key("i")
        ctl.move(118, self.h // 2 + 16)
        time.sleep(2.4)
        ctl.key("a", True)
        try:
            time.sleep(1.25)
            self.window("turn")
        finally:
            ctl.key("a", False)
            time.sleep(.2)
        if self.options.get("inventory_check"):
            # Keep the stress inputs entirely outside all three measurement
            # windows. Check the actual screen after every single toggle.
            for _ in range(EXTRA_CYCLES):
                for view, check in (("inventory", in_inventory), ("game", in_game)):
                    ctl.key("i")
                    ctl.move(110, self.h // 2)
                    time.sleep(1.4)
                    require(check(self.snapshot("check_" + view)), f"Failed transition to {view}")

    def expected_counts(self):
        return (5, 1) if self.options.get("movement") else (7, 3)

    def finish(self):
        if self.game.poll() is None:
            if self.controls:
                self.controls.close()
            try:
                self.game.wait(timeout=12 if self.controls else .5)
            except subprocess.TimeoutExpired:
                self.game.terminate()
                try:
                    self.game.wait(3)
                except subprocess.TimeoutExpired:
                    self.game.kill()
                    self.game.wait()
        self.meta["exit"] = self.game.returncode
        saved = self.ini.read_text(errors="replace")
        keys = {"ShowTutorials", "ResolutionWidth", "ResolutionHeight", "UseVSync", "GraphicsDetailLevel",
                "TexturePack", "FullScreen", "SoundDisabled", "AntialiasingLevel",
                "EnableFrameBufferEffects", "UseTrilinearFiltering"}
        self.meta["settings"] = {k: v for k, v in (ln.split("=", 1) for ln in saved.splitlines()
                                                  if "=" in ln) if k in keys}
        expected = self.expected_counts()
        self.meta["complete"] = (len(self.meta["snapshots"]), len(self.meta["windows"])) == expected
        (self.dst / "trial.json").write_text(json.dumps(self.meta, indent=2), encoding="utf-8")

    def execute(self):
        with (self.dst / "game.log").open("xb") as log:
            self.game = subprocess.Popen([self.engine], cwd=self.work, env=self.env,
                                         stdout=log, stderr=subprocess.STDOUT)
        try:
            self.drive()
        finally:
            self.finish()
        require(self.game.returncode == 0, f"Game exited {self.game.returncode}")
        text = (self.dst / "game.log").read_text(errors="replace")
        require("bench: chain" in text and "bench: device=" in text, "Missing benchmark layer")
        require(("DXVK: v" in text) == (self.options["backend"] == "dxvk"), "Wrong game build")
        require(self.meta["complete"], "Incomplete trial")
        (self.dst / "verified").touch()


if __name__ == "__main__":
    os.umask(0o077)
    require(os.getenv("DAO_PRIVATE_XVFB") == "1", "Use run.py")
    dest = Path(sys.argv[1]).resolve()
    Trial(dest, json.load(sys.stdin)).execute()
