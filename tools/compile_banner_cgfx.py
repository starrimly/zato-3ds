#!/usr/bin/env python3
"""Compile a glTF/GLB banner into a 3DS HOME Menu compatible CGFX.

The heavy lifting is done by the vendored ``pycgfx`` converter, but its raw
output is not safe for the 3DS HOME Menu.  This tool repairs the known firmware
issues:

1. animation curves (missing start/end frames + repeat modes),
2. skeleton flags and real local/world/inverse-bind matrices,
3. interleaved vertex streams (bannertool layout),
4. NW4C patricia dictionary regeneration.

Finally it runs a byte-level self check and writes ``banner_3d.cgfx``.
"""

from __future__ import annotations

import argparse
import math
import os
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# ---------------------------------------------------------------------------
# Vendored pycgfx import (git worktrees do not contain build/pycgfx)
# ---------------------------------------------------------------------------


def _locate_pycgfx() -> Path:
    candidates = [
        ROOT / "build" / "pycgfx",
        Path(os.environ.get("PYCGFX_DIR", ROOT / "build" / "pycgfx")),
    ]
    for candidate in candidates:
        if (candidate / "main.py").is_file():
            return candidate
    raise RuntimeError(
        "pycgfx not found; looked in: " + ", ".join(str(c) for c in candidates)
    )


PYCGFX_DIR = _locate_pycgfx()
sys.path.insert(0, str(PYCGFX_DIR))

import gltflib  # noqa: E402
import main as pycgfx_main  # noqa: E402
from cgfx.canm import (  # noqa: E402
    FloatAnimationCurve,
    FloatSegment,
    RepeatMethod,
)
from cgfx.primitives import (  # noqa: E402
    InterleavedVertexStream,
    VertexAttributeUsage,
    VertexStream,
)
from cgfx.shared import List, Matrix, StringTable, Vector4  # noqa: E402
from cgfx.sobj import BoneFlag, SkeletonFlag  # noqa: E402

MAX_CGFX_SIZE = 163840  # 0x28000, HOME Menu banner budget

CURVE_ATTRIBUTES = (
    "scale_x",
    "scale_y",
    "scale_z",
    "rot_x",
    "rot_y",
    "rot_z",
    "pos_x",
    "pos_y",
    "pos_z",
    "red",
    "green",
    "blue",
    "alpha",
)

# glTF componentType -> bytes per component
_COMPONENT_SIZES = {
    5120: 1,  # BYTE
    5121: 1,  # UNSIGNED_BYTE
    5122: 2,  # SHORT
    5123: 2,  # UNSIGNED_SHORT
    5125: 4,  # UNSIGNED_INT
    5126: 4,  # FLOAT
}


# ---------------------------------------------------------------------------
# pycgfx bug workarounds
# ---------------------------------------------------------------------------


def _install_float_segment_guard() -> None:
    """Guard FloatSegment.values() against division by a zero-length segment."""
    original = FloatSegment.values

    def guarded_values(self):
        denom = self.end_frame - self.start_frame
        if self.single_value is None and abs(denom) < 1e-6:
            old_end = self.end_frame
            self.end_frame = self.start_frame + 1.0
            try:
                return original(self)
            finally:
                self.end_frame = old_end
        return original(self)

    FloatSegment.values = guarded_values


# ---------------------------------------------------------------------------
# 3x4 affine matrix helpers
# ---------------------------------------------------------------------------


def _identity3x4():
    return [
        [1.0, 0.0, 0.0, 0.0],
        [0.0, 1.0, 0.0, 0.0],
        [0.0, 0.0, 1.0, 0.0],
    ]


def _euler_to_matrix(rx: float, ry: float, rz: float):
    """Return R = Rz @ Ry @ Rx (row-major 3x3)."""
    cx, sx = math.cos(rx), math.sin(rx)
    cy, sy = math.cos(ry), math.sin(ry)
    cz, sz = math.cos(rz), math.sin(rz)
    return [
        [cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx],
        [sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx],
        [-sy, cy * sx, cy * cx],
    ]


