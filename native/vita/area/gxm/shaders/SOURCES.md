# GXM shader provenance

[ClassiCube at `25a9f75c0edaa71efaf987be6d7ea6a4755fa422`](https://github.com/ClassiCube/ClassiCube/tree/25a9f75c0edaa71efaf987be6d7ea6a4755fa422/misc/vita)
provides the five Cg sources and matching precompiled programs used here.
Copyright © 2014–2024 UnknownShadow200. The applicable BSD-3-Clause terms
from the project's `license.txt` are in [LICENSE](LICENSE). Include this
notice with binaries.

The source files match `misc/vita/<name>.cg` with LF line endings and trailing
whitespace removed. Each `<name>_gxp.h` wraps `misc/vita/gxp/<name>.gxp` in
a 16-byte-aligned C++ array. All bytes, including trailing padding, match
the upstream binary. No shader compiler or extra Vita runtime module is
needed. The host layout test checks the GXP signatures, lengths, alignment
and byte hashes. To audit against an upstream checkout, compare the SHA-256
digests below to `sha256sum misc/vita/gxp/*.gxp`.

| Program | SHA-256 of the original GXP file |
| --- | --- |
| `colored_v` | `bebe80d92d23363133d05a3972c9f579a59bd9bcaeb25d6cdb3fd394a8c181e6` |
| `colored_none_f` | `7ca4303872269c8a821e1439ecaaa2e25c3e44edd4e618a8e30d164cc1fa6427` |
| `textured_v` | `dc1bbd485d8e89b849b4b003d65392ce5a488f8dbca6cb732938c9b668d8129e` |
| `textured_none_f` | `e715a5897aaea9a3544881ffbceccf4389242440a79e55c367271b0846754374` |
| `textured_alpha_none_f` | `87f6c6adb53aab8d2b16e7f52a5450cb28cc07873d2b95f85c79e5e7bcf97258` |
