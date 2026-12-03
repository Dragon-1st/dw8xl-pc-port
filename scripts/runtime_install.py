"""Installs a built runtime into a Runtime folder: dw8xl-runtime.exe, the DLLs it loads from an MSYS2
CLANG64 bin folder, and the license files of the MSYS2 packages those DLLs come from.

Used by tools/make_release.py and by the launcher's Build page (with its own portable MSYS2).

SPDX-License-Identifier: GPL-2.0-or-later
"""
import shutil
import subprocess
from pathlib import Path

SYSTEM_DLLS = {'vulkan-1.dll'}  # the graphics driver's
NL = '\n'
NO_WINDOW = getattr(subprocess, 'CREATE_NO_WINDOW', 0)


def _run(args):
    return subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding='utf-8',
                          errors='replace', creationflags=NO_WINDOW)


def dll_names(binary, clang_bin):
    out = _run([Path(clang_bin) / 'llvm-objdump.exe', '-p', binary]).stdout
    return [line.split('DLL Name:')[1].strip() for line in out.splitlines() if 'DLL Name:' in line]


def copy_dlls(exe, bin_dir, clang_bin):
    """Copies every DLL `exe` loads (recursively) that `clang_bin` has; Windows' own DLLs stay out."""
    clang_bin, bin_dir = Path(clang_bin), Path(bin_dir)
    todo, seen = [Path(exe)], set()
    while todo:
        for name in dll_names(todo.pop(), clang_bin):
            key = name.lower()
            if key in seen or key in SYSTEM_DLLS:
                continue
            seen.add(key)
            source = clang_bin / name
            if source.is_file():
                shutil.copy2(source, bin_dir / name)
                todo.append(source)
    return len(list(bin_dir.glob('*.dll')))


def copy_licenses(bin_dir, target, clang_bin):
    """The license folders of the packages owning the DLLs, and PACKAGES.txt (version and declared
    license of each; some packages ship no license file). Returns (package count, missing)."""
    msys_root = Path(clang_bin).parent.parent
    pacman = msys_root / 'usr' / 'bin' / 'pacman.exe'
    licenses = Path(clang_bin).parent / 'share' / 'licenses'
    available = {p.name.lower(): p for p in licenses.iterdir()} if licenses.is_dir() else {}
    target = Path(target)
    target.mkdir(parents=True, exist_ok=True)
    # One pacman call for all DLLs and one for all packages: each call reads the whole package
    # database, and one per DLL took minutes on slow disks after the build had finished (GitHub #4).
    dlls = [f'/clang64/bin/{dll.name}' for dll in sorted(Path(bin_dir).glob('*.dll'))]
    packages = set(_run([pacman, '-Qqo', *dlls]).stdout.split()) if dlls else set()
    details = {}
    if packages:
        for block in _run([pacman, '-Qi', *sorted(packages)]).stdout.split('\n\n'):
            fields = {l.split(':', 1)[0].strip(): l.split(':', 1)[1].strip()
                      for l in block.splitlines() if ':' in l and not l.startswith(' ')}
            if fields.get('Name'):
                details[fields['Name']] = [fields.get('Version', ''), fields.get('Licenses', '')]
    missing, rows = [], []
    for package in sorted(packages):
        source = available.get(package.removeprefix('mingw-w64-clang-x86_64-').lower())
        if source:
            shutil.copytree(source, target / package, dirs_exist_ok=True)
        else:
            missing.append(package)
        rows.append(f'{package:48} {" | ".join(details.get(package, []))}')
    (target / 'PACKAGES.txt').write_text(
        'DLLs in bin/ come from these MSYS2 CLANG64 packages (name, version | declared license).' + NL
        + 'Sources: https://packages.msys2.org and https://github.com/msys2/MINGW-packages.' + NL
        + 'Packages without a folder here ship no license file; their license is the declared one.' + NL * 2
        + NL.join(rows) + NL, encoding='utf-8')
    return len(packages), missing


def install_runtime(built_exe, runtime_dir, clang_bin):
    """Replaces Runtime/bin and Runtime/licenses with the built runtime and its DLLs."""
    runtime_dir = Path(runtime_dir)
    bin_dir = runtime_dir / 'bin'
    if bin_dir.exists():
        shutil.rmtree(bin_dir)
    bin_dir.mkdir(parents=True)
    shutil.copy2(built_exe, bin_dir / 'dw8xl-runtime.exe')
    count = copy_dlls(bin_dir / 'dw8xl-runtime.exe', bin_dir, clang_bin)
    if (runtime_dir / 'licenses').exists():
        shutil.rmtree(runtime_dir / 'licenses')
    packages, missing = copy_licenses(bin_dir, runtime_dir / 'licenses', clang_bin)
    return count, packages, missing