def _build_local(bone):
    scale = bone.scale
    rot = bone.rotation
    pos = bone.position
    values = (scale.x, scale.y, scale.z, rot.x, rot.y, rot.z, pos.x, pos.y, pos.z)
    if not all(math.isfinite(v) for v in values):
        raise RuntimeError(f"non-finite transform on bone {bone.name!r}")
    rotation = _euler_to_matrix(rot.x, rot.y, rot.z)
    return [
        [rotation[0][0] * scale.x, rotation[0][1] * scale.y,
         rotation[0][2] * scale.z, pos.x],
        [rotation[1][0] * scale.x, rotation[1][1] * scale.y,
         rotation[1][2] * scale.z, pos.y],
        [rotation[2][0] * scale.x, rotation[2][1] * scale.y,
         rotation[2][2] * scale.z, pos.z],
    ]


def _multiply(parent, local):
    """Multiply two row-major 3x4 affine matrices (parent @ local)."""
    result = [[0.0] * 4 for _ in range(3)]
    for row in range(3):
        for col in range(3):
            result[row][col] = sum(parent[row][k] * local[k][col] for k in range(3))
        result[row][3] = (
            sum(parent[row][k] * local[k][3] for k in range(3)) + parent[row][3]
        )
    return result


def _inverse3x4(matrix):
    """Invert the 4x4 affine matrix and return its first three rows."""
    m = [
        [matrix[0][0], matrix[0][1], matrix[0][2], matrix[0][3]],
        [matrix[1][0], matrix[1][1], matrix[1][2], matrix[1][3]],
        [matrix[2][0], matrix[2][1], matrix[2][2], matrix[2][3]],
        [0.0, 0.0, 0.0, 1.0],
    ]
    augmented = [m[i] + [1.0 if i == j else 0.0 for j in range(4)] for i in range(4)]
    det = 1.0
    for col in range(4):
        pivot = max(range(col, 4), key=lambda r: abs(augmented[r][col]))
        if abs(augmented[pivot][col]) < 1e-9:
            # Degenerate bone (e.g. zero scale).  Keep the result finite; the
            # firmware cannot recover bind data for a singular matrix anyway.
            return _identity3x4()
        if pivot != col:
            augmented[col], augmented[pivot] = augmented[pivot], augmented[col]
            det = -det
        pivot_value = augmented[col][col]
        det *= pivot_value
        inverse_pivot = 1.0 / pivot_value
        augmented[col] = [v * inverse_pivot for v in augmented[col]]
        for row in range(4):
            if row == col:
                continue
            factor = augmented[row][col]
            if factor:
                augmented[row] = [
                    augmented[row][k] - factor * augmented[col][k]
                    for k in range(8)
                ]
    if abs(det) < 1e-12:
        return _identity3x4()
    result = [[augmented[i][4 + j] for j in range(4)] for i in range(3)]
    if not all(math.isfinite(v) for row in result for v in row):
        return _identity3x4()
    return result


def _matrix_from_rows(rows):
    return Matrix(
        Vector4(*rows[0]),
        Vector4(*rows[1]),
        Vector4(*rows[2]),
    )


# ---------------------------------------------------------------------------
# Firmware post-processing
# ---------------------------------------------------------------------------


def fix_animation_curves(cgfx) -> int:
    """Fix start/end frames and force repeating interpolation on every curve."""
    fixed = 0
    for collection in (
        cgfx.data.skeletal_animations,
        cgfx.data.material_animations,
    ):
        for animation_name in collection:
            animation = collection[animation_name]
            for member_name in animation.member_animations_data:
                member = animation.member_animations_data[member_name]
                for attribute in CURVE_ATTRIBUTES:
                    curve = getattr(member, attribute, None)
                    if not isinstance(curve, FloatAnimationCurve):
                        continue
                    if not curve.segments:
                        continue
                    segment = curve.segments[0]
                    curve.start_frame = segment.start_frame
                    curve.end_frame = segment.end_frame
                    curve.pre_repeat_method = RepeatMethod.Repeat
                    curve.post_repeat_method = RepeatMethod.Repeat
                    fixed += 1
    return fixed


