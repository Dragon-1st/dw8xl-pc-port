#!/usr/bin/env python3
"""查找 SanctuaryPort 参考源码中的导入 NID 或候选名称。"""

import argparse
import base64
import hashlib
import json
import re
import sys
from pathlib import Path


def ps4_nid(name: str) -> str:
    salt = bytes.fromhex("518d64a635ded8c1e6b039b1c3e55230")
    digest = hashlib.sha1(name.encode("ascii") + salt).digest()[:8][::-1]
    return base64.b64encode(digest).decode().rstrip("=").replace("/", "-")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("analysis", type=Path, nargs="?", default=Path("build/prepare_report.json/analysis.json"))
    parser.add_argument("reference", type=Path, nargs="?", default=Path(__file__).resolve().parent.parent)
    args = parser.parse_args()
    try:
        analysis = json.loads(args.analysis.read_text(encoding="utf-8-sig"))
    except (OSError, ValueError) as error:
        parser.exit(1, f"[!] {args.analysis}: {error}\n")

    symbols = analysis.get("imports") if isinstance(analysis, dict) else None
    if not isinstance(symbols, list) or any(not isinstance(symbol, str) for symbol in symbols):
        parser.exit(2, "[!] 报告缺少有效的 imports 列表，请检查输入或使用 analyze_elf.py --json。\n")
    imports = [symbol.split("#", 1)[0] for symbol in symbols]

    src = args.reference / "src"
    c_files = sorted([*src.glob("*.c"), *(src / "ngs2").glob("*.c")])
    if not c_files:
        parser.exit(1, f"[!] 找不到 SanctuaryPort 参考源码: {src}\n")

    # 1. 从 aerolib.inl / import_names.inc 收集 NID -> 符号名映射
    nid_to_name: dict[str, str] = {}
    for path in (src / "import_names.inc", args.reference / "tools" / "aerolib.inl"):
        if not path.is_file():
            continue
        txt = path.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r'"([A-Za-z0-9_+-]{11})"\s*,\s*"([^"]+)"', txt):
            nid_to_name[m.group(1)] = m.group(2)

    source_names: set[str] = set()
    raw_nids_in_src: set[str] = set()
    for path in c_files:
        txt = path.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r'"([A-Za-z0-9_]+)"', txt):
            symbol = m.group(1)
            source_names.add(symbol)
            nid_to_name.setdefault(ps4_nid(symbol), symbol)
        for m in re.finditer(r'"([A-Za-z0-9_+-]{11})"', txt):
            raw_nids_in_src.add(m.group(1))

    matched = 0
    named_without_match = []

    for nid in imports:
        name = nid_to_name.get(nid)
        if nid in raw_nids_in_src or name in source_names:
            matched += 1
        elif name:
            named_without_match.append((nid, name))

    print(f"=== 参考源码字符串对照 ({args.analysis}) ===")
    print(f"总导入符号数 : {len(imports)}")
    print(f"源码字符串命中 : {matched} ({matched * 100 / max(1, len(imports)):.1f}%)")
    print(f"有候选名称但未命中 : {len(named_without_match)}")
    print(f"未命中且无候选名称 : {len(imports) - matched - len(named_without_match)}")

    if named_without_match:
        print("\n--- 有候选名称但未找到匹配字符串的导入 ---")
        for nid, name in sorted(named_without_match, key=lambda item: item[1]):
            print(f"  {name} ({nid})")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
