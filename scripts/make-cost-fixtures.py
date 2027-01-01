#!/usr/bin/env python3
"""Makes the planted faults of source/test/content/scene/costs.yaml (docs/rendering.md, "The views of cost").

    python3 scripts/make-cost-fixtures.py

Two textures of one crate's side, cost-crate-color.png of 512 texels a side and cost-crate-fine-color.png of 1024,
four times the texels; and two balls a metre across, cost-ball.glb and cost-ball-dense.glb of ten times the
triangles. The same script makes the same files.
"""

import json
import math
import struct
import zlib
from pathlib import Path

CONTENT = Path(__file__).resolve().parent.parent / "source" / "test" / "content"
TEXTURES = CONTENT / "textures" / "debug" / "costs"
MODELS = CONTENT / "models" / "debug"

# Planks across, with a frame round them, as shares of the side.
PLANKS, GAP, FRAME = 5, 0.06, 0.1

# The balls' rings and segments: 2 * segments * (rings - 1) triangles, 960 and 9600.
BALL, DENSE = (16, 32), (51, 96)


def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))


def crate(u, v):
    edge = min(u, v, 1 - u, 1 - v)
    if edge < FRAME:
        return (122, 84, 48) if edge > FRAME * 0.12 else (70, 48, 28)
    return (150, 108, 66) if (v * PLANKS) % 1 > GAP else (60, 42, 26)


def write_png(path, size):
    rows = []
    for y in range(size):
        row = bytearray([0])
        for x in range(size):
            grain = (x * 1024 // size * 7 + y * 1024 // size * 3) % 11
            row += bytes(min(255, channel + grain) for channel in crate((x + 0.5) / size, (y + 0.5) / size))
        rows.append(bytes(row))
    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) +
        chunk(b"IEND", b""))


def write_ball(path, rings, segments, radius=0.5):
    points, triangles = [], []
    for ring in range(rings + 1):
        for segment in range(segments + 1):
            up, round_ = math.pi * ring / rings, 2 * math.pi * segment / segments
            points.append((math.sin(up) * math.cos(round_), math.cos(up), math.sin(up) * math.sin(round_)))
    for ring in range(rings):
        for segment in range(segments):
            a = ring * (segments + 1) + segment
            b = a + segments + 1
            if ring != 0:
                triangles += [a, a + 1, b + 1]
            if ring != rings - 1:
                triangles += [a, b + 1, b]
    positions = b"".join(struct.pack("<3f", *(radius * c for c in point)) for point in points)
    normals = b"".join(struct.pack("<3f", *point) for point in points)
    indices = struct.pack(f"<{len(triangles)}I", *triangles)
    data = positions + normals + indices
    views, offset = [], 0
    for part, target in ((positions, 34962), (normals, 34962), (indices, 34963)):
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(part), "target": target})
        offset += len(part)
    gltf = {
        "asset": {"version": "2.0", "generator": "make-cost-fixtures.py"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": path.stem}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2, "material": 0}]}],
        "materials": [{"name": "lobe-plain", "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.5, 0.5, 1], "metallicFactor": 0}}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(points), "type": "VEC3",
             "min": [-radius] * 3, "max": [radius] * 3},
            {"bufferView": 1, "componentType": 5126, "count": len(points), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5125, "count": len(triangles), "type": "SCALAR"}],
        "bufferViews": views, "buffers": [{"byteLength": len(data)}]}
    text = json.dumps(gltf).encode()
    text += b" " * (-len(text) % 4)
    data += b"\0" * (-len(data) % 4)
    path.write_bytes(
        struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(data)) + struct.pack("<I4s", len(text), b"JSON") + text +
        struct.pack("<I4s", len(data), b"BIN\0") + data)


def main():
    TEXTURES.mkdir(parents=True, exist_ok=True)
    MODELS.mkdir(parents=True, exist_ok=True)
    write_png(TEXTURES / "cost-crate-color.png", 512)
    write_png(TEXTURES / "cost-crate-fine-color.png", 1024)
    write_ball(MODELS / "cost-ball.glb", *BALL)
    write_ball(MODELS / "cost-ball-dense.glb", *DENSE)


if __name__ == "__main__":
    main()
