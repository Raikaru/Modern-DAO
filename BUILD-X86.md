# Dragon Age Origins · MSVC 2022 x86

This source kit builds the base campaign with Visual Studio 2022. It starts from [DAODecomp 594ba3b](https://github.com/Raikaru/DAODecomp/tree/594ba3be1a8c93af7f4a84696b7559d992bb3d23) and the private VC8 reference source. Keep the game executable, game data, middleware and SDK files local. The project source license is in source/LICENSE.

## Phase 5 compatibility target

The branch also builds the modern Win32 game. Keep the build folder separate from the AMD64 build. Add `--compact-pch` to the full compile command to process one group of precompiled headers at a time when disk space is limited. It preserves the compiler options and group assignments. The original VC8 comparison below describes the integrated snapshot before the portability changes.

For testing, copy the Win32 executable and matching Win32 DLLs to a new directory beside `bin_ship` in a writable game copy. From that directory create `UserData` and launch `DAOrigins.exe -writedir=.\UserData`. The modified Win32 and x64 executables honor that path for settings and saves. The unmodified retail executable may still use Documents. Back up the original profile and use an isolated account or test prefix for the retail control.

## Integrated snapshot

This private test build includes 41 changes from [Raikaru/DAODecomp](https://github.com/Raikaru/DAODecomp) through pull request 101. The matching source is at local commit `2a381cc048f9c586d330cccee171bd9af17d7eff`. The build also includes the private base-campaign compatibility changes described below. See [the exact PR heads](PR-snapshot.json), including 12 drafts. The branch has no effect on the PR status or the shared default branch.

The VC8 comparison covers all 50 changed C++ units. Of 4,832 paired annotated functions, 4,733 passed the integrated checker and 4,732 passed before integration. One function improved and none regressed. Both snapshots have the same 99 other diagnostics and 123 unresolved annotations. See [the comparison](VC8-comparison.csv). These are local tests, with the full upstream merge gates still pending.

## Build on Windows

Use an **x86 Native Tools Command Prompt for VS 2022** with the Desktop development with C++ workload and a Windows SDK. The tested compiler is 19.44.35230 targeting x86, using the Windows 10.0.22621.0 SDK. The build uses cl, link and cvtres from the same installation. The test host ran those Microsoft tools through Wine 11.0. Native Windows execution is unverified.

Use Python 3.11 or newer. Keep the extracted sources, SDK and build directory on one drive with short ASCII paths. Allow about 2 GB for a clean build after installing the SDKs. The original 1.05.13263.0 executable must have this SHA-256 digest.

    b042358afa02d3a1a7384b0628103eadf4da4d46ea05e86d7ba59b785a6694f9

From the extracted kit directory, replace the example paths with your local paths.

    python -m pip install -r requirements.txt
    python build.py --sdk ../sdk --reference ../original/daorigins.exe --build ../modern-result --check
    python build.py --sdk ../sdk --reference ../original/daorigins.exe --build ../modern-result --jobs 4
    python scripts/verify.py ../modern-result/out --reference ../original/daorigins.exe --bin-dir ../game/bin_ship

Use an empty build folder. The driver reads the original executable for import names, Windows resources and metadata. It builds the five static libraries from source, compiles 764 game translation units with 25 precompiled headers, links an x86 GUI executable and verifies its symbols and resources. The driver leaves the installation untouched. The built executable, PDB, MAP, link log and verification report are in the out directory. Each source has a compile log beside its object. Keep matching symbols with each build.

For a Linux host, pass --compiler with the actual Hostx64/x86 directory, put wine on PATH and configure the Microsoft INCLUDE and LIB environment variables using semicolon-separated Wine paths to the compiler headers, x86 libraries and Windows SDK. The same Microsoft tools run on both hosts.

## SDK layout

Use the local Phase 1 SDK layout below. Modern compiler headers and libraries come from the developer prompt. Supply the x86 middleware libraries under the root passed to --sdk.

| Directory | Contents |
| --- | --- |
| dx | November 2007 DirectX SDK headers, including d3d9.h and d3dx9.h |
| nxh | PhysX 2.8.1 headers from Physics, Foundation, Cooking, PhysXLoader and NxCharacter |
| nxu | PhysX 2.8.1 Tools/NxuStream2 sources and headers |
| fmod | FMOD Ex 4.24.16 C and C++ headers including fmod_event.h |
| eastl | EASTL and EABase include root at revision 59dbb36532c825de81ceadacaa08325644631c24 |
| tinyxml | TinyXML 2.5.3 sources |
| zlib-1.2.3 | zlib 1.2.3 sources |
| jpeg-6b | IJG JPEG 6b sources and jconfig.vc |
| expat-1.95.7/lib | Expat 1.95.7 library sources |
| lib/dx | DirectX SDK x86 libraries |
| lib/physx | PhysX 2.8.1 Win32 import libraries |

## Port changes

The kit preserves the VC8 source groupings and per-file flags for the compiler comparison. Both original compiler groups use the modern compiler with C++14, IA-32 and precise floating-point evaluation. The Windows SDK comes before the legacy DirectX SDK for system headers. Expat compiles as C. Shader, audio, physics and video interfaces still use the original 32-bit libraries. The MSVC runtime is statically linked.

The port replaces private STL fields and iterator helpers with public operations, lets the modern library instantiate its own templates and keeps exact-key lookup semantics for the old hash maps. The HUD reads named AtlasInfo fields so the size of the string cannot shift texture coordinates. A pooled worker uses the shared queue without registering its sentinel as a queue type.

The compiler can produce warnings. Modern STL layouts and iteration order can differ, and the import table changes with the runtime. The compatibility check validates resources, required vendor imports, architecture, relocations and matching symbol identities. It cannot prove campaign-wide behavior. Encrypted add-ins stay locked. Use a fresh profile and copies of saves.
