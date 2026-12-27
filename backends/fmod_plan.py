"""Generate strictly typed wrappers from the user's FMOD Ex 4.24 headers.

The import table is not the complete interface. Event-system objects also
serve virtual calls. Build those vtables with the same headers the engine
used. Fail the build on unrecognized parameter layouts. No SDK files or
generated FMOD declarations belong in the public source tree.
"""
import csv
import re
from pathlib import Path

VIRTUAL = {
    "EventSystem", "EventProject", "EventGroup", "EventCategory",
}
# No music sequencer, memory-backed project, general user data, or reverb
# object API is used by this engine. Keep unimplemented vtable slots explicit.
UNSUPPORTED = {
    "getMusicSystem", "createReverb", "setUserData", "getUserData",
    "preloadFSB", "unloadFSB", "loadSampleData", "getPropertyByIndex",
}
OBJECTS = VIRTUAL | {"Channel", "ChannelGroup", "DSP", "DSPConnection", "System",
                     "Event", "EventParameter", "Sound", "FMOD_SYNCPOINT"}
POD = {"int", "unsigned int", "float", "bool", "FMOD_VECTOR", "FMOD_CAPS",
       "FMOD_GUID", "FMOD_SPEAKERMODE", "FMOD_EVENT_STATE", "FMOD_REVERB_PROPERTIES"}
CUSTOM = {
    "EventSystem_init", "EventSystem_getInfo", "Event_getInfo",
    "Event_getProperty", "Event_setPropertyByIndex", "Event_getPropertyByIndex",
    "EventGroup_getProperty", "Event_setCallback", "Event_setReverbProperties",
    "System_setFileSystem", "System_setAdvancedSettings", "System_getOutputHandle",
}


def signatures(sdk, api):
    """Read the local header subset. This deliberately isn't a C++ parser."""
    with api.open(newline="", encoding="utf-8-sig") as f:
        wanted = {r["amd64_symbol"] for r in csv.DictReader(f) if r["family"] == "FMOD"}
    wanted -= {"FMOD_EventSystem_Create", "FMOD_Memory_GetStats", "FMOD_Memory_Initialize"}
    direct = set()
    for symbol in wanted:
        name, cls, *_ = symbol[1:].split("@")
        direct.add((cls, name))
    if len(direct) != len(wanted):
        raise ValueError("Unexpected overload in the linked FMOD ABI")
    headers = "\n".join((sdk / name).read_text(encoding="latin1")
                        for name in ("fmod.hpp", "fmod_event.hpp"))
    headers = re.sub(r"/\*.*?\*/|//[^\n]+", "", headers, flags=re.S)
    found = {}
    for cls, body in re.findall(r"\bclass\s+(\w+)\s*\{(.*?)\n\s*\};", headers, re.S):
        for virt, name, args in re.findall(
                r"(virtual\s+)?FMOD_RESULT\s+F_API\s+(\w+)\s*\((.*?)\)\s*(?:=\s*0)?\s*;", body, re.S):
            if not ((virt and cls in VIRTUAL) or (cls, name) in direct):
                continue
            params = []
            if args.strip() not in ("", "void"):
                for item in args.split(","):
                    decl = item.split("=")[0].strip()
                    m = re.fullmatch(r"(.*?)(\w+)", decl)
                    typ = " ".join(m[1].split()).replace(" *", "*")
                    params.append((typ, m[2]))
            if (cls, name) in found:
                raise ValueError(f"Overloaded FMOD method {cls}::{name}")
            found[cls, name] = params
    missing = direct.difference(found)
    if missing or not VIRTUAL.issubset({c for c, _ in found}):
        raise ValueError(f"Wrong FMOD header version, missing {sorted(missing)}")
    return found


