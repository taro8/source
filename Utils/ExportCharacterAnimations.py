"""Run in Blender background mode with --python this-file -- mapping.xml [options]."""

import argparse
import json
import math
from pathlib import Path, PureWindowsPath
import struct
import sys
import tempfile
import xml.etree.ElementTree as ET

import bpy


def mappings(path, output_root, selected_actions):
    tree = ET.parse(path).getroot()
    if tree.tag != "CharacterAnimations":
        raise ValueError(f"{path}: expected CharacterAnimations root")

    exports = {}
    found = set()
    for row in tree.findall("Animation"):
        name = row.get("action")
        if not name or (selected_actions and name not in selected_actions):
            continue
        found.add(name)
        relative = PureWindowsPath(row.attrib["file"])
        if relative.anchor or ".." in relative.parts or relative.suffix.lower() != ".glb":
            raise ValueError(f"{name}: file must be a relative GLB path")
        target = output_root.joinpath(*relative.parts).resolve()
        if not target.is_relative_to(output_root):
            raise ValueError(f"{name}: file is outside the data root")
        fps, start = float(row.attrib["fps"]), float(row.get("start", "0"))
        if not math.isfinite(fps) or not math.isfinite(start) or fps <= 0 or start < 0:
            raise ValueError(f"{name}: invalid fps or start time")
        job = (name, fps, start, row.get("clip") or "*")
        if target in exports and exports[target] != job:
            raise ValueError(f"Conflicting export settings for {target}")
        exports[target] = job
    if missing := selected_actions - found:
        raise ValueError(f"Actions are missing from the XML: {', '.join(sorted(missing))}")
    return exports


def read_glb(path):
    glb = path.read_bytes()
    size, chunk = struct.unpack_from("<I4s", glb, 12)
    if glb[:4] != b"glTF" or chunk != b"JSON":
        raise ValueError(f"{path}: expected a GLB")
    return json.loads(glb[20:20 + size]), glb[20 + size:]


def hierarchy(data):
    nodes = data["nodes"]
    result = {node["name"]: None for node in nodes}
    if len(result) != len(nodes):
        raise ValueError("Skeleton has duplicate node names")
    for node in nodes:
        for index in node.get("children", []):
            result[nodes[index]["name"]] = node["name"]
    return result


def shared_rig(data_root):
    config = data_root / "ANIMS" / "Gltf" / "Soldiers.txt"
    for line in config.read_text(encoding="utf-8-sig").splitlines():
        fields = line.strip().split(maxsplit=1)
        if len(fields) == 2 and fields[0] == "rig":
            name = PureWindowsPath(fields[1].strip().strip('"'))
            return hierarchy(read_glb(data_root.joinpath(*name.parts))[0])
    raise ValueError(f"No shared rig configured in {config}")


def verify_clip(path, name, start, rig_parents):
    data, binary = read_glb(path)
    animations = data.get("animations", [])
    if len(animations) != 1 or (name != "*" and animations[0].get("name") != name):
        raise ValueError(f"expected exactly one matching clip ({name})")
    clip = animations[0]
    parents = hierarchy(data)
    channels = []
    skipped = set()
    for channel in clip["channels"]:
        node = data["nodes"][channel["target"]["node"]]["name"]
        if node not in rig_parents:
            skipped.add(node)
            continue
        if parents[node] != rig_parents[node]:
            raise ValueError(f"{node}: parent differs from the shared rig")
        channels.append(channel)
    if not channels:
        raise ValueError("No animation channels match the shared rig")
    first = min(data["accessors"][clip["samplers"][c["sampler"]]["input"]]["min"][0]
                for c in channels)
    if not math.isclose(first, start, abs_tol=0.0001):
        raise ValueError(f"first key is at {first:.6f}s, mapping expects {start:.6f}s")
    if skipped:
        print(f"Skipped tracks outside the shared rig: {', '.join(sorted(skipped))}", flush=True)
        indices = sorted({channel["sampler"] for channel in channels})
        remap = {old: new for new, old in enumerate(indices)}
        clip["channels"] = channels
        clip["samplers"] = [clip["samplers"][index] for index in indices]
        for channel in channels:
            channel["sampler"] = remap[channel["sampler"]]
        document = json.dumps(data, separators=(",", ":")).encode()
        document += b" " * (-len(document) % 4)
        header = struct.pack("<4sIII4s", b"glTF", 2, 20 + len(document) + len(binary),
                             len(document), b"JSON")
        path.write_bytes(header + document + binary)


def export_action(rig, scene, target, job, overwrite, rig_parents):
    name, fps, start, clip_name = job
    action = bpy.data.actions.get(name)
    if not action:
        raise ValueError(f"Blender Action not found: {name}")
    slots = [slot for slot in action.slots if slot.target_id_type == "OBJECT"]
    if len(slots) != 1:
        raise ValueError(f"{name}: expected one Action slot for the rig")

    rig.animation_data.action = action
    rig.animation_data.action_slot = slots[0]
    scene.frame_start = math.floor(action.frame_range[0])
    scene.frame_end = math.ceil(action.frame_range[1])
    scene.render.fps = math.ceil(fps)
    scene.render.fps_base = scene.render.fps / fps
    scene.frame_set(scene.frame_start)

    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as temp:
        staged = Path(temp) / target.name
        result = bpy.ops.export_scene.gltf(
            filepath=str(staged),
            export_format="GLB",
            use_selection=True,
            export_animation_mode="ACTIVE_ACTIONS",
            export_force_sampling=True,
            export_frame_range=True,
            export_anim_slide_to_zero=start == 0,
            export_def_bones=False,
        )
        if "FINISHED" not in result:
            raise RuntimeError(f"Blender failed to export {name}")
        verify_clip(staged, clip_name, start, rig_parents)
        if overwrite:
            staged.replace(target)
        else:
            staged.rename(target)
    print(f"Exported {name} -> {target}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mapping", type=Path)
    parser.add_argument("--rig", default="rig")
    parser.add_argument("--action", action="append", default=[], help="Export only this Action, repeatable.")
    parser.add_argument("--output-root", type=Path, help="Defaults to the data root above TableData.")
    parser.add_argument("--overwrite", action="store_true", help="Replace existing GLBs.")
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    data_root = args.mapping.resolve().parent.parent
    root = (args.output_root or data_root).resolve()
    exports = mappings(args.mapping, root, set(args.action))
    if not exports:
        raise ValueError("No matching Actions to export")
    if not args.overwrite:
        existing = [str(path) for path in exports if path.exists()]
        if existing:
            raise FileExistsError("Output files already exist. Use --overwrite or --output-root.\n"
                                  + "\n".join(existing))

    rig = bpy.data.objects.get(args.rig)
    if not rig or rig.type != "ARMATURE":
        raise ValueError(f"Armature not found: {args.rig}")
    scene = bpy.context.scene
    if rig.name not in scene.objects:
        scene = next((scene for scene in bpy.data.scenes if rig.name in scene.objects), None)
        if scene is None:
            raise ValueError(f"Armature is not linked to any scene: {args.rig}")
        bpy.context.window.scene = scene

    for obj in bpy.context.selected_objects:
        obj.select_set(False)
    rig.hide_set(False)
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    for track in rig.animation_data_create().nla_tracks:
        track.mute = True
    rig_parents = shared_rig(data_root)
    for target, job in exports.items():
        export_action(rig, scene, target, job, args.overwrite, rig_parents)


if __name__ == "__main__":
    main()
