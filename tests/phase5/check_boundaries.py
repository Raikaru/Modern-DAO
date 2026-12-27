"""Identify direct platform and middleware dependencies in first-party source.

The report counts translation units with at least one matching token or include,
not functions, imports or completion percentages. SDK implementations and their
local headers are reviewed separately from portable contracts. A vendor symbol
in a comment, literal or qualified call to an engine wrapper is not a native call.
"""
import argparse
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
SKIP = re.compile(r"^(?:ThirdParty(?:_|$)|vendor$|external$)", re.I)
# Preserve newlines so diagnostics refer to the tree the developer is editing.
IGNORED = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', re.S)
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^">\n]+)[>"]', re.M)

TOKENS = {
    "Winsock": r"\b(?:WSA[A-Za-z0-9_]+|sockaddr(?:_in)?|SOCKET(?:_ERROR)?|INVALID_SOCKET|closesocket|ioctlsocket)\b",
    "DirectInput": r"\b(?:DIK_[A-Z0-9_]+|DIMOFS_[A-Z0-9_]+|DIDEVICEOBJECTDATA|DIMOUSESTATE2|IDirectInput\w*|DirectInput8Create)\b",
    "Bink": r"\b(?:BINK[A-Z_0-9]*|Bink[A-Z]\w*)\b",
    "FMOD": r"\b(?:FMOD|FMOD_[A-Za-z0-9_]+)\b",
    "PhysX": r"\b(?:Nx[A-Z]\w*|NX_[A-Z0-9_]+|GetNxActor|nxCloth)\b",
    "SpeedTree": r"\b(?:CSpeedTreeRT|CSpeedWind|CSpeedTreeAllocator)\b",
    "Umbra": r"\bUmbra\s*::",
}
INCLUDES = {
    "Winsock": r"(?:.*/)?winsock2?\.h",
    "DirectInput": r"(?:.*/)?dinput\.h",
    "Bink": r"(?:.*/)?(?:bink|binkvideo|binkw32)\.h",
    "FMOD": r"(?:.*/)?(?:fmod(?:_\w+)?|C\w+_FMOD)\.h(?:pp)?",
    "PhysX": r"(?:.*/)?Nx[A-Z]\w*\.h",
    "SpeedTree": r"(?:.*/)?(?:CSpeedTreeRT|CSpeedWind|CSpeedTreeAllocator|SpeedTreeModel)\.h",
    "Umbra": r"Umbra/.*\.h",
}
# This list intentionally describes who still owns concrete integration.
OWNERS = {
    "Winsock": ("Network/CNetLayerInternalWin32.cpp",),
    "Bink": ("Video/BinkVideo.cpp",),
    "FMOD": ("Audio/CContent_FMOD.cpp",),
    "PhysX": ("Physics/",),
    "SpeedTree": ("Rendering/SpeedTreeForest.cpp",),
    "Umbra": ("World/D3DUmbraRenderer.cpp", "World/EclipseUmbraCommander.cpp",
              "World/EclipseUmbraScene.cpp", "World/EclipseUmbraServices.cpp"),
}
# Selected APIs now supplied through the host layer. Match native W/A spellings
# rather than generic names such as ECFileAccess::CreateDirectory.
HOST = re.compile(
    r"(?<!\w::)(?<!->)(?<!\.)\b(?:GetTickCount(?:64)?|CreateEventW|ResetEvent|SetEvent|CloseHandle|"
    r"QueryPerformanceCounter|GetSystemInfo|GetSystemTime|GetLocalTime|SystemTimeToVariantTime|"
    r"GetNumberFormatW|WideCharToMultiByte|MultiByteToWideChar|ShellExecuteW|MessageBoxW|"
    r"RegOpenKeyExW|RegQueryValueExW|RegCloseKey|GetProcessMemoryInfo|GetProcessHeap|"
    r"HeapLock|HeapUnlock|HeapAlloc|OutputDebugStringW|_wfopen(?:_s)?|_wgetcwd|"
    r"SetWindowPos|AdjustWindowRect(?:Ex)?|GetWindowInfo|EnumDisplaySettingsW|GetDesktopWindow|"
    r"WaitForSingleObject(?:Ex)?|CreateMutexW|ReleaseMutex|CreateSemaphoreW|ReleaseSemaphore|"
    r"(?:Initialize|Enter|TryEnter|Leave|Delete)CriticalSection(?:AndSpinCount)?|"
    r"Interlocked(?:Increment|Decrement|Exchange)|GetProcessAffinityMask|SetProcessAffinityMask|"
    r"CreateFileW|ReadFile|WriteFile|GetFileSizeEx|SetFilePointerEx|SetEndOfFile|FlushFileBuffers|"
    r"ReadDirectoryChangesW|CancelIoEx|GetOverlappedResult|FindFirstFileW|FindNextFileW|FindClose|"
    r"(?:CopyFile|DeleteFile|RemoveDirectory|CreateDirectory|SetCurrentDirectory|GetCurrentDirectory|"
    r"GetModuleFileName|GetFullPathName|SHGetFolderPath|CreateProcess|WritePrivateProfileString|"
    r"GetPrivateProfileString)W)\s*\(")
