#!/usr/bin/env python3
"""Build packages/hindsight.zip: Hindsight's plugin, layout, artwork and camera worker.

Building a plugin library needs the QNX SDK. Hindsight needs two buttons, one worker and one status line, which
third_party/libMhdMaps.so already provides through its Exhaust Flap buttons. This tool renames that library's
classes, paths and worker argument, so Hindsight never shares symbols or files with another app.
"""
import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from struct import pack_into, unpack_from
import sys
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from elftools.elf.elffile import ELFFile
from PIL import Image

from hindsight_art import (AQUA, MENU_SIZE, OPEN_SIZE, SETUP_SIZE, STEPS_SIZE, menu_picture, open_button,
                           setup_button, steps)

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "native/qnx"))
from check_elf import check as check_worker  # noqa: E402

NAME = "Hindsight"
# iDrive's internal ID is the app's first name. It must have as many letters as MhdMaps, and keeping it lets
# Hindsight replace an installed CamDeck.
APP, CONNECTOR, WORKER = "CamDeck", "222", "camdeck-view-worker-qnx"
PLUGIN_SHA256 = "1b7f08c3558b573799861cdd0b8f2e832e7747758216b2265439da8ed033b6a5"
# Every replacement keeps its length, so no offset in the library moves.
RENAMES = (
    (b"MhdMaps", b"CamDeck"),
    (b"exhaust-flap-worker-qnx", WORKER.encode()),
    (b"--flap\0", b"--mode\0"),
    (b"mhd-maps-qnx", b"not-used-qnx"),       # the map and cooling actions have no buttons and no worker here
    (b"Could not start map request", b"Could not start the request"),
)
OPEN, SETUP, BLANK, STEPS = 56200, 56202, 56002, 56206
# The library picks one of these bars from a color file another app may have saved. All are the same, so Hindsight
# keeps its own color.
BAR_MODEL, BAR, BARS, BAR_SIZE = 65300, 65200, 21, (1260, 3)
MENU, MENU_MODEL, MENU_PREVIEW, MENU_STATE = 64802, 64801, 64803, 64800


def elf_hash(name):
    value = 0
    for char in name:
        value = (value << 4) + char
        high_bits = value & 0xF0000000
        if high_bits:
            value ^= high_bits >> 24
        value &= ~high_bits
    return value


def rename_plugin(original):
    if sha256(original).hexdigest() != PLUGIN_SHA256:
        raise ValueError("Expected the libMhdMaps.so in third_party")
    elf = ELFFile(BytesIO(original))
    output = bytearray(original)
    for section_name in (".dynstr", ".strtab", ".rodata"):
        section = elf.get_section_by_name(section_name)
        offset, size = section["sh_offset"], section["sh_size"]
        data = section.data()
        for old, new in RENAMES:
            assert len(old) == len(new)
            data = data.replace(old, new)
        output[offset:offset + size] = data

    # The names changed, so rebuild the SysV symbol hash. Relocations refer to symbols by index: keep their order.
    symbols = ELFFile(BytesIO(output)).get_section_by_name(".dynsym")
    offset = elf.get_section_by_name(".hash")["sh_offset"]
    bucket_count, chain_count = unpack_from("<II", original, offset)
    assert bucket_count > 0 and chain_count == symbols.num_symbols()
    buckets, chains = [0] * bucket_count, [0] * chain_count
    for index, symbol in enumerate(symbols.iter_symbols()):
        if index:
            slot = elf_hash(symbol.name.encode("ascii")) % bucket_count
            chains[index], buckets[slot] = buckets[slot], index
    pack_into(f"<{bucket_count + chain_count}I", output, offset + 8, *buckets, *chains)
    return bytes(output)


def manifest():
    return f"""<?xml version='1.0' encoding='utf-8'?>
<plugin>
  <name>{APP}</name>
  <type>App</type>
  <file>{{pluginDir}}/{APP}</file>
  <config>
    <autoStart>yes</autoStart>
    <dependencies>
      <pluginAppConnector>
        <type>Etch</type>
        <id>{CONNECTOR}</id>
        <asyncCallbacks>yes</asyncCallbacks>
      </pluginAppConnector>
    </dependencies>
    <parameters>
      <DescFile>{{pluginDir}}/{APP}.xml</DescFile>
      <ImageDBFile>{{pluginDir}}/{APP}_ALL_Images.zip</ImageDBFile>
    </parameters>
  </config>
</plugin>""".encode()


def place(node, x, y, width, height, artwork=False):
    values = [(20, x), (21, y), (9, width), (10, height)]
    if artwork:
        values += [(2, "false"), (3, "true")]
    describe(node, values)


def describe(node, values):
    properties = ET.SubElement(node, "properties")
    for key, value in values:
        ET.SubElement(properties, "property", id=str(key), value=str(value))