def ordinary(cls, name, args):
    """Construct mirrored request/response codecs in declaration order."""
    send, receive, decode, encode, passed = [], [], [], [], []
    for typ, param in args:
        base = typ.removeprefix("const ").rstrip("*")
        signature = f"{typ} {param}"
        passed.append(param)
        if "*" not in typ:
            if not (base in POD or base.startswith("FMOD_")) or "CALLBACK" in base:
                raise ValueError(signature)
            send.append(f"tx.Store({param});")
            decode.append(f"auto {param} = tx.Get<{base}>();")
            continue
        if param == "memoryused_array" or typ == "FMOD_EVENT_LOADINFO*":
            send.append(f"if ({param}) return FMOD_ERR_UNSUPPORTED;")
            passed[-1] = "nullptr"
        elif typ == "const char*":
            send.append(f"WriteString(tx, {param});")
            decode += [f"String {param}(tx);"]
            passed[-1] += ".Ptr()"
        elif base in OBJECTS and typ.endswith("**"):
            send.append(f"tx.Flag({param} != nullptr);")
            decode += [f"bool want_{param} = tx.Flag();", f"{base} *{param} = nullptr;"]
            passed[-1] = f"want_{param} ? &{param} : nullptr"
            encode.append(f"if (want_{param}) rx.U(handles.Id({param}));")
            receive.append(f"if ({param}) *{param} = proxies.Get<{base}>(rx.U());")
        elif base in OBJECTS:
            send.append(f"tx.U(proxies.Id({param}));")
            decode.append(f"auto *{param} = handles.Get<{base}>(tx.U());")
        elif typ == "char**":
            send.append(f"tx.Flag({param} != nullptr);")
            decode += [f"bool want_{param} = tx.Flag();", f"char *{param} = nullptr;"]
            passed[-1] = f"want_{param} ? &{param} : nullptr"
            encode.append(f"if (want_{param}) WriteString(rx, {param});")
            receive.append(f"if ({param}) *{param} = proxies.Text(rx);")
        elif typ == "char*" and param == "name":
            send.append("tx.U(name ? Count(namelen, MaxString) : 0);")
            decode.append("std::vector<char> name(tx.Size(MaxString));")
            passed[-1] = "name.empty() ? nullptr : name.data()"
            encode.append("if (!name.empty()) rx.Put(name.data(), name.size());")
            receive.append("if (name && namelen) rx.Read(name, namelen);")
        elif base in POD and typ.startswith("const "):
            send.append(f"WriteValue(tx, {param});")
            decode.append(f"Optional<{base}> {param}(tx);")
            passed[-1] += ".Ptr()"
        elif base in POD:
            send.append(f"tx.Flag({param} != nullptr);")
            decode += [f"bool want_{param} = tx.Flag();", f"{base} {param}{{}};"]
            passed[-1] = f"want_{param} ? &{param} : nullptr"
            encode.append(f"if (want_{param}) rx.Store({param});")
            receive.append(f"if ({param}) *{param} = rx.Get<{base}>();")
        else:
            raise ValueError(f"No wire codec for {cls}::{name} {signature}")
    token = f"{cls}_{name}"
    client = [f"Packet tx({token}, proxies.Id(this));", *send, "auto rx = Request(tx);",
              "auto status = Result(rx);", "if (status != FMOD_OK) return status;", *receive]
    worker = [f"auto *self = handles.Get<{cls}>(tx.id);", *decode,
              f"auto status = self->{name}({', '.join(passed)});", "rx.Store(status);",
              "if (status != FMOD_OK) return;", *encode]
    if token == "EventSystem_release":
        client.append("ResetClient();")
        worker.append("ResetWorker();")
    client.extend(["rx.End();", "return FMOD_OK;"])
    return client, worker


def generate(sdk, api, dest):
    methods = signatures(Path(sdk), Path(api))
    active = []
    worker = []
    direct = []
    proxies = {c: [] for c in sorted(VIRTUAL)}
    for (cls, name), args in sorted(methods.items()):
        token = f"{cls}_{name}"
        signature = f"FMOD_RESULT F_API {name}(" + ", ".join(f"{t} {p}" for t, p in args) + ")"
        abstract = cls in VIRTUAL
        if abstract and name in UNSUPPORTED:
            unused = " ".join(f"(void){p};" for _, p in args)
            proxies[cls].append(f"    {signature} override {{ {unused} return FMOD_ERR_UNSUPPORTED; }}")
            continue
        active.append(token)
        if token in CUSTOM:
            params = "".join(f", {p}" for _, p in args)
            code = [f"return Call_{token}(this{params});"]
            remote = [f"Reply_{token}(tx, rx);"]
        else:
            code, remote = ordinary(cls, name, args)
        if abstract:
            signature += " override"
        else:
            signature = signature.replace(f"F_API {name}(", f"F_API {cls}::{name}(")
        lines = [signature, "{", "    return Guard([&]() -> FMOD_RESULT {"]
        lines.extend("        " + s for s in code)
        lines.extend(["    });", "}"])
        if abstract:
            proxies[cls].extend("    " + s for s in lines)
        else:
            direct.extend(lines)
        worker.extend([f"case {token}: {{", *["    " + s for s in remote], "    return;", "}"])
    missing = CUSTOM.difference(active)
    if missing:
        raise ValueError(f"Missing custom FMOD paths {missing}")
    client = ["namespace audio {"]
    for cls in proxies:
        client.append(f"struct {cls}Client;")
        client.append(f"template<> struct Local<{cls}> {{ using Type = {cls}Client; }};")
    for cls, lines in proxies.items():
        client.extend([f"struct {cls}Client final : FMOD::{cls} {{", *lines, "};"])
    client.extend(["}", "namespace FMOD {", "using namespace audio;", *direct, "}"])
    dest = Path(dest)
    for filename, lines in {
        "audio_ids.inl": ["enum Op : Word {", "    StartOp = 0x500,",
                          *[f"    {n}," for n in active], "};"],
        "audio_client.inl": client,
        "audio_worker.inl": worker,
    }.items():
        (dest / filename).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(active) - len(direct_methods(methods))


def direct_methods(methods):
    return [c for c, _ in methods if c not in VIRTUAL]
