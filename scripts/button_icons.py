# SPDX-License-Identifier: GPL-2.0-or-later
"""Xbox button icons over DW8XL's PlayStation ones (GitHub #13), following the button map.

The runtime replaces a game texture with <folder>/<hash>_*.dds when the XXH3-64 of the game's bytes
for it is <hash> (gpu/.../texture_replace.h, folders in SANCTUARY_TEXTURE_PACKS). The hashes below
are the HK release's (CUSA00159) icons, found with SANCTUARY_DUMP_TEXTURES=1. Each one shows the
Xbox button that now presses its PlayStation button (SANCTUARY_PAD_MAP, the launcher's 手柄 page),
built from the pieces tools/make_button_icons.py draws. Pure Python: run.py calls build() at
every start.
"""
import struct
from pathlib import Path

ICON_DIR = Path(__file__).resolve().parents[1] / 'launcher' / 'button_icons' / 'xbox'
LABELS = ('A', 'B', 'X', 'Y', 'LB', 'RB', 'LT', 'RT', 'LS', 'RS', 'MENU', 'VIEW')
SDL_LABELS = {'a': 'A', 'b': 'B', 'x': 'X', 'y': 'Y', 'leftshoulder': 'LB', 'rightshoulder': 'RB',
              'leftstick': 'LS', 'rightstick': 'RS', 'start': 'MENU', 'back': 'VIEW'}
# The runtime's defaults (src/runtime_pad.c); SANCTUARY_PAD_MAP changes them per PS4 button.
DEFAULT_MAP = {'cross': 'a', 'circle': 'b', 'square': 'x', 'triangle': 'y', 'l1': 'leftshoulder',
               'r1': 'rightshoulder', 'l3': 'leftstick', 'r3': 'rightstick', 'options': 'start',
               'touchpad_right': 'back'}
# Not remapped: the triggers and the stick itself.
FIXED = {'l2': 'LT', 'r2': 'RT', 'right_stick': 'RS'}

# game texture -> (piece, width, height, PS4 buttons shown)
GAME_ICONS = {
    '3a3fa846bc431e69': ('icon', 64, 64, ('cross',)),
    '8735cec61945409e': ('icon', 64, 64, ('circle',)),
    '892b7a23693639f3': ('icon', 64, 64, ('square',)),
    '78729d7afc424946': ('icon', 64, 64, ('triangle',)),
    'e64b953ede486cf0': ('icon', 64, 64, ('l1',)),
    '811cf087cb9fcb11': ('icon', 64, 64, ('r1',)),
    '7b4eef7bae011d53': ('icon', 64, 64, ('l2',)),
    '77e75717d672df01': ('icon', 64, 64, ('r2',)),
    'f457f6b2c6ed0736': ('icon', 64, 64, ('right_stick',)),
    '5f0396d832fd9508': ('pair', 128, 64, ('l1', 'r1')),
    'e2d662d5eaf39c74': ('pair', 128, 64, ('l2', 'r2')),
    'c164163ec0a81254': ('labelled', 128, 64, ('options',)),
    '6308c1ff2d97a354': ('labelled', 128, 64, ('touchpad_right',)),  # "PAD BUTTON"
}
HEADER = 148  # DDS header + DX10 header


def dds_bytes(width, height, rgba):
    """RGBA8 DDS with the DX10 header (DXGI_FORMAT_R8G8B8A8_UNORM), one mip: what the runtime
    checks against the texture it replaces."""
    flags = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000  # caps, height, width, pitch, pixel format
    header = struct.pack('<4sIIIIIII44x', b'DDS ', 124, flags, height, width, width * 4, 0, 1)
    header += struct.pack('<II4sIIIII', 32, 0x4, b'DX10', 0, 0, 0, 0, 0)  # pixel format: FourCC
    header += struct.pack('<IIIII', 0x1000, 0, 0, 0, 0)
    header += struct.pack('<IIIII', 28, 3, 0, 1, 0)  # RGBA8 unorm, 2D, one layer
    return header + rgba


def parse_map(spec):
    """SANCTUARY_PAD_MAP ("cross=b,circle=a") over the defaults: PS4 button -> SDL button."""
    mapping = dict(DEFAULT_MAP)
    for entry in (spec or '').split(','):
        button, _, source = entry.partition('=')
        if button.strip() and source.strip():
            mapping[button.strip().lower()] = source.split('|')[0].strip().lower()
    return mapping


def label_for(button, mapping):
    return FIXED.get(button) or SDL_LABELS.get(mapping.get(button, ''))


def piece(kind, label):
    path = ICON_DIR / f'{kind}_{label}.dds'
    return path.read_bytes()[HEADER:] if path.is_file() else None


def build(out_dir, pad_map=''):
    """Writes the icons for this button map to out_dir; returns how many."""
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    for old in out_dir.glob('*.dds'):
        old.unlink()
    mapping = parse_map(pad_map)
    count = 0
    for hash_, (kind, width, height, buttons) in GAME_ICONS.items():
        labels = [label_for(b, mapping) for b in buttons]
        if None in labels:  # mapped to nothing or to the touchpad: the game's icon stays
            continue
        if kind == 'pair':
            halves = [piece('half', label) for label in labels]
            if None in halves:
                continue
            rows = bytearray()
            for y in range(height):  # the two 60x48 plates side by side, the rest transparent
                if y < 48:
                    rows += halves[0][y * 240:(y + 1) * 240] + halves[1][y * 240:(y + 1) * 240]
                    rows += bytes((width - 120) * 4)
                else:
                    rows += bytes(width * 4)
            rgba = bytes(rows)
        else:
            rgba = piece(kind, labels[0])
            if rgba is None:
                continue
        if len(rgba) != width * height * 4:
            continue
        (out_dir / f'{hash_}_{width}x{height}_RGBA8.dds').write_bytes(dds_bytes(width, height, rgba))
        count += 1
    return count
