# File formats

- `.splat` (native): The compact format from [antimatter15/splat](https://github.com/antimatter15/splat), 
  widely supported by web viewers and conversion tools. 32 bytes per gaussian, colour without 
  view-dependent effects. Chosen for being simple, compact and memory-mappable.
- `.ply`: Binary little-endian point clouds, or output of the reference
  [3D gaussian splatting](https://github.com/graphdeco-inria/gaussian-splatting)
  implementation. Only the view-independent (DC) colour is used for gaussians.

Use `scripts/spz_to_splat.py` to convert Niantic `.spz` files, and `scripts/ply_to_point_cloud.py`
to convert big-endian PLY point clouds.

Layouts are described here. All multi-byte values are little-endian.

## `.splat`

From [antimatter15/splat](https://github.com/antimatter15/splat). No header; the file is an array
of 32 byte records, one per gaussian. The number of gaussians is `file size / 32`.

Offset | Type        | Field     | Notes
-------|-------------|-----------|------
0      | `float32[3]`| position  | x, y, z
12     | `float32[3]`| scale     | Standard deviation along each local axis (linear, not log)
24     | `uint8[4]`  | rgba      | r, g, b: colour in [0, 255]. a: peak opacity, `255·sigmoid(opacity)`
28     | `uint8[4]`  | rotation  | Quaternion w, x, y, z, each encoded as `clamp(q·128 + 128, 0, 255)`

Colour is the view-independent (DC) component: `255·(0.5 + C0·f_dc)`, where
`C0 = 0.28209479177387814` is the zeroth order spherical harmonic basis constant.

There is no up-axis information. Files converted from 3DGS training output are y-down (RDF).

## `.ply`

Ordinary point-cloud vertices require `x`, `y`, and `z` properties. If `red`, `green`, and `blue`
are all present, they are used as the point colour; if none are present, points are white. An
incomplete RGB set is rejected. Each float colour channel in [0, 1] is treated as normalised;
integer values and float values outside that range are interpreted on an 8-bit [0, 255] scale
and clamped. Other properties, such as normals and `alpha`, are ignored.

Points are represented as zero-scale splats with maximum peak opacity. They have a soft,
fixed-screen-size footprint, are blended with the same shader as gaussians, and are not rendered
as fully opaque hard points.

Positions are read in double precision and stored relative to their mean (the scene origin,
returned by the reader), so georeferenced clouds with large coordinates keep float precision.

The same PLY reader also supports 3D gaussian splatting output.

Output of the [reference implementation](https://github.com/graphdeco-inria/gaussian-splatting).
A standard [PLY](https://paulbourke.net/dataformats/ply/) file with `format binary_little_endian 1.0`
and a `vertex` element with (at least) the following properties:

Property                     | Meaning
-----------------------------|--------
`x`, `y`, `z`                | Position
`f_dc_0`, `f_dc_1`, `f_dc_2` | DC spherical harmonic coefficients for r, g, b
`opacity`                    | Opacity logit. Peak opacity is `sigmoid(opacity)`
`scale_0`, `scale_1`, `scale_2` | Log standard deviation along each local axis
`rot_0` .. `rot_3`           | Quaternion w, x, y, z (not necessarily normalised)

Other properties (normals, `f_rest_*` higher order coefficients, etc) are ignored. Properties may
be of any PLY scalar type, in any order. ASCII and big-endian PLY, and list properties in or
before the `vertex` element, are not supported. The presence of any of the gaussian-specific
properties above selects gaussian decoding and requires the complete set; a partial set is
rejected rather than interpreted as a point cloud. An incomplete RGB set is also rejected even
when gaussian properties are present.

## `.spz` (conversion only)

Niantic's compressed format ([nianticlabs/spz](https://github.com/nianticlabs/spz)) is not read
by the viewer. Convert version 2 files with `scripts/spz_to_splat.py`, which also converts from
SPZ's y-up (RUB) to y-down (RDF) coordinates.