def fix_textures(cgfx) -> int:
    """Populate gl_format/gl_type on RGBA4444 textures to match official bannertool."""
    fixed = 0
    for tex_name in cgfx.data.textures:
        tex = cgfx.data.textures[tex_name]
        if getattr(tex, "hw_format", None) == 4:
            tex.gl_format = 0x6752  # GL_RGBA_NATIVE_DMP
            tex.gl_type = 0x8033    # GL_UNSIGNED_SHORT_4_4_4_4
            fixed += 1
    return fixed


class _AlignedImagTable(StringTable):
    """StringTable variant that pads every IMAG blob to 128 bytes for PICA200 DMA."""

    @staticmethod
    def correct(s: bytes | str) -> bytes:
        if isinstance(s, str):
            return s.encode() + b"\0"
        return s + b"\0" * (-len(s) % 128)

    def prepare(self, offset: int) -> int:
        self.offset = offset
        self.padding = -(offset + self.total) % 128
        self.total += self.padding
        return offset + self.total


def write_aligned_cgfx(cgfx) -> bytes:
    """Serialize CGFX with 128-byte aligned IMAG blobs (required by PICA200)."""
    strings = StringTable()
    imag = _AlignedImagTable()
    offset = cgfx.prepare(0, strings, imag)
    # Pad DATA string table so that IMAG content (after 8-byte 'IMAG'+size header)
    # starts on an exact 128-byte boundary.
    strings.offset = offset
    pad = -(offset + strings.total + 8) % 128
    strings.padding = pad
    strings.total += pad
    offset += strings.total
    cgfx.data.section_size = offset - cgfx.data.offset
    if not imag.empty():
        cgfx.header.nr_blocks = 2
        offset += 8  # IMAG header
    offset = imag.prepare(offset)
    cgfx.header.file_size = offset
    data = cgfx.write(strings, imag)
    data += strings.write()
    if not imag.empty():
        data += b"IMAG" + imag.size().to_bytes(4, "little") + imag.write()
    return data


def fix_skeleton(cmdl, cgfx=None) -> tuple[int, int]:
    """Set the HOME Menu skeleton flags and precompute real bone matrices."""
    skeleton = cmdl.skeleton
    skeleton.flags = skeleton.flags | SkeletonFlag.IsTranslateAnimationEnabled

    bones = sorted(list(skeleton.bones[bone_name] for bone_name in skeleton.bones),
                   key=lambda bone: bone.joint_id)
    bones_by_id = {}
    for bone in bones:
        if bone.joint_id in bones_by_id:
            raise RuntimeError(f"duplicate bone joint_id {bone.joint_id}")
        bones_by_id[bone.joint_id] = bone

    referenced = set()
    for shape in cmdl.shapes.data.contents:
        for primitive_set in shape.primitive_sets.data.contents:
            referenced.update(int(i) for i in primitive_set.related_bones.data.contents)

    # Keep IsNeedRendering on all mesh-referenced bones AND their ancestor chain.
    needed = set(referenced)
    for jid in list(referenced):
        cur = bones_by_id.get(jid)
        while cur is not None and cur.parent_id >= 0:
            needed.add(cur.parent_id)
            cur = bones_by_id.get(cur.parent_id)

    animated_names = set()
    if cgfx is not None:
        for anim_name in cgfx.data.skeletal_animations:
            anim = cgfx.data.skeletal_animations[anim_name]
            for member_name in anim.member_animations_data:
                animated_names.add(member_name)

    clear_anim_flags = (
        BoneFlag.IsIdentity
        | BoneFlag.IsTranslateZero
        | BoneFlag.IsRotateZero
    )
    for bone in bones:
        if bone.joint_id in needed:
            bone.flags = bone.flags | BoneFlag.IsNeedRendering
        else:
            bone.flags = bone.flags & ~BoneFlag.IsNeedRendering
        if bone.name in animated_names:
            bone.flags = bone.flags & ~clear_anim_flags

    worlds = {}
    visiting = set()

    def calculate(bone):
        if bone.joint_id in worlds:
            return worlds[bone.joint_id]
        if bone.joint_id in visiting:
            raise RuntimeError(f"cyclic bone hierarchy at {bone.name!r}")
        visiting.add(bone.joint_id)
        local = _build_local(bone)
        parent = bone.parent
        if parent is None and bone.parent_id >= 0:
            parent = bones_by_id.get(bone.parent_id)
        world = _multiply(calculate(parent), local) if parent is not None else local
        visiting.discard(bone.joint_id)
        worlds[bone.joint_id] = world
        bone.local = _matrix_from_rows(local)
        bone.world = _matrix_from_rows(world)
        bone.inverse_base = _matrix_from_rows(_inverse3x4(world))
        return world

    for bone in bones:
        calculate(bone)
    return len(bones), len(referenced)


