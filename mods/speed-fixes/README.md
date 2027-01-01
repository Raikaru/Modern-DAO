# Speed fixes for the original game

A [DAOLib](https://github.com/Whocares66-Dev/DAOLib) plugin that reduces
processor work in the original 32-bit Dragon Age: Origins 1.05. It is separate
from the 64-bit port in the rest of this repository.

| Change | Gain in one test spot |
|---|---|
| Limit the resource sweep, mouse hit test and sound update | about 18%, measured |
| Limit cursor locking in full screen | about 1%, from timing the function |
| Remember where game objects are (off by default) | about 2%, estimated, not measured |

Measured on one PC with the Steam version and V-sync off. With V-sync on, the
gain only shows where the game runs below the display's refresh rate.

## Build

Needs Visual Studio 2022, CMake, Ninja, vcpkg and DAOLib (tested at `49ba749`)
with its submodules. In an "x86 Native Tools Command Prompt", from this folder:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=/EHsc -DDAOLIB_DIR=C:/path/to/DAOLib -DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x86-windows-static-md
cmake --build build
```

## Install

Install DAOLib, then copy `build/daolib/plugins/daospeed/daospeed.dll` to
`bin_ship/daolib/plugins/daospeed/`. Back up your saves first.

## Switches

Empty files beside the DLL:

- `off.flag` bypasses the changes, also while the game runs.
- `lookup.flag`, present when the game starts, turns on the object lookup
  shortcut. It is experimental: back up your saves.
- `check.flag` compares every remembered object with the game's own search and
  writes the counts to `speed.log`, also while the game runs.

## Licence

GPL-3.0-or-later, as DAOLib. See `LICENSE`.
