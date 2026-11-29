# Windows packaging

- `dw8xl-runtime.rc`, `dw8xl-runtime.manifest`, `dw8xl-gpu-caps.rc`, `play.rc`,
  `play.c`: resources and the small `sanctuary-play.exe` stub, built by `gpu/CMakeLists.txt`.
- `cross-build.sh`, `cross-toolchain.cmake`, `msys2_fetch.py`: SanctuaryPort's cross-build from
  Linux (MSYS2 CLANG64 libraries fetched into `out/win/root`); not tested with this port.
- `build_dlss.sh`: the optional DLSS bridge (needs NVIDIA's SDK, not included).

The release folder is made by `tools/make_release.py` (see `docs/BUILDING.md`).