def layout():
    root = ET.Element("pluginApps")
    app = ET.SubElement(root, "pluginApp", applicationType="VehicleInformation", applicationWeight="222", text=NAME)
    describe(ET.SubElement(app, "entryButton", id="1", action="10", previewModel=str(MENU_PREVIEW)), [(23, 2)])
    actions = ET.SubElement(app, "actions")
    ET.SubElement(actions, "hmiAction", id="10", target="100")
    models = ET.SubElement(app, "models")
    # The library registers and updates all of these. Only actions 25 and 26 have buttons.
    for action in range(21, 30):
        ET.SubElement(actions, "raAction", id=str(action))
    for model in (50, 51, 52, 53):
        ET.SubElement(models, "raDataModel", id=str(model), modelType="Richtext")
    for model, image in ((62, BLANK), (63, 56010), (64, 56012), (66, OPEN), (67, SETUP), (68, 56204), (69, STEPS)):
        ET.SubElement(models, "imageIdModel", id=str(model), imageId=str(image))
    ET.SubElement(models, "imageIdModel", id=str(BAR_MODEL), imageId=str(BAR))
    ET.SubElement(models, "imageIdModel", id=str(MENU_MODEL), imageId=str(MENU))
    ET.SubElement(models, "raPreviewModel", id=str(MENU_PREVIEW), modelType="StatePreview", previewState=str(MENU_STATE))
    states = ET.SubElement(app, "hmiStates")
    page = ET.SubElement(states, "hmiState", id="100", text=NAME)
    parts = ET.SubElement(page, "components")
    for index, (x, size, tile_model, action) in enumerate(((35, OPEN_SIZE, 66, 25), (715, SETUP_SIZE, 67, 26))):
        place(ET.SubElement(parts, "image", id=str(200 + index), model=str(tile_model)), x, 48, *size, artwork=True)
        place(ET.SubElement(parts, "button", id=str(151 + index), action=str(action), imageModel="62"), x, 48, *size)
    place(ET.SubElement(parts, "label", id="160", model="51"), 35, 284, 1020, 50)
    # A picture scales with the page. Label text keeps its size and would not fit on narrow screens.
    place(ET.SubElement(parts, "image", id="202", model="69"), 35, 350, *STEPS_SIZE, artwork=True)
    place(ET.SubElement(parts, "image", id=str(BAR_MODEL + 1), model=str(BAR_MODEL)), 0, 2, *BAR_SIZE)
    preview = ET.SubElement(ET.SubElement(states, "hmiState", id=str(MENU_STATE)), "components")
    describe(ET.SubElement(preview, "image", id="64804", model=str(MENU_MODEL)),
             [(3, "true"), (9, MENU_SIZE[0]), (10, MENU_SIZE[1]), (20, 6), (21, 54)])
    ET.indent(root, space="  ")
    return ET.tostring(root, encoding="utf-8", xml_declaration=True)


def images(font_file):
    pictures = {OPEN: open_button(font_file), SETUP: setup_button(font_file), STEPS: steps(font_file)}
    for unused in (BLANK, 56010, 56012, 56204):
        pictures[unused] = Image.new("RGBA", (1, 1))
    pictures[MENU] = menu_picture(font_file)   # the picture shown beside the menu entry
    for index in range(BARS):
        pictures[BAR + index] = Image.new("RGBA", BAR_SIZE, AQUA)
    return archive({f"{key}.png": png(picture) for key, picture in sorted(pictures.items())})


def png(picture):
    data = BytesIO()
    picture.save(data, format="PNG", optimize=True)
    return data.getvalue()


def archive(files):
    """Zip with constant timestamps, so the same inputs always produce the same package."""
    buffer = BytesIO()
    with ZipFile(buffer, "w", ZIP_DEFLATED) as output:
        for name, data in files.items():
            output.writestr(ZipInfo(name), data, compress_type=ZIP_DEFLATED)
    return buffer.getvalue()


def package(library, worker, guide, font_file):
    if check_worker(worker) != worker:
        raise ValueError("Build the worker with native/qnx/build.sh")
    files = {f"{APP}/{APP}.manifest": manifest(), f"{APP}/{APP}.xml": layout(),
             f"{APP}/{APP}_ALL_Images.zip": images(font_file), f"{APP}/lib{APP}.so": rename_plugin(library),
             f"{APP}/{WORKER}": worker, "README.md": guide}
    files["SHA256SUMS"] = "".join(f"{sha256(data).hexdigest()}  {name}\n" for name, data in sorted(files.items())).encode()
    return archive(dict(sorted(files.items())))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("worker", type=Path, help="output of native/qnx/build.sh")
    parser.add_argument("output", type=Path)
    parser.add_argument("--font", default="Sora-SemiBold.otf")
    args = parser.parse_args()
    args.output.write_bytes(package((ROOT / "third_party/libMhdMaps.so").read_bytes(), args.worker.read_bytes(),
                                    (ROOT / "docs/hindsight.md").read_bytes(), args.font))
