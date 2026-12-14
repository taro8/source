"""Read-only comparison of JA2 body and action GLB node hierarchies. Python 3.8+."""
import argparse
import json
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET


def read_glb(path):
    with path.open('rb') as f:
        magic, version, size, length, kind = struct.unpack('<4sIII4s', f.read(20))
        if (magic, version, kind) != (b'glTF', 2, b'JSON') or size != path.stat().st_size:
            raise ValueError(f'{path} is not a valid GLB 2.0 container')
        if not 20 + length <= size <= 32 * 1024 * 1024:
            raise ValueError(f'check chunk length or 32 MiB file limit in {path}')
        return json.loads(f.read(length))


def parents(nodes):
    return {child: node.get('name', '') for node in nodes for child in node.get('children', [])}


def check(rig, path, clip_name, action=''):
    data = read_glb(path)
    clips = data.get('animations', [])
    if clip_name == '*':
        clip_name = action if len(clips) > 1 else ''
        if len(clips) > 1 and not clip_name:
            raise ValueError('multiple animations require an action or explicit clip name')
    if clip_name:
        clips = [a for a in clips if a.get('name') == clip_name]
    if len(clips) != 1:
        raise ValueError(f'expected one matching clip for {clip_name}, found {len(clips)}')
    clip = clips[0]
    nodes = data['nodes']
    parent = parents(nodes)
    errors, targets = set(), set()
    for channel in clip['channels']:
        target = channel['target']
        idx = target['node']
        name = nodes[idx].get('name')
        targets.add(idx)
        if target['path'] not in ('rotation', 'translation', 'scale'):
            errors.add(f'{name} has an unsupported channel')
        if clip['samplers'][channel['sampler']].get('interpolation', 'LINEAR') not in ('STEP', 'LINEAR'):
            errors.add(f'{name} needs STEP or LINEAR')
        if not name or name not in rig:
            errors.add(f'missing target {name!r}')
        elif rig[name] is None:
            errors.add(f'{name} has duplicate names or a matrix transform in body')
        elif parent.get(idx) != rig[name] or parent.get(idx) == '':
            errors.add(f'{name} parent is {parent.get(idx)!r} in clip and {rig[name]!r} in body')
    if not targets:
        errors.add('empty animation')
    status = 'FAIL' if errors else 'PASS'
    print(f"{status} {path.name} [{clip.get('name') or 'unnamed'}] ({len(targets)} targets, {len(errors)} issues)")
    for issue in sorted(errors)[:8]:
        print('  ', issue)
    return bool(errors)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, default=Path(__file__).resolve().parents[1] / 'gamedir' / 'Data-1.13')
    parser.add_argument('--body', default='REGMALE', help='Body type in CharacterModels.xml')
    parser.add_argument('--clip', default='*', help='Named clip for explicit GLB paths')
    parser.add_argument('files', nargs='*', type=Path, help='Action GLBs, otherwise all mapped actions')
    args = parser.parse_args()
    tables = args.data / 'TableData'
    meshes = ET.parse(tables / 'CharacterModels.xml')
    bodies = {b.attrib['type']: b for b in meshes.findall('Body') if bool(b.get('file')) != bool(b.get('mesh'))}
    paths = {m.attrib['id']: m.attrib['file'] for m in meshes.findall('Mesh')}
    binding = bodies[args.body]
    file = binding.get('file') or paths[binding.attrib['mesh']]
    path = args.data / file.replace('\\', '/')
    body = read_glb(path)
    nodes = body['nodes']
    if not any('skin' in n and 'mesh' in n for n in nodes):
        raise ValueError('no skinned body mesh')
    parent = parents(nodes)
    rig = {}
    for idx, node in enumerate(nodes):
        name = node.get('name')
        if name and 'skin' not in node:
            rig[name] = None if name in rig or 'matrix' in node else parent.get(idx)
    print(args.body, path)
    jobs = [(p, args.clip, '') for p in args.files]
    if not jobs:
        mappings = ET.parse(tables / 'CharacterAnimations.xml')
        jobs = [(args.data / a.attrib['file'].replace('\\', '/'), a.get('clip') or '*', a.get('action', ''))
                for a in mappings.iter('Animation')]
    if not jobs:
        raise ValueError('no mapped animations')
    failed = False
    for filename, clip, action in dict.fromkeys(jobs):
        try:
            failed |= check(rig, filename, clip, action)
        except (OSError, ValueError, IndexError, KeyError, TypeError, struct.error) as error:
            print('FAIL', filename, error)
            failed = True
    return int(failed)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, IndexError, KeyError, TypeError, struct.error, ET.ParseError) as error:
        sys.exit(f'Cannot read configuration or body: {error}')
