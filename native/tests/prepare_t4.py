"""Prepare a single-file headless T4 test from local sources and Khronos headers.

The output contains the Linux renderer, its compiled shaders and the synthetic
raster test. Run on a Linux T4 host with g++, libvulkan.so.1 and the NVIDIA EGL
driver. This utility does not access an account, allocate a VM or read game data.
"""
import argparse
import base64
import json
from pathlib import Path
import re
import zlib


def collect(build, include):
    root = Path(__file__).resolve().parents[1]
    selected = [root / 'renderer.cpp', root / 'renderer.h', root / 'vulkan_frames.h',
                root / 'tests/raster.cpp',
                build / 'scene_vert.h', build / 'scene_frag.h']
    files = {path.name: path.read_text(encoding='utf8') for path in selected}
    # Only the platform-neutral Vulkan C declarations are needed on a VM.
    # Retain the copyright and SPDX notices in the Khronos headers.
    pending = ['vulkan/vulkan.h', 'vulkan/vulkan_core.h', 'vulkan/vk_platform.h']
    while pending:
        name = pending.pop()
        if name in files:
            continue
        files[name] = (include / name).read_text(encoding='utf8')
        if name == 'vulkan/vulkan.h':
            continue
        for child in re.findall(r'^\s*#include\s+"([^"]+)"', files[name], re.M):
            if re.fullmatch(r'vk_video/[a-z0-9_]+\.h', child):
                pending.append(child)
            elif name.startswith('vk_video/') and re.fullmatch(r'[a-z0-9_]+\.h', child):
                pending.append('vk_video/' + child)
    return files


def run(files):
    import os
    import subprocess
    import tempfile

    with tempfile.TemporaryDirectory(prefix='dao-vulkan-') as temp:
        base = Path(temp)
        for name, content in files.items():
            target = base / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding='utf8')
        subprocess.run(['g++', '-std=c++17', '-O2', '-I.', 'renderer.cpp', 'raster.cpp',
                        '-l:libvulkan.so.1', '-o', 'raster'], cwd=base, check=True, timeout=90)
        # Compute images can have the NVIDIA libraries but no ICD manifest.
        # Scope this choice to the child process, leaving the system untouched.
        manifest = base / 'nvidia.json'
        manifest.write_text(json.dumps({
            'file_format_version': '1.0.0',
            'ICD': {'library_path': 'libEGL_nvidia.so.0', 'api_version': '1.3.0'}
        }), encoding='utf8')
        env = dict(os.environ, VK_ICD_FILENAMES=str(manifest), VK_DRIVER_FILES=str(manifest),
                   XDG_RUNTIME_DIR=temp, __GL_SHADER_DISK_CACHE='0')
        subprocess.run(['./raster', '--require-t4'], cwd=base, env=env, check=True, timeout=90)
        if 'bench.cpp' not in files:
            return
        compile_args = ['g++', '-std=c++17', '-O3', '-I.']
        subprocess.run([*compile_args, 'renderer.cpp', 'bench.cpp', '-l:libvulkan.so.1', '-o', 'bench'],
                       cwd=base, check=True, timeout=90)
        cases = [('serial', ['./bench', '1200', '--serial', '--no-batch']),
                 ('unbatched', ['./bench', '1200', '--no-batch']),
                 ('batched', ['./bench', '1200', '--serial']),
                 ('both', ['./bench', '1200'])]
        if 'baseline/renderer.cpp' in files:
            subprocess.run([*compile_args, '-DDAO_SYNC_BASELINE', 'baseline/renderer.cpp',
                            'baseline/bench.cpp', '-l:libvulkan.so.1', '-o', 'previous'],
                           cwd=base, check=True, timeout=90)
            cases.insert(0, ('previous', ['./previous', '1200']))
        expected = None
        for trial in range(4):
            for name, args in (cases if trial % 2 == 0 else reversed(cases)):
                run = subprocess.run(args, cwd=base, env=env, capture_output=True, text=True, timeout=60)
                if run.returncode:
                    raise RuntimeError(run.stderr[:512])
                results = run.stdout.splitlines()
                if not results[0].startswith('adapter=Tesla T4 hardware=1'):
                    raise RuntimeError('Benchmark adapter changed')
                checksum = results[1].split('pixel_sum=')[1]
                if expected is not None and checksum != expected:
                    raise RuntimeError('Rendered images differ between variants')
                expected = checksum
                print('trial', trial, name, checksum, results[-1], flush=True)


def prepare():
    import inspect
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('build', type=Path, help='CMake build containing the generated shaders')
    cli.add_argument('output', type=Path, help='New .py file outside the repository')
    cli.add_argument('--include', type=Path, default=Path('/usr/include'))
    cli.add_argument('--benchmark', action='store_true', help='Also time four synthetic scene variants')
    cli.add_argument('--baseline', type=Path, help='Reference renderer.{cpp,h} and its two generated shader headers')
    args = cli.parse_args()
    files = collect(args.build, args.include)
    if args.benchmark or args.baseline:
        source = Path(__file__).resolve().parents[1] / 'benchmarks/render.cpp'
        files['bench.cpp'] = source.read_text(encoding='utf8')
    if args.baseline:
        files['baseline/bench.cpp'] = files['bench.cpp']
        for name in ('renderer.cpp', 'renderer.h', 'scene_vert.h', 'scene_frag.h'):
            files['baseline/' + name] = (args.baseline / name).read_text(encoding='utf8')
    payload = base64.b64encode(zlib.compress(json.dumps(files).encode('utf8'), 9))
    with args.output.open('x', encoding='utf8') as out:
        out.write('import base64, json, zlib\nfrom pathlib import Path\n\n')
        out.write(inspect.getsource(run))
        out.write('\nrun(json.loads(zlib.decompress(base64.b64decode(' + repr(payload) + '))))\n')


if __name__ == '__main__':
    prepare()