def interleave_vertex_streams(cmdl) -> int:
    """Pack each shape's vertex streams into bannertool's interleaved layout."""
    interleaved_shapes = 0
    for shape in cmdl.shapes.data.contents:
        attributes = list(shape.vertex_attributes.data.contents)
        streams = [a for a in attributes if isinstance(a, VertexStream)]
        has_bone_index = any(
            int(getattr(a, "usage", -1)) == int(VertexAttributeUsage.BoneIndex)
            for a in attributes
        )
        if len(streams) > 1 and not has_bone_index:
            sizes = []
            counts = []
            for stream in streams:
                component_size = _COMPONENT_SIZES.get(int(stream.format_type))
                if component_size is None:
                    raise RuntimeError(
                        f"unsupported vertex component type {stream.format_type!r} "
                        f"in shape {shape.name!r}"
                    )
                entry_size = component_size * int(stream.components_count)
                if entry_size <= 0:
                    raise RuntimeError(
                        f"invalid vertex entry size in shape {shape.name!r}"
                    )
                if len(stream.vertex_stream_data) % entry_size:
                    raise RuntimeError(
                        f"misaligned vertex stream in shape {shape.name!r}"
                    )
                sizes.append(entry_size)
                counts.append(len(stream.vertex_stream_data) // entry_size)
            if len(set(counts)) != 1:
                raise RuntimeError(
                    f"vertex stream length mismatch in shape {shape.name!r}: {counts}"
                )
            vertex_count = counts[0]
            if vertex_count == 0:
                continue

            stride = sum(sizes)
            packed = bytearray(stride * vertex_count)
            for vertex in range(vertex_count):
                cursor = vertex * stride
                for stream, entry_size in zip(streams, sizes):
                    start = vertex * entry_size
                    packed[cursor:cursor + entry_size] = (
                        stream.vertex_stream_data[start:start + entry_size]
                    )
                    cursor += entry_size

            ivs = InterleavedVertexStream()
            ivs.usage = 21  # NW4C VertexAttributeUsage::Interleave (matches official bannertool)
            ivs.vertex_data_entry_size = stride
            ivs.vertex_stream_data = bytes(packed)
            offset = 0
            for stream, entry_size in zip(streams, sizes):
                stream.vertex_stream_data = b""
                stream.vert_offset = offset
                ivs.vertex_streams.add(stream)
                offset += entry_size
            new_attributes = List()
            new_attributes.add(ivs)
            shape.vertex_attributes = new_attributes
            interleaved_shapes += 1

        for primitive_set in shape.primitive_sets.data.contents:
            for primitive in primitive_set.primitives.data.contents:
                # Official bannertool output references a single buffer object and flags=8.
                primitive.buffer_objects.data.contents[:] = [0]
                primitive.flags = 8
    return interleaved_shapes


def regenerate_dictionaries(cmdl) -> None:
    cmdl.skeleton.bones.dict.regenerate()
    cmdl.materials.dict.regenerate()
    cmdl.animation_group_descriptions.dict.regenerate()
    for group_name in cmdl.animation_group_descriptions:
        group = cmdl.animation_group_descriptions[group_name]
        group.members.dict.regenerate()


# ---------------------------------------------------------------------------
# Byte-level self checks
# ---------------------------------------------------------------------------


def _check_finite_bones(cmdl) -> None:
    for bone_name in cmdl.skeleton.bones:
        bone = cmdl.skeleton.bones[bone_name]
        if bone.parent_id >= bone.joint_id:
            raise RuntimeError(
                f"bone ordering violation: {bone.name!r} parent_id="
                f"{bone.parent_id} joint_id={bone.joint_id}"
            )
        for matrix in (bone.local, bone.world, bone.inverse_base):
            for column in matrix.columns:
                for value in (column.x, column.y, column.z, column.w):
                    if not math.isfinite(value):
                        raise RuntimeError(
                            f"non-finite matrix value on bone {bone.name!r}: {value}"
                        )


def _check_finite_animations(cgfx) -> None:
    for collection in (
        cgfx.data.skeletal_animations,
        cgfx.data.material_animations,
    ):
        for animation_name in collection:
            animation = collection[animation_name]
            for member_name in animation.member_animations_data:
                member = animation.member_animations_data[member_name]
                for attribute in CURVE_ATTRIBUTES:
                    curve = getattr(member, attribute, None)
                    if not isinstance(curve, FloatAnimationCurve):
                        continue
                    if not math.isfinite(curve.start_frame) or not math.isfinite(
                        curve.end_frame
                    ):
                        raise RuntimeError(
                            f"non-finite curve range in {animation_name}/"
                            f"{member_name}/{attribute}"
                        )
                    for segment in curve.segments:
                        for key in segment.keys:
                            values = [key.frame, key.value]
                            for slope in ("in_slope", "out_slope"):
                                if hasattr(key, slope):
                                    values.append(getattr(key, slope))
                            if not all(math.isfinite(v) for v in values):
                                raise RuntimeError(
                                    f"non-finite keyframe in {animation_name}/"
                                    f"{member_name}/{attribute}"
                                )


def _verify_dictionaries(data: bytes) -> tuple[int, int]:
    """Scan CGFX bytes for DICT blocks and validate every NW4C lookup."""
    verified_blocks = 0
    verified_entries = 0
    cursor = 0
    while True:
        start = data.find(b"DICT", cursor)
        if start < 0:
            break
        cursor = start + 4
        if start + 12 > len(data):
            continue
        size = struct.unpack_from("<I", data, start + 4)[0]
        count = struct.unpack_from("<i", data, start + 8)[0]
        if count < 1:
            continue
        # DICT header is 12 bytes followed by (count + 1) 16-byte nodes
        # (index 0 is the sentinel root).
        if size != 12 + 16 * (count + 1) or start + size > len(data):
            continue

        nodes = []
        names = []
        valid = True
        for index in range(count + 1):
            node_offset = start + 12 + 16 * index
            refbit, left, right, name_ref, _content_ref = struct.unpack_from(
                "<ihhii", data, node_offset
            )
            if not (0 <= left <= count) or not (0 <= right <= count):
                valid = False
                break
            nodes.append((refbit, left, right))
            if index == 0:
                continue
            name_offset = node_offset + 8 + name_ref
            if not (0 <= name_offset < len(data)):
                valid = False
                break
            end = data.find(b"\0", name_offset, min(len(data), name_offset + 4096))
            if end < 0 or end == name_offset:
                valid = False
                break
            names.append(data[name_offset:end])
        if not valid or not names:
            continue

        max_length = max(len(name) for name in names)
        for entry_index, name in enumerate(names, start=1):
            key = name.ljust(max_length, b"\0")
            current = 0
            left = nodes[0][1]
            steps = 0
            while 0 <= left <= count and (nodes[current][0] & 0xFFFFFFFF) > (nodes[left][0] & 0xFFFFFFFF):
                current = left
                refbit = nodes[current][0]
                if refbit < 0 or (refbit >> 3) >= len(key):
                    left = -1
                    break
                bit = (key[refbit >> 3] >> (refbit & 7)) & 1
                left = nodes[current][2] if bit else nodes[current][1]
                steps += 1
                if steps > 2 * count + 4:
                    left = -1
                    break
            if left != entry_index:
                raise RuntimeError(
                    "DICT lookup mismatch at 0x%x: entry %d (%r) resolved to %d"
                    % (start, entry_index, name.decode("utf-8", "replace"), left)
                )
        verified_blocks += 1
        verified_entries += len(names)

    if verified_blocks == 0:
        raise RuntimeError("self-check: no valid DICT blocks found in output")
    return verified_blocks, verified_entries


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------


def _resolve(path_value: str) -> Path:
    path = Path(path_value)
    if not path.is_absolute():
        path = ROOT / path
    return path


def _verify_textures_aligned(data: bytes) -> int:
    """Assert every ImageTextureCtr TXOB has 128-byte aligned data and valid GL format."""
    checked = 0
    cursor = 0
    while True:
        pos = data.find(b"TXOB", cursor)
        if pos < 0:
            break
        cursor = pos + 4
        if pos < 4 or pos + 72 > len(data):
            continue
        if struct.unpack_from("<I", data, pos - 4)[0] != 0x20000011:
            continue
        gl_fmt, gl_type = struct.unpack_from("<II", data, pos + 28)
        hw_fmt = struct.unpack_from("<I", data, pos + 48)[0]
        sz, off_rel = struct.unpack_from("<Ii", data, pos + 64)
        abs_off = pos + 68 + off_rel
        if abs_off % 128 != 0:
            raise RuntimeError(
                f"self-check: TXOB at 0x{pos:x} data offset 0x{abs_off:x} is not 128-byte aligned"
            )
        if abs_off + sz > len(data):
            raise RuntimeError(
                f"self-check: TXOB at 0x{pos:x} data [0x{abs_off:x}, 0x{abs_off + sz:x}) out of bounds"
            )
        if hw_fmt == 4 and (gl_fmt != 0x6752 or gl_type != 0x8033):
            raise RuntimeError(
                f"self-check: TXOB at 0x{pos:x} has invalid RGBA4444 GL format 0x{gl_fmt:x}/0x{gl_type:x}"
            )
        checked += 1
    if checked == 0:
        raise RuntimeError("self-check: no ImageTextureCtr TXOB found in output")
    return checked


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="Compile a glTF/GLB banner into a HOME Menu compatible CGFX."
    )
    parser.add_argument(
        "--in",
        dest="in_path",
        default="assets_native/banner_3d.glb",
        help="input glTF/GLB (default: assets_native/banner_3d.glb)",
    )
    parser.add_argument(
        "--out",
        dest="out_path",
        default="assets_native/banner_3d.cgfx",
        help="output CGFX (default: assets_native/banner_3d.cgfx)",
    )
    args = parser.parse_args(argv)

    in_path = _resolve(args.in_path)
    out_path = _resolve(args.out_path)
    if not in_path.is_file():
        raise RuntimeError(f"input model not found: {in_path}")

    _install_float_segment_guard()

    gltf = gltflib.GLTF.load(str(in_path), load_file_resources=True)
    cgfx = pycgfx_main.convert_gltf(gltf)

    cmdl = cgfx.data.models["COMMON"]
    if cmdl is None:
        raise RuntimeError("pycgfx did not create the COMMON model")

    curve_count = fix_animation_curves(cgfx)
    tex_count = fix_textures(cgfx)
    bone_count, referenced_count = fix_skeleton(cmdl, cgfx)
    interleaved_count = interleave_vertex_streams(cmdl)
    regenerate_dictionaries(cmdl)

    out_bytes = write_aligned_cgfx(cgfx)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(out_bytes)

    # --- strict self checks -------------------------------------------------
    if len(out_bytes) > MAX_CGFX_SIZE:
        raise RuntimeError(
            f"CGFX too large: {len(out_bytes)} bytes (max {MAX_CGFX_SIZE})"
        )
    if bone_count > 16:
        raise RuntimeError(f"too many bones: {bone_count} (max 16)")
    _check_finite_bones(cmdl)
    _check_finite_animations(cgfx)
    dict_blocks, dict_entries = _verify_dictionaries(out_bytes)
    aligned_tex_count = _verify_textures_aligned(out_bytes)

    print(
        f"[compile_banner_cgfx] {in_path.name} -> {out_path} "
        f"({len(out_bytes)} bytes, limit {MAX_CGFX_SIZE})"
    )
    print(
        f"[compile_banner_cgfx] bones={bone_count} (mesh-referenced="
        f"{referenced_count}) curves={curve_count} "
        f"interleaved_shapes={interleaved_count} textures={tex_count} (128B-aligned={aligned_tex_count})"
    )
    print(
        f"[compile_banner_cgfx] DICT blocks={dict_blocks} entries={dict_entries}: "
        "all NW4C lookups hit their own index"
    )
    print("[compile_banner_cgfx] self-check: OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