DISPLAY_CONTRACTS = ("Eclipse/IPlatform.h", "Eclipse/IGraphics.h", "Eclipse/IGraphicsInternal.h",
                     "Renderer/Renderer.h", "Renderer/ThreadedGraphicsDriver.h", "Graphics/GraphicsDriver.h",
                     "Graphics/GraphicsDriverManager.h", "Graphics/SwapChain.h", "Graphics/Texture2D.h",
                     "Graphics/TextureCubeMap.h", "Graphics/TextureInternal.h")
NETWORK_CONTRACTS = ("INetLayer.h", "CNetLayer.h", "CNetLayerInternal.h", "ReceiveUDPTask.h")
CONTRACTS = DISPLAY_CONTRACTS + NETWORK_CONTRACTS + ("DADM.h", "Input/DeviceStates.h", "AnimBase.h", "CCCreature.h", "CPhysicsTriggerReport.h", "Offer.h", "RandomGenerator.h", "SoundEventInstance.h", "SoundManager.h",
    "EclipsePrivate/CContent.h", "EclipsePrivate/CContentBank.h",
    "EclipsePrivate/CContentRenderer.h", "GraphicsStructures/ObjectNode.h",
    "GraphicsStructures/PhysicsSpriteParticle.h", "GraphicsStructures/SpeedTreeInstance.h",
    "GraphicsStructures/SpeedTreeForest.h", "GraphicsStructures/SpeedTreeLibrary.h",
    "Physics/Contact.h", "Renderer/UmbraBinding.h",
    "Renderer/ShadowMaps.h", "Renderer/ShadowMaps/Partition.h")
WIN_HEADER = re.compile(r"(?:windows[x]?|shlobj|winuser|winsvc|winsock2?|ws2tcpip|winbase|windef|psapi|shellapi|mmsystem|d3d\w*|dinput)\.h", re.I)
WIN_TYPE = re.compile(r"\b(?:DWORD|HANDLE|HINSTANCE|HWND|LPVOID|HRESULT|CRITICAL_SECTION|"
                      r"OVERLAPPED|LARGE_INTEGER|D3DMATRIX|IDirect\w+|WINAPI)\b")
PATTERNS = {k: re.compile(pattern) for k, pattern in TOKENS.items()}
HEADERS = {k: re.compile(pattern, re.I) for k, pattern in INCLUDES.items()}


def read_text(path):
    data = path.read_bytes()
    if data.startswith((b"\xff\xfe", b"\xfe\xff")):
        return data.decode("utf-16")
    return data.decode("utf-8-sig", "replace")


def clean(source):
    # Keep direct include paths even though their quoted operands are literals.
    # Reject text inside block comments, also for #include. One space prevents
    # a comment between two identifiers from merging them into a new token.
    def space(m):
        return " " + "\n" * m.group(0).count("\n")
    code = IGNORED.sub(space, source)
    visible = IGNORED.sub(lambda m: m.group(0) if m.group(0)[0] == '"' else space(m), source)
    includes = [i.replace("\\", "/") for i in INCLUDE.findall(visible)]
    return code, includes


def inspect_source(source):
    code, includes = clean(source)
    found = {}
    for name, pattern in PATTERNS.items():
        match = pattern.search(code)
        header = next((i for i in includes if HEADERS[name].fullmatch(i)), None)
        if match or header:
            found[name] = match.group(0) if match else header
    match = HOST.search(code)
    if match:
        found["Selected Windows calls"] = match.group(0)
    return code, includes, found


def allowed(group, name):
    return any(name.startswith(path) if path.endswith("/") else name == path
               for path in OWNERS.get(group, ()))


