# Dragon Age Origins • Phase 5 Windows x64 test kit

Use this experimental build for testing the base PC campaign. The game executable is AMD64. It needs your installed game and three small Win32 helpers. You need the original game data and DLLs, the DirectX runtime and the PhysX files listed below. The package contains no saves or profile settings. Keep this test build private.

## What you need

* A 64-bit Windows PC with WoW64, Direct3D 9 and an available audio output. The current playtest used Wine with software graphics and a metered audio sink. Native Windows, hardware performance and a full playthrough still need testing.
* A writable local copy of Dragon Age Origins 1.05.13263.0, including `bin_ship`, `modules` and `packages`. Use a short ASCII path. This build expects the original `fmodex.dll`, `fmod_event.dll`, `binkw32.dll`, `umbra.dll` and `speedtreert.dll` in `bin_ship`. Keep that folder intact.
* The Microsoft Visual C++ 2005 SP1 **x86** runtime for the Win32 libraries. Install it if needed, even on 64-bit Windows.
* The 64-bit `d3dx9_36.dll` from the legacy DirectX runtime. Setup looks in the Windows system directory by default. You can also pass `--d3dx9 "D:\DirectX\x64\d3dx9_36.dll"`.
* The **NVIDIA PhysX SDK 2.8.4.6 for PC** or its `Bin\win64` directory, from a copy you have rights to use. Point setup at the folder containing `PhysXLoader64.dll`, `PhysXCooking64.dll`, `NxCharacter64.dll`, `PhysXDevice64.dll`, `PhysXCore64.dll` and `cudart64_30_9.dll`. The tested set is pinned in `dependencies.json`. A general PhysX driver installation may lack these files.
* [Python 3.10 or newer](https://www.python.org/downloads/windows/) for the one-time staging script. It uses the standard library. The game itself does not use Python.

## Set up the prebuilt package

The Windows ZIP contains six new compiler outputs, their checksums, the setup program, a runtime manifest and documentation. Keep the accompanying source ZIP with it. Setup uses a new folder, so an existing Phase 4 build in `DAOPort64` can stay in place.

1. Extract the **entire** ZIP outside the game. Open a terminal in the folder containing `stage64.py` and `payload`. The compiled files are unsigned. The matching source and its verification steps are available separately.
2. Change both paths below to your local folders. Run this first to check file versions and architectures without changing the game.

       py -3 stage64.py --game "D:\Games\Dragon Age Origins" --physx284 "D:\SDK\v2.8.4_win" --check-only

3. After it verifies 18 Windows images, repeat the command without `--check-only`.

       py -3 stage64.py --game "D:\Games\Dragon Age Origins" --physx284 "D:\SDK\v2.8.4_win"

4. Open `DAOPhase5\Play64.cmd` under the game directory. This starts the game from the correct working directory with a separate profile under `DAOPhase5\UserData\BioWare\Dragon Age`. Use this launcher every time. The build continues offline when the local updater is missing. A warning about online services may still appear. Use the base campaign.

A new `DAOPhase5` folder is created alongside `bin_ship`. Setup copies verified files locally without downloading anything or overwriting a previous build. Use `--folder DAOPhase5_Test2` to stage another copy. Avoid running as administrator. If a path is protected, use a writable game copy.

### If the opening movie is black

Setup also checks the five opening movies under `packages\core\data\movies` for a readable Bink header and an incomplete file. A warning does not block setup. In a partial installation the prologue can play audio over black after the opening text. Check `game_introduction.bik` as well as `game_intro_head.bik` and `game_intro_head2.bik`. Restore missing movies from your installed game or press Escape during the prologue to reach character creation. These checks cover the opening sequence only.

### If characters have white armor or blank portraits

Check for ERF archives under `packages\core\textures\high` and `packages\core\textures\medium`. On a fresh profile, automatic setup selects Medium if the hardware qualifies for High but only Medium archives are present. Low also uses the Medium pack. Other graphics settings still follow the hardware recommendation.

Saved preferences take priority. To fix an existing profile on a Medium-only installation, select **Options > Video > Texture Detail > Medium**, apply the change and restart the game. Restarting reloads models and portraits that still use cached textures. If both packs are absent, restore them from your original installation. Setup checks for archive names and minimum sizes. Verify any damaged files using your game installer.

## Test a save safely

Close the game. Copy one **character folder** from your usual `Documents\BioWare\Dragon Age\Characters` into `DAOPhase5\UserData\BioWare\Dragon Age\Characters`. Preserve its `Saves` subdirectory and metadata. Relaunch and choose **Load Game**. Keep your original save and use a separate save slot in the test build. Do not assume every campaign or modded save can round-trip.

For a startup failure, check the prerequisites and keep the executable, both adapter DLLs and all three helpers together. Look in `UserData\BioWare\Dragon Age\Logs` for a game log. The 32-bit helper processes run automatically. To remove this build, close it, back up any saves you want from `UserData`, then remove only the new port folder. The original launcher and `bin_ship` still work independently.
