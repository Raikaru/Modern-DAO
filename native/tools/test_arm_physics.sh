#!/usr/bin/env bash
# Build only native/physics and run its tests under ARMv7 Linux user-mode QEMU.
# Usage and optional inputs are documented in native/physics/ARM.md.
set -euo pipefail

if (( $# != 1 )) || [[ ! -f $1/include/box3d/box3d.h ]]; then
    echo "Usage: $0 /path/to/box3d" >&2
    exit 2
fi
box=$(cd "$1" && pwd -P)
native=$(cd "$(dirname "$0")/.." && pwd -P)
qemu=${ARM_QEMU:-qemu-arm}
runtime=${ARM_RUNTIME:-/usr/arm-linux-gnueabihf}
inputs=${DAO_PHYSICS_INPUTS:-}
control=${DAO_PHYSICS_CONTROL:-}
if [[ -n $control && -z $inputs ]]; then
    echo "DAO_PHYSICS_CONTROL requires DAO_PHYSICS_INPUTS" >&2
    exit 2
fi
if [[ ! -f $runtime/lib/ld-linux-armhf.so.3 ]]; then
    echo "Set ARM_RUNTIME to the armhf directory containing lib/ld-linux-armhf.so.3" >&2
    exit 2
fi
"$qemu" --version
toolchain=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=armv7)
if [[ -n ${ARM_TOOLCHAIN_FILE:-} ]]; then
    toolchain+=("-DCMAKE_TOOLCHAIN_FILE=$(realpath "$ARM_TOOLCHAIN_FILE")")
else
    toolchain+=("-DCMAKE_C_COMPILER=${ARM_CC:-arm-linux-gnueabihf-gcc}"
                "-DCMAKE_CXX_COMPILER=${ARM_CXX:-arm-linux-gnueabihf-g++}")
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/dao-arm.XXXXXXXX")
if [[ ${KEEP_ARM_BUILD:-0} == 1 ]]; then
    echo "Retaining $work"
else
    trap 'rm -rf -- "$work"' EXIT
fi

for mode in scalar neon; do
    build="$work/$mode"
    if [[ $mode == scalar ]]; then
        fpu=vfpv3-d16
        disable_simd=ON
        cpu=cortex-a15,neon=off,vfp-d32=off
    else
        fpu=neon
        disable_simd=OFF
        cpu=cortex-a15
    fi
    flags="-march=armv7-a -mfpu=$fpu -mfloat-abi=hard -ffp-contract=off"
    echo "Building $mode with $flags"
    cmake -S "$native" -B "$build" "${toolchain[@]}" -DCMAKE_BUILD_TYPE=Release \
        -DDAO_PHYSICS_ONLY=ON -DBUILD_TESTING=ON -DDAO_BOX3D_ROOT="$box" \
        -DBOX3D_DISABLE_SIMD="$disable_simd" -DCMAKE_DISABLE_FIND_PACKAGE_Git=TRUE \
        -DCMAKE_CROSSCOMPILING_EMULATOR="$qemu;-cpu;$cpu;-L;$runtime" \
        -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY="$build/lib" \
        -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags"
    cmake --build "$build" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

    # Inspect the objects in the archives. The linker can retain just the
    # startup object's attributes in an otherwise NEON-enabled executable.
    for archive in "$build"/lib/{libbox3d,libdao_collision}.a; do
        attrs=$(LC_ALL=C readelf -A "$archive")
        if ! grep -q 'Tag_CPU_arch: v7$' <<< "$attrs" ||
           ! grep -q 'Tag_ABI_VFP_args: VFP registers' <<< "$attrs"; then
            echo "Expected ARMv7 hard-float objects in $archive" >&2
            exit 1
        fi
        if grep -q 'Tag_Advanced_SIMD_arch: NEON' <<< "$attrs"; then
            [[ $mode == neon ]] || { echo "Unexpected NEON in $archive" >&2; exit 1; }
        elif [[ $mode == neon ]]; then
            echo "Missing NEON attributes in $archive" >&2
            exit 1
        fi
    done

    echo "Verified ARMv7 hard-float attributes for $mode"
    ctest --test-dir "$build" --no-tests=error --output-on-failure

    run=("$qemu" -cpu "$cpu" -L "$runtime")
    if [[ -n $inputs ]]; then
        "${run[@]}" "$build/dao_portable_mesh" "$inputs/meshes.bin" ${control:+"$control/meshes.csv"}
        "${run[@]}" "$build/dao_portable_cloth" "$inputs/meshes.bin" ${control:+"$control/cloth.csv"}
    fi
    if [[ -n $control ]]; then
        for area in "$inputs"/area*.bin; do
            name=$(basename "$area" .bin)
            echo "Running $name on $cpu"
            "${run[@]}" "$build/dao_campaign_queries" "$area" "$control/$name.csv"
        done
    fi
    if [[ -n ${DAO_GAME_ROOT:-} ]]; then
        # The archive reader expects one executable that accepts --attachments.
        {
            printf '#!/usr/bin/env bash\nexec '
            printf '%q ' "${run[@]}" "$build/dao_portable_cloth"
            printf '"$@"\n'
        } > "$build/cloth_runner"
        chmod +x "$build/cloth_runner"
        python3 -B "$native/tests/cloth_assets.py" "$DAO_GAME_ROOT" "$build/cloth_runner"
    fi
done
echo "ARMv7 scalar and NEON-enabled tests passed"