def inventory(root):
    source = root / "source"
    units = source / "src"
    headers = source / "include"
    if not (units / "Rendering/Renderer.cpp").is_file() or not (headers / "CCCreature.h").is_file():
        raise SystemExit("Point --root at a complete DAO port source tree")
    hits = {name: [] for name in (*TOKENS, "Selected Windows calls")}
    violations = []
    count = 0
    win_includes = {"units": [], "headers": []}
    for path in sorted(units.rglob("*.cpp")):
        if any(SKIP.match(part) for part in path.relative_to(units).parts):
            continue
        count += 1
        name = path.relative_to(units).as_posix()
        _, includes, uses = inspect_source(read_text(path))
        if any(WIN_HEADER.fullmatch(h) for h in includes):
            win_includes["units"].append(name)
        for group, token in uses.items():
            hits[group].append(name)
            if not allowed(group, name):
                violations.append(f"{name} uses {group} directly ({token})")

    for path in sorted(headers.rglob("*.h")):
        relative = path.relative_to(headers)
        if relative.parts[0] == "Port" or any(SKIP.match(part) for part in relative.parts):
            continue
        if any(WIN_HEADER.fullmatch(h) for h in clean(read_text(path))[1]):
            win_includes["headers"].append(relative.as_posix())

    portable = 0
    selector = re.compile(r"\bDAO_\w+_PROVIDER_HEADER\b")
    for path in sorted((headers / "Port").glob("*.h")):
        code, includes, uses = inspect_source(read_text(path))
        native = [h for h in includes if WIN_HEADER.fullmatch(h)]
        if not selector.search(code):
            portable += 1
            native.extend(h for h in includes if h.startswith("Port/Providers/"))
        if native or uses or WIN_TYPE.search(code):
            violations.append(f"Port/{path.name} exposes host or SDK details")
    raw_input = "ECInput/RawInput.h" if (headers / "ECInput/RawInput.h").exists() else "ECInput/RawInputWin32.h"
    extra = (raw_input,) if (headers / raw_input).is_file() else ()
    for name in CONTRACTS + extra:
        code, includes, uses = inspect_source(read_text(headers / name))
        if name in NETWORK_CONTRACTS and (
            re.search(r"\b(?:hostent|in_addr|addrinfo|fd_set)\b", code)
            or any(WIN_HEADER.fullmatch(h) for h in includes)
        ):
            violations.append(f"include/{name} exposes native network types")
        if name in DISPLAY_CONTRACTS and (
            re.search(r"\b(?:HWND__|HWND|tagRECT|RECT|tagPOINT|POINT)\b", code)
            or any(WIN_HEADER.fullmatch(h) for h in includes)
        ):
            violations.append(f"include/{name} exposes native window or rectangle types")
        if uses:
            violations.append(f"include/{name} exposes {', '.join(uses)}")
    return {
        "translation_units_inspected": count,
        "portable_headers_inspected": portable,
        "direct_windows_includes_outside_port": win_includes,
        "direct_use_counts": {key: len(value) for key, value in hits.items()},
        "translation_units": hits,
        "violations": violations,
    }


def engine_symbols(link_map):
    # A Windows header introduced between a base and a derived declaration
    # can rename *only one* virtual, even when both units still compile.
    # Match C++ methods, leaving imported C API names alone.
    method = re.compile(rb'\?(RegisterClass|GetClassInfo|SendMessage|PostMessage|GetObject|PlaySound)([AW]?)@')
    found = set()
    renamed = set()
    with link_map.open("rb") as source:
        for line in source:
            match = method.search(line)
            if not match:
                continue
            # The LCD SDK's own class explicitly declares GetObjectW.
            if line[match.start():].startswith(b"?GetObjectW@CEzLcdPage@@"):
                continue
            name, suffix = match.groups()
            if suffix:
                renamed.add((name + suffix).decode("ascii"))
            else:
                found.add(name.decode("ascii"))
    issues = [f"{link_map.name} has macro-expanded engine method {n}" for n in sorted(renamed)]
    for name in ("RegisterClass", "GetClassInfo"):
        if name not in found:
            issues.append(f"{link_map.name} lacks expected engine method {name}")
    return issues


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--root", type=Path, default=ROOT)
    p.add_argument("--report", action="store_true", help="Emit the inventory even for a legacy tree")
    p.add_argument("--link-map", type=Path, action="append", default=[],
                   help="Check a completed MSVC game link map for renamed engine methods. Repeat for each build.")
    args = p.parse_args()
    data = inventory(args.root)
    for path in args.link_map:
        data["violations"].extend(engine_symbols(path))
    if args.link_map:
        data["link_maps_inspected"] = [path.name for path in args.link_map]
    if args.report:
        print(json.dumps(data, indent=2))
    elif data["violations"]:
        print("\n".join(data["violations"]), file=sys.stderr)
        return 1
    elif not data["portable_headers_inspected"]:
        print("Missing portable contracts", file=sys.stderr)
        return 1
    else:
        print("Host and middleware checks passed for", data["translation_units_inspected"], "source files.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
