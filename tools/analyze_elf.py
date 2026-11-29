#!/usr/bin/env python3
"""分析已解密的 PS4 ELF64 (eboot.bin / .prx) 基础结构与动态库依赖。"""

import argparse
import hashlib
import json
import os
import struct
import sys

ELF_MAGIC = b"\x7fELF"
PS4_SELF_MAGIC = b"\x4f\x15\x3d\x1d"

PT_LOAD = 1
PT_DYNAMIC = 2

DT_NULL = 0
DT_NEEDED = 1
DT_STRTAB = 5
DT_STRSZ = 10
DT_SONAME = 14
DT_SCE_SYMTAB = 0x61000039
DT_SCE_SYMENT = 0x6100003B
DT_SCE_SYMTABSZ = 0x6100003F

ELF64_SYMBOL = struct.Struct("<IBBHQQ")
SHN_UNDEF = 0


def vaddr_to_offset(vaddr: int, phdrs: list[tuple]) -> int | None:
    for p_type, p_offset, p_vaddr, p_filesz in phdrs:
        if p_type == PT_LOAD and p_vaddr <= vaddr < p_vaddr + p_filesz:
            return p_offset + (vaddr - p_vaddr)
    return None


def unwrap_self_if_needed(raw_data: bytes) -> bytes:
    """读取未加密且未压缩的 SELF 中的 ELF64 数据。"""
    if raw_data[:4] == ELF_MAGIC:
        return raw_data
    if raw_data[:4] != PS4_SELF_MAGIC:
        raise ValueError(f"不是有效的 ELF 或 PS4 SELF 文件 (magic: {raw_data[:4].hex(' ')})")

    count, = struct.unpack_from("<H", raw_data, 24)
    elf_base = 32 + count * 32
    ehdr = raw_data[elf_base:elf_base + 64]
    if len(ehdr) < 64 or ehdr[:4] != ELF_MAGIC:
        raise ValueError("SELF 内部未找到有效 ELF64 头")

    e_phoff, _e_shoff, _e_flags, _e_ehsize, e_phentsize, e_phnum = struct.unpack_from("<QQIHHH", ehdr, 32)
    header_end = max(64, e_phoff + e_phnum * e_phentsize) if e_phnum else 64
    if (e_phnum and e_phentsize < 56) or elf_base + header_end > len(raw_data):
        raise ValueError("SELF 内部 ELF64 Program Headers 格式无效或超出文件范围")
    phdrs = [
        struct.unpack_from("<IIQQQQQQ", raw_data, elf_base + e_phoff + i * e_phentsize)
        for i in range(e_phnum)
    ]
    end = max((p[2] + p[5] for p in phdrs if p[5]), default=header_end)
    end = max(header_end, end)
    if end > len(raw_data):
        raise ValueError("不支持 ELF 文件跨度大于封装文件的 SELF")
    elf = bytearray(end)
    elf[:header_end] = raw_data[elf_base:elf_base + header_end]

    for i in range(count):
        flags, off, size, _mem = struct.unpack_from("<QQQQ", raw_data, 32 + i * 32)
        if not (flags & 0x800):
            continue
        if flags & 10:
            raise ValueError("仅支持未加密且未压缩的 SELF 段")
        idx = (flags >> 20) & 4095
        if idx < len(phdrs):
            p_offset = phdrs[idx][2]
            if off + size > len(raw_data) or p_offset + size > len(elf):
                raise ValueError("SELF 段超出文件范围")
            elf[p_offset:p_offset + size] = raw_data[off:off + size]
    return bytes(elf)


def read_sce_imports(blob: bytes, strtab: bytes, tags: dict[int, int]) -> list[str] | None:
    if DT_SCE_SYMTAB not in tags or DT_SCE_SYMTABSZ not in tags:
        return None

    start = tags[DT_SCE_SYMTAB]
    size = tags[DT_SCE_SYMTABSZ]
    if (
        tags.get(DT_SCE_SYMENT, ELF64_SYMBOL.size) != ELF64_SYMBOL.size
        or size % ELF64_SYMBOL.size
        or start + size > len(blob)
    ):
        raise ValueError("SCE 动态符号表大小无效或超出 PT_SCE_DYNLIBDATA 范围")

    imports = []
    for name, _info, _other, section, _value, _size in ELF64_SYMBOL.iter_unpack(
        memoryview(blob)[start:start + size]
    ):
        if section != SHN_UNDEF or not name:
            continue
        end = strtab.find(b"\x00", name)
        if end == -1:
            raise ValueError("SCE 导入符号名称超出字符串表范围")
        imports.append(strtab[name:end].decode("utf-8", errors="replace"))
    return imports


