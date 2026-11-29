"""Launch the locally built DW8XL Windows runtime."""

import argparse
import os
from pathlib import Path
import subprocess
import sys


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--timeout", type=int, default=0, help="watchdog in seconds (0 disables it)")
    args = parser.parse_args()
    if args.timeout < 0:
        parser.error("--timeout must be nonnegative")
    root = Path(__file__).resolve().parents[1]
    upstream = root / "reference" / "SanctuaryPort"
    probe = upstream / "out" / "gpu" / "dw8xl-runtime-dw8.exe"
    game = root / "dump" / "base"
    output = root / "build" / "native"
    user = root / "build" / "native-user"
    for path in (probe, game / "eboot.bin", game / "sce_sys" / "param.sfo"):
        if not path.is_file():
            parser.error(f"missing {path}")

    env = os.environ.copy()
    clang_bin = Path(env.get("MSYS2_ROOT", r"C:\msys64")) / "clang64" / "bin"
    env["PATH"] = f"{clang_bin}{os.pathsep}{env.get('PATH', '')}"
    env.setdefault("SANCTUARY_NGS2_SKIP_UNKNOWN", "1")
    env.setdefault("SANCTUARY_GPU_USER_DIR", str(user))
    output.mkdir(parents=True, exist_ok=True)
    user.mkdir(parents=True, exist_ok=True)

    try:
        for name in ("prepare", "link_libc", "link_modules", "function_starts", "content_profile"):
            subprocess.run(
                [sys.executable, str(upstream / "scripts" / f"{name}.py"), str(game), "--out", str(output)],
                cwd=upstream, check=True,
            )
        log = output / "run.log"
        print(f"Game log: {log}", flush=True)
        with log.open("wb") as stream:
            result = subprocess.run(
                [str(probe), str(output / "boot-linked.bin"), "--app0", str(game),
                 "--user", str(user), "--content-profile", str(output / "content.bin"),
                 "--timeout", str(args.timeout)],
                cwd=upstream, env=env, stdin=subprocess.DEVNULL, stdout=stream,
                stderr=subprocess.STDOUT,
            )
        if result.returncode:
            print(f"Runtime exited with {result.returncode}. See {log}", file=sys.stderr)
        return result.returncode
    except (OSError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
