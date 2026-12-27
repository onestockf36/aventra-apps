#!/usr/bin/env python3
"""Checks Hindsight's renamed library, its page, and what the installer stages for the car."""
from io import BytesIO
from pathlib import Path
from struct import unpack_from
from tempfile import TemporaryDirectory
import unittest
import xml.etree.ElementTree as ET
from zipfile import ZipFile

from elftools.elf.elffile import ELFFile
from PIL import Image

import make_hindsight as hindsight
import stage_payload


class Library(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.original = (hindsight.ROOT / "third_party/libMhdMaps.so").read_bytes()
        cls.renamed = hindsight.rename_plugin(cls.original)

    def test_the_original_app_cannot_be_reached(self):
        self.assertEqual(len(self.renamed), len(self.original))
        for text in (b"MhdMaps", b"mhd-maps-qnx", b"exhaust-flap", b"--flap"):
            self.assertNotIn(text, self.renamed)
        self.assertIn(b"/var/opt/hmi/data/ID5/Plugins/CamDeck/camdeck-view-worker-qnx\0", self.renamed)

    def test_only_names_and_the_symbol_hash_changed(self):
        elf = ELFFile(BytesIO(self.original))
        allowed = [elf.get_section_by_name(name) for name in (".dynstr", ".strtab", ".rodata", ".hash")]
        for offset, (old, new) in enumerate(zip(self.original, self.renamed)):
            if old != new:
                self.assertTrue(any(s["sh_offset"] <= offset < s["sh_offset"] + s["sh_size"] for s in allowed), hex(offset))

    def test_the_loader_finds_every_symbol(self):
        elf = ELFFile(BytesIO(self.renamed))
        symbols = list(elf.get_section_by_name(".dynsym").iter_symbols())
        offset = elf.get_section_by_name(".hash")["sh_offset"]
        buckets, count = unpack_from("<II", self.renamed, offset)
        table = unpack_from(f"<{buckets + count}I", self.renamed, offset + 8)
        for wanted, symbol in enumerate(symbols):
            if not symbol.name:   # section symbols are never looked up by name
                continue
            index = table[hindsight.elf_hash(symbol.name.encode()) % buckets]
            while index and symbols[index].name != symbol.name:
                index = table[buckets + index]
            self.assertEqual(index, wanted, symbol.name)

    def test_another_library_is_refused(self):
        with self.assertRaises(ValueError):
            hindsight.rename_plugin(self.original[:-1] + b"\1")


class Page(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.payload = Path(cls.folder.name, "payload")
        stage_payload.stage(cls.payload)

    def test_every_screen_size_has_a_complete_page(self):
        for folder in ("CamDeck", "layouts/800x480", "layouts/960x480"):
            app = ET.parse(self.payload / folder / "CamDeck.xml").getroot().find("pluginApp")
            self.assertEqual([b.get("action") for b in app.iter("button")], ["25", "26"])   # Open camera, Setup
            identifiers = [e.get("id") for e in app.iter() if e.tag != "property" and e.get("id")]
            self.assertEqual(len(identifiers), len(set(identifiers)))
            pictures = {m.get("id"): m.get("imageId") + ".png" for m in app.iter("imageIdModel")}
            with ZipFile(self.payload / folder / "CamDeck_ALL_Images.zip") as archive:
                self.assertLessEqual(set(pictures.values()), set(archive.namelist()))
                for component in app.findall(".//components/image"):
                    box = {p.get("id"): p.get("value") for p in component.iter("property")}
                    with Image.open(BytesIO(archive.read(pictures[component.get("model")]))) as image:
                        self.assertEqual((image.mode, *image.size), ("RGBA", int(box["9"]), int(box["10"])), folder)


if __name__ == "__main__":
    unittest.main()
