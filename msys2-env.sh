# Sourced by the Windows build/run scripts: puts the MSYS2 CLANG64 toolchain first on PATH.
# MSYS2_ROOT overrides the default C:/msys64. Inside an MSYS2 shell (the launcher's portable
# toolchain included) without MSYS2_ROOT, that installation's own /clang64 is used.
if [[ -z ${MSYS2_ROOT:-} && -d /clang64/bin && -n ${MSYSTEM:-} ]]; then
    msys2_root=""
else
    msys2_root=${MSYS2_ROOT:-/c/msys64}
fi
if [[ -d $msys2_root/clang64/bin ]]; then
    export PATH="$msys2_root/clang64/bin:$msys2_root/usr/bin:$PATH"
    export MSYSTEM=CLANG64
fi
