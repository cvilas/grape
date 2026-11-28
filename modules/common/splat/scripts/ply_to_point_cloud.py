#!/usr/bin/env -S uv run --script
#
# Copyright (C) 2026 GRAPE Contributors
#
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy"]
# ///

"""
Convert a binary PLY point cloud (either byte order, any property types) to a little-endian PLY
of float32 x, y, z and, if present, uint8 red, green, blue, as read by grape_splat_view.

Positions are recentred on their mean in double precision before conversion to float32, so
georeferenced clouds (e.g. UTM coordinates stored as doubles) keep their resolution. All other
properties, and elements after `vertex`, are dropped.

Usage: ply_to_point_cloud.py input.ply output.ply
"""

import argparse
import sys

import numpy as np

PLY_TYPES = {
    "char": "i1", "int8": "i1", "uchar": "u1", "uint8": "u1",
    "short": "i2", "int16": "i2", "ushort": "u2", "uint16": "u2",
    "int": "i4", "int32": "i4", "uint": "u4", "uint32": "u4",
    "float": "f4", "float32": "f4", "double": "f8", "float64": "f8",
}
RGB = ("red", "green", "blue")


def read_vertices(path):
    with open(path, "rb") as f:
        header = []
        while (line := f.readline()) and line.strip() != b"end_header":
            header.append(line.decode().split())
        fmt = next(h[1] for h in header if h[0] == "format")
        endian = {"binary_little_endian": "<", "binary_big_endian": ">"}.get(fmt)
        if endian is None:
            sys.exit(f"Unsupported PLY format: {fmt}")
        elements = [h for h in header if h[0] == "element"]
        if not elements or elements[0][1] != "vertex":
            sys.exit("vertex must be the first element")
        fields, in_vertex = [], False
        for h in header:
            if h[0] == "element":
                in_vertex = h[1] == "vertex"
            elif h[0] == "property" and in_vertex:
                if h[1] == "list":
                    sys.exit("List properties in the vertex element are not supported")
                fields.append((h[2], endian + PLY_TYPES[h[1]]))
        return np.fromfile(f, np.dtype(fields), int(elements[0][2]))


def to_uint8(channel):
    if channel.dtype.kind == "f" and channel.max() <= 1.0:
        channel = channel * 255.0
    return np.clip(np.rint(channel), 0, 255).astype("u1")


def main():
    parser = argparse.ArgumentParser(description="Convert a binary PLY point cloud for grape_splat_view")
    parser.add_argument("input", help="Input .ply file")
    parser.add_argument("output", help="Output .ply file")
    args = parser.parse_args()

    vertices = read_vertices(args.input)
    xyz = np.stack([vertices[a].astype("f8") for a in "xyz"], axis=1)
    origin = xyz.mean(axis=0)
    has_rgb = all(c in vertices.dtype.names for c in RGB)

    fields = [("x", "<f4"), ("y", "<f4"), ("z", "<f4")] + ([(c, "u1") for c in RGB] if has_rgb else [])
    out = np.empty(len(vertices), np.dtype(fields))
    for i, a in enumerate("xyz"):
        out[a] = xyz[:, i] - origin[i]
    if has_rgb:
        for c in RGB:
            out[c] = to_uint8(vertices[c])

    props = "".join(f"property {'float' if t == '<f4' else 'uchar'} {n}\n" for n, t in fields)
    with open(args.output, "wb") as f:
        f.write(f"ply\nformat binary_little_endian 1.0\nelement vertex {len(out)}\n{props}end_header\n".encode())
        out.tofile(f)
    print(f"Wrote {len(out)} points (rgb: {has_rgb}, origin subtracted: {origin.tolist()}) to {args.output}")


if __name__ == "__main__":
    sys.exit(main())
