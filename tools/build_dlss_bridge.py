"""Builds gpu/dlss_bridge into sanctuary_dlss.dll with a portable MSVC (tools/portable_msvc.py)
and the NVIDIA DLSS SDK (github.com/NVIDIA/DLSS: include/ and lib/Windows_x86_64/x64/nvsdk_ngx_s.lib).

    python tools/build_dlss_bridge.py [--msvc toolchain/msvc] [--sdk toolchain/dlss-sdk]
                                      [--vulkan toolchain/vk-include] [--out out/dlss]

The port loads sanctuary_dlss.dll and NVIDIA's nvngx_dlss.dll at run time from next to
dw8xl-runtime.exe (gpu/shadps4/video_core/renderer_vulkan/vk_dlss.h); without them nothing changes.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import json
import os
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--msvc', type=Path, default=ROOT / 'toolchain' / 'msvc')
    parser.add_argument('--sdk', type=Path, default=ROOT / 'toolchain' / 'dlss-sdk')
    parser.add_argument('--vulkan', type=Path, default=ROOT / 'toolchain' / 'vk-include',
                        help='a folder with only vulkan/ and vk_video/ (Vulkan-Headers)')
    parser.add_argument('--out', type=Path, default=ROOT / 'out' / 'dlss')
    args = parser.parse_args()
    paths = json.loads((args.msvc / 'env.json').read_text(encoding='utf-8'))
    env = dict(os.environ)
    env['PATH'] = os.pathsep.join(paths['PATH'] + [env.get('PATH', '')])
    env['INCLUDE'] = os.pathsep.join(paths['INCLUDE'])
    env['LIB'] = os.pathsep.join(paths['LIB'])
    args.out.mkdir(parents=True, exist_ok=True)
    source = ROOT / 'gpu' / 'dlss_bridge' / 'sanctuary_dlss_bridge.cpp'
    lib = args.sdk / 'lib' / 'Windows_x86_64' / 'x64' / 'nvsdk_ngx_s.lib'
    command = [str(Path(paths['PATH'][0]) / 'cl.exe'), '/nologo', '/LD', '/MT', '/O2', '/std:c++20', '/EHsc', '/utf-8',
               '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', f'/I{args.sdk / "include"}', f'/I{args.vulkan}',
               f'/I{source.parent}', str(source), f'/Fo{args.out}\\', f'/Fe{args.out / "sanctuary_dlss.dll"}',
               '/link', str(lib), 'advapi32.lib', 'user32.lib', 'shell32.lib', 'ole32.lib', 'version.lib']
    subprocess.run(command, env=env, check=True, cwd=args.out)
    print(f'{args.out / "sanctuary_dlss.dll"}')


if __name__ == '__main__':
    main()