def analyze_elf(path: str, *, as_json: bool = False) -> int:
    if not os.path.isfile(path):
        print(f"错误：找不到文件 {path}", file=sys.stderr)
        return 1

    try:
        with open(path, "rb") as f:
            raw_data = f.read()
    except OSError as error:
        print(f"[!] {path}: {error.strerror}", file=sys.stderr)
        return 1

    is_self = raw_data[:4] == PS4_SELF_MAGIC
    try:
        data = unwrap_self_if_needed(raw_data)
    except (ValueError, struct.error) as e:
        print(f"[!] {path}: {e}", file=sys.stderr)
        return 2

    if len(data) < 64:
        print("[!] 文件过小，无法读取 ELF64 文件头。", file=sys.stderr)
        return 2

    ehdr = data[:64]
    ei_class = ehdr[4]
    ei_data = ehdr[5]
    if ei_class != 2 or ei_data != 1:
        print(f"[!] 非小端 ELF64 文件 (class={ei_class}, data={ei_data})。", file=sys.stderr)
        return 2

    e_type, e_machine, _e_ver, e_entry, e_phoff, _e_shoff, _e_flags, _e_ehsize, e_phentsize, e_phnum = struct.unpack_from(
        "<HHIQQQIHHH", ehdr, 16
    )

    if e_phnum and (e_phentsize < 56 or e_phoff + e_phnum * e_phentsize > len(data)):
        print("[!] ELF64 Program Headers 格式无效或超出文件范围。", file=sys.stderr)
        return 2

    report = {
        "format": "SELF" if is_self else "ELF64",
        "source_bytes": len(raw_data),
        "source_sha256": hashlib.sha256(raw_data).hexdigest(),
        "elf_type": e_type,
        "machine": e_machine,
        "entry": e_entry,
        "program_header_count": e_phnum,
        "needed_modules": [],
        "needed": [],
        "soname": None,
        "imports": None,
    }

    if not as_json:
        fmt_label = "PS4 明文 SELF -> ELF64" if is_self else "ELF64"
        print(f"=== {fmt_label} 分析报告: {os.path.basename(path)} ===")
        print(f"文件大小 : {len(raw_data):,} bytes")
        print(f"ELF 类型 : 0x{e_type:04x} | 架构: 0x{e_machine:04x} (x86-64=0x003e)")
        print(f"入口地址 : 0x{e_entry:016x}")
        print(f"Program Headers: {e_phnum} 个 (偏移 0x{e_phoff:x})")

    PT_SCE_DYNLIBDATA = 0x61000000
    DT_SCE_NEEDED_MODULE = 0x6100000F
    DT_SCE_STRTAB = 0x61000035
    DT_SCE_STRSZ = 0x61000037

    phdrs = []
    dyn_offset = None
    dyn_filesz = 0
    sce_dynlib_offset = None
    sce_dynlib_filesz = 0

    for i in range(e_phnum):
        ph = data[e_phoff + i * e_phentsize : e_phoff + i * e_phentsize + 56]
        p_type, _p_flags, p_offset, p_vaddr, _p_paddr, p_filesz, _p_memsz, _p_align = struct.unpack(
            "<IIQQQQQQ", ph
        )
        phdrs.append((p_type, p_offset, p_vaddr, p_filesz))
        if p_type == PT_DYNAMIC:
            dyn_offset = p_offset
            dyn_filesz = p_filesz
        elif p_type == PT_SCE_DYNLIBDATA:
            sce_dynlib_offset = p_offset
            sce_dynlib_filesz = p_filesz

    if dyn_offset is None or dyn_filesz == 0:
        if as_json:
            print(json.dumps(report, indent=2))
        else:
            print("\n未找到 PT_DYNAMIC 段（可能是静态链接或非标准 ELF）。")
        return 0
    if dyn_offset + dyn_filesz > len(data) or dyn_filesz % 16:
        print("[!] PT_DYNAMIC 大小无效或超出文件范围。", file=sys.stderr)
        return 2

    dyn_data = data[dyn_offset:dyn_offset + dyn_filesz]

    strtab_vaddr = None
    strsz = 0
    sce_strtab_off = None
    sce_strsz = 0
    needed_offsets = []
    needed_modules = []
    soname_offset = None
    symbol_tags = {}

    for pos in range(0, len(dyn_data) - 15, 16):
        d_tag, d_val = struct.unpack_from("<qQ", dyn_data, pos)
        if d_tag == DT_NULL:
            break
        elif d_tag == DT_STRTAB:
            strtab_vaddr = d_val
        elif d_tag == DT_STRSZ:
            strsz = d_val
        elif d_tag == DT_NEEDED:
            needed_offsets.append(d_val)
        elif d_tag == DT_SONAME:
            soname_offset = d_val
        elif d_tag == DT_SCE_STRTAB:
            sce_strtab_off = d_val
        elif d_tag == DT_SCE_STRSZ:
            sce_strsz = d_val
        elif d_tag == DT_SCE_NEEDED_MODULE:
            needed_modules.append(d_val)
        elif d_tag in (DT_SCE_SYMTAB, DT_SCE_SYMENT, DT_SCE_SYMTABSZ):
            symbol_tags[d_tag] = d_val
    else:
        print("[!] PT_DYNAMIC 缺少 DT_NULL。", file=sys.stderr)
        return 2

    if sce_dynlib_offset is not None and sce_strtab_off is not None:
        if (
            sce_dynlib_offset + sce_dynlib_filesz > len(data)
            or sce_strtab_off + sce_strsz > sce_dynlib_filesz
        ):
            print("[!] SCE 动态数据或字符串表超出文件范围。", file=sys.stderr)
            return 2
        blob = data[sce_dynlib_offset:sce_dynlib_offset + sce_dynlib_filesz]
        strtab = blob[sce_strtab_off:sce_strtab_off + (sce_strsz or len(blob) - sce_strtab_off)]
        try:
            report["imports"] = read_sce_imports(blob, strtab, symbol_tags)
        except ValueError as error:
            print(f"[!] {path}: {error}", file=sys.stderr)
            return 2
    elif strtab_vaddr is not None:
        strtab_off = vaddr_to_offset(strtab_vaddr, phdrs)
        if strtab_off is None:
            strtab_off = strtab_vaddr
        read_len = strsz if strsz > 0 else 65536
        strtab = data[strtab_off:strtab_off + read_len]
    else:
        if as_json:
            print(json.dumps(report, indent=2))
        else:
            print("\n未找到 DT_STRTAB / DT_SCE_STRTAB。")
        return 0

    def read_cstr(off: int) -> str:
        if off >= len(strtab):
            return f"<offset 0x{off:x} out of range>"
        end = strtab.find(b"\x00", off)
        if end == -1:
            end = len(strtab)
        return strtab[off:end].decode("utf-8", errors="replace")

    report["soname"] = read_cstr(soname_offset) if soname_offset is not None else None
    report["needed_modules"] = [read_cstr(value & 0xFFFFFFFF) for value in needed_modules]
    report["needed"] = [read_cstr(offset) for offset in needed_offsets]

    if as_json:
        print(json.dumps(report, indent=2))
        return 0

    if report["soname"] is not None:
        print(f"SONAME   : {report['soname']}")

    if needed_modules:
        print(f"\n依赖 PS4 模块 (DT_SCE_NEEDED_MODULE, 共 {len(needed_modules)} 个):")
        for name in report["needed_modules"]:
            print(f"  - {name}")

    if needed_offsets or not needed_modules:
        print(f"\n依赖动态库 (DT_NEEDED, 共 {len(needed_offsets)} 个):")
        if not needed_offsets:
            print("  (无)")
        for name in report["needed"]:
            print(f"  - {name}")

    if report["imports"] is not None:
        print(f"\nSCE 导入符号: {len(report['imports'])} 个（使用 --json 导出完整列表）")

    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="分析解密后的 PS4 ELF64 (eboot.bin / .prx)")
    parser.add_argument("elf_path", help="eboot.bin 或 .prx 文件路径")
    parser.add_argument("--json", action="store_true", help="输出 JSON 报告到标准输出")
    args = parser.parse_args()
    return analyze_elf(args.elf_path, as_json=args.json)


if __name__ == "__main__":
    raise SystemExit(main())
