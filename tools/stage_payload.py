#!/usr/bin/env python3
"""Fill installer/payload with the files the installer sends to the car, including pages for smaller screens."""
from hashlib import sha256
from io import BytesIO
from fractions import Fraction
from pathlib import Path
import re
import shutil
import sys
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image

from hindsight_art import MENU_SIZE

ROOT = Path(__file__).resolve().parents[1]
PACKAGES = {"hindsight": "CamDeck"}
FILEOPS_SHA256 = "4b9bf6267cc581c55480c1917fd735a0f808a1cd4fea1d17a73f9bdbdffc3f58"
GEOMETRY = re.compile(rb'(<property id=")(9|10|20|21)(" value=")(-?\d+)(")')
MENU_STATE = re.compile(rb'(<hmiState\b[^>]*\bid="64800"[^>]*>.*?</hmiState>)', re.S)
COMPACT_PANELS = ((800, 480), (960, 480))


def content_width(width, height):
    return 540 * width // height - 180


def compact_xml(data, factor):
    def scale(match, menu):
        coordinate, original = match[2], int(match[4])
        value = round(original * factor)
        if coordinate in {b"9", b"10"}:
            value = max(1, value)
        elif menu and coordinate == b"21":   # keep the menu picture centered in its pane
            value = original + (MENU_SIZE[1] - round(MENU_SIZE[1] * factor)) // 2
        return match[1] + coordinate + match[3] + str(value).encode() + match[5]

    return b"".join(GEOMETRY.sub(lambda match: scale(match, index % 2 != 0), part)
                    for index, part in enumerate(MENU_STATE.split(data)))


def compact_images(data, factor):
    output = BytesIO()
    with ZipFile(BytesIO(data)) as source, ZipFile(output, "w", ZIP_DEFLATED) as target:
        for name in source.namelist():
            raw = source.read(name)
            with Image.open(BytesIO(raw)) as image:
                size = tuple(max(1, round(length * factor)) for length in image.size)
                if size != image.size:
                    converted = BytesIO()
                    image.convert("RGBA").resize(size, Image.Resampling.LANCZOS).save(converted, format="PNG")
                    raw = converted.getvalue()
            target.writestr(ZipInfo(name), raw, compress_type=ZIP_DEFLATED)
    return output.getvalue()


def check_bounds(data, right, app):
    for component in ET.fromstring(data).findall(".//hmiState/components/*"):
        values = {prop.get("id"): int(prop.get("value"))
                  for prop in component.findall("./properties/property")
                  if (prop.get("value") or "").lstrip("-").isdigit()}
        if values.get("20", 0) + values.get("9", 0) > right or values.get("21", 0) + values.get("10", 0) > 477:
            raise ValueError(f"{app}: component {component.get('id')} leaves the {right}x477 page")


def stage(payload):
    if payload.exists():
        shutil.rmtree(payload)
    full = content_width(1440, 540)
    for package, app in PACKAGES.items():
        directory = payload / app
        directory.mkdir(parents=True)
        with ZipFile(ROOT / f"packages/{package}.zip") as archive:
            rows = archive.read("SHA256SUMS").decode().splitlines()
            for digest, name in (row.split("  ", 1) for row in rows):
                data = archive.read(name)
                if sha256(data).hexdigest() != digest:
                    raise ValueError(f"Checksum mismatch for {name}")
                if name.startswith(app + "/"):
                    (directory / Path(name).name).write_bytes(data)
        page, pictures = directory / f"{app}.xml", directory / f"{app}_ALL_Images.zip"
        check_bounds(page.read_bytes(), full, app)
        for panel in COMPACT_PANELS:
            factor = Fraction(content_width(*panel), full)
            target = payload / f"layouts/{panel[0]}x{panel[1]}"
            target.mkdir(parents=True, exist_ok=True)
            scaled = compact_xml(page.read_bytes(), factor)
            check_bounds(scaled, content_width(*panel), app)
            (target / page.name).write_bytes(scaled)
            (target / pictures.name).write_bytes(compact_images(pictures.read_bytes(), factor))
    fileops = (ROOT / "third_party/gaugedeck-fileops").read_bytes()
    if sha256(fileops).hexdigest() != FILEOPS_SHA256:
        raise ValueError("Checksum mismatch for third_party/gaugedeck-fileops")
    (payload / "tools").mkdir()
    (payload / "tools/gaugedeck-fileops").write_bytes(fileops)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: stage_payload.py installer/payload")
    stage(Path(sys.argv[1]))
