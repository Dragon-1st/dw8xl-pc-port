"""Value parameters of the patch format (scripts/patches.py): Params=, Presets and the values a
caller (run.py) hands them, as patches/DW8XL.xml uses them.

The syntax tests compile small inline patch files; the game's own entries are tested by
tests/test_patches.py and tests/test_graphics_options.py.
"""
import tempfile
import unittest
from pathlib import Path

import paths  # noqa: F401 (puts scripts/ on sys.path)
import patches

SEGMENTS = [(0, 0x2000000)]


class SyntaxTests(unittest.TestCase):
    FILE = '''<Patch>
  <Metadata Name="Sized" Params="w h wide tag" AppVer="01.47">
    <PatchList>
      <Line Type="bytes" Address="0x400010" Value="b8{param:w:u32}"/>
      <Line Type="bytes" Address="0x400020" Value="{param:h:u16}"/>
      <Line Type="bytes" Address="0x400030" Value="{param:tag:a2}" If="wide"/>
    </PatchList>
    <Presets><Preset Name="Sized - Small" Note="n" w="0x10" h="2" wide="0" tag="ab"/></Presets>
  </Metadata>
  <Metadata Name="Float" Params="f" AppVer="01.47">
    <PatchList><Line Type="bytes" Address="0x400040" Value="{param:f:f32}"/></PatchList>
  </Metadata>
  <Metadata Name="Raw" Params="raw" AppVer="01.47">
    <PatchList><Line Type="bytes" Address="0x400060" Value="{param:raw:2}c3"/></PatchList>
  </Metadata>
  <Metadata Name="Plain" AppVer="01.47">
    <PatchList><Line Type="bytes" Address="0x400050" Value="90"/></PatchList>
  </Metadata>
</Patch>'''

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.xml = Path(self.dir.name) / 'p.xml'
        self.xml.write_text(self.FILE)

    def tearDown(self):
        self.dir.cleanup()

    def compile(self, names, params=None):
        return patches.compile_patches(self.xml, names, '01.47', SEGMENTS, params=params)

    def test_values_are_filled_in(self):
        writes = self.compile(['Sized'], {'w': '640', 'h': '480', 'wide': '1', 'tag': 'xy'})
        self.assertEqual(writes, [(0x10, bytes.fromhex('b880020000')), (0x20, (480).to_bytes(2, 'little')),
                                  (0x30, b'xy')])
        # If="wide" 0 leaves the line out; a number type is an integer, N bytes are hex.
        self.assertEqual(len(self.compile(['Sized'], {'w': '1', 'h': '1', 'wide': 'false', 'tag': 'xy'})), 2)
        self.assertEqual(self.compile(['Float'], {'f': '1.6'}), [(0x40, bytes.fromhex('cdcccc3f'))])
        self.assertEqual(self.compile(['Raw'], {'raw': '33 30'}), [(0x60, bytes.fromhex('3330c3'))])

    def test_a_preset_selects_its_patch_with_its_values(self):
        self.assertEqual(self.compile(['Sized - Small', 'Plain']),
                         [(0x10, bytes.fromhex('b810000000')), (0x20, bytes.fromhex('0200')), (0x50, b'\x90')])
        self.assertIn('Sized - Small', patches.available_patches(self.xml, '01.47'))
        self.assertNotIn('Sized', patches.available_patches(self.xml, '01.47'))
        self.assertEqual(patches.preset_choices(self.xml, '01.47'),
                         {'Sized - Small': ('Sized', {'w': '0x10', 'h': '2', 'wide': '0', 'tag': 'ab'})})

    def test_unknown_missing_and_bad_values_fail_clearly(self):
        with self.assertRaisesRegex(ValueError, r"unknown patch parameter\(s\) \['hieght'\]"):
            self.compile(['Float'], {'f': '1', 'hieght': '2'})
        with self.assertRaisesRegex(ValueError, r"Sized: missing patch parameter\(s\) \['tag'\]"):
            self.compile(['Sized'], {'w': '1', 'h': '1', 'wide': '0'})
        with self.assertRaisesRegex(ValueError, r'h=.70000. is not a valid u16'):
            self.compile(['Sized'], {'w': '1', 'h': '70000', 'wide': '0', 'tag': 'ab'})
        with self.assertRaisesRegex(ValueError, r'tag=.abc. is 3 bytes, not 2'):
            self.compile(['Sized'], {'w': '1', 'h': '1', 'wide': '1', 'tag': 'abc'})
        with self.assertRaisesRegex(ValueError, r'wide=.yes. must be 1/true or 0/false'):
            self.compile(['Sized'], {'w': '1', 'h': '1', 'wide': 'yes', 'tag': 'ab'})
        with self.assertRaisesRegex(ValueError, r'expected NAME=VALUE'):
            patches.parse_params(['frame_wait'])
        self.assertEqual(patches.parse_params(['a=1', ' b = x=y ']), {'a': '1', 'b': 'x=y'})

    def test_a_placeholder_must_be_declared(self):
        self.xml.write_text(self.FILE.replace('Params="f"', 'Params=""'))
        with self.assertRaisesRegex(ValueError, r'Float: \{param:f:f32\} is not declared'):
            self.compile(['Float'], {})


if __name__ == '__main__':
    unittest.main()
