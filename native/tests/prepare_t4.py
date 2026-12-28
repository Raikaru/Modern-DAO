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
    selected = [root / 'renderer.cpp', root / 'renderer.h', root / 'tests/raster.cpp',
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


def prepare():
    import inspect
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('build', type=Path, help='CMake build containing the generated shaders')
    cli.add_argument('output', type=Path, help='New .py file outside the repository')
    cli.add_argument('--include', type=Path, default=Path('/usr/include'))
    args = cli.parse_args()
    files = collect(args.build, args.include)
    payload = base64.b64encode(zlib.compress(json.dumps(files).encode('utf8'), 9))
    with args.output.open('x', encoding='utf8') as out:
        out.write('import base64, json, zlib\nfrom pathlib import Path\n\n')
        out.write(inspect.getsource(run))
        out.write('\nrun(json.loads(zlib.decompress(base64.b64decode(' + repr(payload) + '))))\n')


if __name__ == '__main__':
    prepare()
