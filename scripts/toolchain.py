"""The launcher's Build page: a portable MSYS2 CLANG64 toolchain (downloaded on first use, nothing
is installed system-wide) and the runtime build (build.sh) from the bundled or local source.

Every step takes `log(line)` for its output; they run on a worker thread.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import shutil
import subprocess
import urllib.request
import zipfile
from pathlib import Path

try:
    from i18n import tr          # launcher/i18n.py: the launcher's UI language
except ImportError:              # run without the launcher
    def tr(text):
        return text

MSYS2_URL = 'https://repo.msys2.org/distrib/msys2-x86_64-latest.sfx.exe'
# Optional download mirrors (the official servers are slow from mainland China). pacman still
# falls back to the official servers listed after the mirror.
MIRRORS = {'tuna': 'https://mirrors.tuna.tsinghua.edu.cn/msys2',
           'ustc': 'https://mirrors.ustc.edu.cn/msys2'}
MIRROR_MARK = '## Download mirror chosen in the DW8XL launcher (next line)'
PACKAGES = ('git patch '
            'mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja '
            'mingw-w64-clang-x86_64-pkgconf mingw-w64-clang-x86_64-python '
            'mingw-w64-clang-x86_64-vulkan-headers mingw-w64-clang-x86_64-vulkan-loader '
            'mingw-w64-clang-x86_64-vulkan-memory-allocator mingw-w64-clang-x86_64-glslang '
            'mingw-w64-clang-x86_64-sdl3 mingw-w64-clang-x86_64-fmt mingw-w64-clang-x86_64-boost '
            'mingw-w64-clang-x86_64-robin-map mingw-w64-clang-x86_64-xxhash mingw-w64-clang-x86_64-ffmpeg '
            'mingw-w64-clang-x86_64-zydis mingw-w64-clang-x86_64-spirv-tools '
            'mingw-w64-clang-x86_64-spirv-headers mingw-w64-clang-x86_64-spirv-cross').split()
NO_WINDOW = getattr(subprocess, 'CREATE_NO_WINDOW', 0)


class BuildError(Exception):
    pass


def posix(path):
    """C:\\a\\b -> /c/a/b for the MSYS2 shell."""
    path = Path(path).resolve()
    return '/' + path.drive[0].lower() + path.as_posix()[2:]


def stream(args, log, env=None, cwd=None):
    """Runs a command, passing each output line to log; raises BuildError on failure."""
    log('$ ' + ' '.join(str(a) for a in args))
    process = subprocess.Popen([str(a) for a in args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               stdin=subprocess.DEVNULL, env=env, cwd=cwd, creationflags=NO_WINDOW,
                               text=True, encoding='utf-8', errors='replace', bufsize=1)
    for line in process.stdout:
        log(line.rstrip())
    if process.wait():
        raise BuildError(f'{Path(str(args[0])).name} failed (exit code {process.returncode})')


class Toolchain:
    def __init__(self, root, mirror=''):
        self.root = Path(root)            # .../msys64
        self.mirror = MIRRORS.get(mirror, '')

    @property
    def clang_bin(self):
        return self.root / 'clang64' / 'bin'

    def ready(self):
        return (self.clang_bin / 'clang.exe').is_file() and (self.clang_bin / 'cmake.exe').is_file()

    def bash(self, script, log, cwd=None):
        env = {k: v for k, v in os.environ.items() if not k.startswith(('MSYS', 'MINGW', 'SANCTUARY_'))}
        env.update(MSYSTEM='CLANG64', CHERE_INVOKING='1', MSYS2_PATH_TYPE='minimal', LANG='C.UTF-8')
        stream([self.root / 'usr' / 'bin' / 'bash.exe', '-lc', script], log, env=env, cwd=cwd)

    def install(self, log, progress=lambda text: None):
        """Downloads MSYS2 (if missing) and the CLANG64 packages the runtime needs."""
        if not (self.root / 'usr' / 'bin' / 'bash.exe').is_file():
            parent = self.root.parent
            parent.mkdir(parents=True, exist_ok=True)
            archive = parent / 'msys2-base.sfx.exe'
            progress(tr('下载 MSYS2 …'))
            url = f'{self.mirror}/distrib/msys2-x86_64-latest.sfx.exe' if self.mirror else MSYS2_URL
            log(f'Downloading {url}')
            with urllib.request.urlopen(url, timeout=60) as response, open(archive, 'wb') as out:
                total = int(response.headers.get('Content-Length') or 0)
                done = 0
                while chunk := response.read(1 << 20):
                    out.write(chunk)
                    done += len(chunk)
                    if total:
                        progress(tr('下载 MSYS2 … {}%').format(done * 100 // total))
            progress(tr('解压 MSYS2 …'))
            stream([archive, '-y', f'-o{parent}'], log)     # creates parent/msys64
            archive.unlink(missing_ok=True)
            progress(tr('初始化 MSYS2 …'))
            self.bash('true', log)                         # first start: keyring, home folder
        self.set_mirror(log)
        # pacman's signing keyring: the first interactive start makes it, a headless one does not.
        progress(tr('初始化软件包密钥 …'))
        self.bash('[ -d /etc/pacman.d/gnupg ] || { pacman-key --init && pacman-key --populate; }', log)
        progress(tr('更新软件包数据库 …'))
        self.bash('pacman -Syu --noconfirm --disable-download-timeout', log)
        self.bash('pacman -Syu --noconfirm --disable-download-timeout', log)  # after a core update
        progress(tr('安装编译工具与依赖库（约 1.5 GB）…'))
        self.bash('pacman -S --needed --noconfirm --disable-download-timeout ' + ' '.join(PACKAGES), log)
        if not self.ready():
            raise BuildError(tr('工具链安装不完整'))

    def set_mirror(self, log):
        """Puts the chosen mirror first in pacman's server lists (or removes it again). The line
        is marked by a comment line above it: pacman reads no comment after a Server URL."""
        for name, path in (('mirrorlist.mingw', '/mingw/$repo/'), ('mirrorlist.msys', '/msys/$arch/')):
            file = self.root / 'etc' / 'pacman.d' / name
            if not file.is_file():
                continue
            lines = file.read_text(encoding='utf-8').splitlines()
            while MIRROR_MARK in lines:
                del lines[lines.index(MIRROR_MARK):lines.index(MIRROR_MARK) + 2]
            if self.mirror:
                lines[0:0] = [MIRROR_MARK, f'Server = {self.mirror}{path}']
            file.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
        if self.mirror:
            log(f'pacman mirror: {self.mirror}')


def unpack_source(archive, target, log):
    """Extracts the bundled source archive (a fresh copy each build; out/ is kept for speed)."""
    target = Path(target)
    keep = target / 'out'
    for item in target.iterdir() if target.is_dir() else ():
        if item != keep:
            shutil.rmtree(item) if item.is_dir() else item.unlink()
    target.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(archive) as z:
        names = z.namelist()
        prefix = names[0].split('/')[0] + '/' if all(n.startswith(names[0].split('/')[0] + '/') for n in names) else ''
        for name in names:
            relative = name[len(prefix):]
            if not relative:
                continue
            path = target / relative
            if name.endswith('/'):
                path.mkdir(parents=True, exist_ok=True)
            else:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(z.read(name))
    log(f'Source: {len(names)} files in {target}')


def forget_moved_build(source, log):
    """Removes out/gpu when CMake configured it for another folder: after the DW8XL folder was moved
    (G:\\PS4DW8XL to K:\\357\\PS4DW8XL), cmake refused the old cache ("does not match the source ...
    used to generate cache") and every build failed (GitHub #5). The cache also holds the old
    toolchain's compiler paths, so the whole folder goes; the next build configures it anew."""
    gpu = Path(source) / 'out' / 'gpu'
    try:
        cache = (gpu / 'CMakeCache.txt').read_text(encoding='utf-8', errors='replace')
    except OSError:
        return
    home = next((line.split('=', 1)[1].strip() for line in cache.splitlines()
                 if line.startswith('CMAKE_HOME_DIRECTORY:')), '')
    here = (Path(source).resolve() / 'gpu').as_posix()
    if home and os.path.normcase(os.path.normpath(home)) != os.path.normcase(os.path.normpath(here)):
        log(f'Build folder was configured for {home}; the folder moved, configuring it again')
        shutil.rmtree(gpu, ignore_errors=True)


def build(toolchain, source, log, progress=lambda text: None):
    """bash build.sh in `source`; returns the built dw8xl-runtime.exe."""
    progress(tr('编译运行时（首次约 15–30 分钟）…'))
    forget_moved_build(source, log)
    toolchain.bash(f"cd '{posix(source)}' && bash build.sh", log)
    exe = Path(source) / 'out' / 'dw8xl-runtime.exe'
    if not exe.is_file():
        raise BuildError(tr('没有生成 dw8xl-runtime.exe'))
    return exe
