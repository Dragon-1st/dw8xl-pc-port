"""Downloads a portable MSVC (compiler, linker, static CRT) and the Windows SDK libraries from
Microsoft's Visual Studio servers into a folder, without installing anything (no registry, no
Visual Studio Installer). Only for building gpu/dlss_bridge (NVIDIA's DLSS library is MSVC only).

    python tools/portable_msvc.py [--root toolchain/msvc] --accept-license

Running it means accepting the Visual Studio Build Tools license:
https://visualstudio.microsoft.com/license-terms/vs2022-ga-diagnosticbuildtools/

The method follows the publicly documented VS channel/manifest layout (as used by the
portable-msvc script of Martins Mozeiko, public domain). Writes <root>/env.json with the
PATH / INCLUDE / LIB to use.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

CHANNEL = 'https://aka.ms/vs/17/release/channel'
SDK_MSIS = [
    'Windows SDK for Windows Store Apps Headers-x86_en-us.msi',
    'Windows SDK for Windows Store Apps Libs-x86_en-us.msi',
    'Windows SDK for Windows Store Apps Tools-x86_en-us.msi',
    'Universal CRT Headers Libraries and Sources-x86_en-us.msi',
    'Windows SDK Desktop Headers x64-x86_en-us.msi',
    'Windows SDK Desktop Headers x86-x86_en-us.msi',
    'Windows SDK Desktop Libs x64-x86_en-us.msi',
    'Windows SDK Desktop Tools x64-x86_en-us.msi',
]


def fetch(url, target=None, sha256=None, retries=5):
    for attempt in range(retries):
        try:
            with urllib.request.urlopen(url, timeout=120) as response:
                data = response.read()
            break
        except OSError as error:
            if attempt == retries - 1:
                raise
            print(f'  retry ({error})')
    if sha256 and hashlib.sha256(data).hexdigest().lower() != sha256.lower():
        raise RuntimeError(f'checksum mismatch: {url}')
    if target:
        Path(target).parent.mkdir(parents=True, exist_ok=True)
        Path(target).write_bytes(data)
    return data


def version_key(text):
    return tuple(int(p) for p in re.findall(r'\d+', text))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parent.parent / 'toolchain' / 'msvc')
    parser.add_argument('--accept-license', action='store_true')
    args = parser.parse_args()
    if not args.accept_license:
        sys.exit('Pass --accept-license to accept the Visual Studio Build Tools license.')
    root = args.root.resolve()
    downloads = root / 'downloads'
    downloads.mkdir(parents=True, exist_ok=True)

    channel = json.loads(fetch(CHANNEL))
    item = next(i for i in channel['channelItems'] if i['id'] == 'Microsoft.VisualStudio.Manifests.VisualStudio')
    manifest = json.loads(fetch(item['payloads'][0]['url']))
    packages = {}
    for p in manifest['packages']:
        packages.setdefault(p['id'].lower(), []).append(p)

    def first(pid):
        candidates = packages.get(pid.lower(), [])
        for p in candidates:
            if p.get('language') in (None, 'en-US', 'neutral'):
                return p
        return candidates[0] if candidates else None

    msvc_versions = sorted({m.group(1) for k in packages
                            if (m := re.fullmatch(r'microsoft\.vc\.([\d.]+)\.tools\.hostx64\.targetx64\.base', k))},
                           key=version_key)
    msvc = msvc_versions[-1]
    sdk_ids = sorted((k for k in packages if re.fullmatch(r'win1[01]sdk_10\.0\.\d+', k)), key=version_key)
    sdk_id = sdk_ids[-1]
    print(f'MSVC {msvc}, {sdk_id}')

    vsix = [f'microsoft.vc.{msvc}.tools.hostx64.targetx64.base', f'microsoft.vc.{msvc}.tools.hostx64.targetx64.res.base',
            f'microsoft.vc.{msvc}.crt.headers.base', f'microsoft.vc.{msvc}.crt.x64.desktop.base',
            f'microsoft.vc.{msvc}.crt.x64.store.base']
    for pid in vsix:
        package = first(pid)
        if not package:
            print(f'  (missing {pid})')
            continue
        for payload in package['payloads']:
            path = downloads / Path(payload['fileName']).name
            print(f'  {pid}: {path.name}')
            if not path.is_file():
                fetch(payload['url'], path, payload.get('sha256'))
            with zipfile.ZipFile(path) as z:
                for name in z.namelist():
                    if name.startswith('Contents/') and not name.endswith('/'):
                        target = root / name[len('Contents/'):]
                        target.parent.mkdir(parents=True, exist_ok=True)
                        target.write_bytes(z.read(name))

    sdk = first(sdk_id)
    # The SDK component has no files itself: they are in the package it depends on.
    if not sdk.get('payloads'):
        sdk = first(next(iter(sdk['dependencies'])))
    payloads = {p['fileName'].replace('\\', '/').split('/')[-1]: p for p in sdk['payloads']}
    msis = []
    for name in SDK_MSIS:
        payload = payloads.get(name)
        if not payload:
            print(f'  (missing {name})')
            continue
        path = downloads / name
        print(f'  SDK: {name}')
        if not path.is_file():
            fetch(payload['url'], path, payload.get('sha256'))
        msis.append(path)
        for cab in sorted(set(re.findall(rb'[0-9a-f]{32}\.cab', path.read_bytes()))):
            cab = cab.decode()
            cab_payload = payloads.get(cab)
            if cab_payload and not (downloads / cab).is_file():
                fetch(cab_payload['url'], downloads / cab, cab_payload.get('sha256'))
    sdk_root = root / 'sdk'
    for msi in msis:
        # Administrative install: extracts the files only, nothing is registered.
        subprocess.run(['msiexec.exe', '/a', str(msi), '/quiet', '/qn', f'TARGETDIR={sdk_root}'], check=True)

    msvc_root = next((root / 'VC' / 'Tools' / 'MSVC').iterdir())
    kits = sdk_root / 'Windows Kits' / '10'
    sdk_version = sorted((kits / 'Include').iterdir(), key=lambda p: version_key(p.name))[-1].name
    env = {
        'PATH': [str(msvc_root / 'bin' / 'Hostx64' / 'x64'), str(kits / 'bin' / sdk_version / 'x64')],
        'INCLUDE': [str(msvc_root / 'include')] + [str(kits / 'Include' / sdk_version / d)
                                                  for d in ('ucrt', 'shared', 'um', 'winrt', 'cppwinrt')],
        'LIB': [str(msvc_root / 'lib' / 'x64'), str(kits / 'Lib' / sdk_version / 'ucrt' / 'x64'),
                str(kits / 'Lib' / sdk_version / 'um' / 'x64')],
    }
    (root / 'env.json').write_text(json.dumps(env, indent=2), encoding='utf-8')
    shutil.rmtree(downloads, ignore_errors=True)
    print(f'Done: {root / "env.json"}')


if __name__ == '__main__':
    main()
