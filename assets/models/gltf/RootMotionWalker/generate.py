# Writes RootMotionWalker.gltf: a box figure whose clips move its root node, for root motion (examples/37_attachments).
#   Walk  the root travels 1.2 m along +Z per 1 s loop, the body bobs, the legs and arms swing
#   Idle  the root stays, the body breathes
#   Turn  as Walk, on a quarter of a circle to the left: the root turns 90 degrees about +Y per loop
# Run: python generate.py (no dependencies). The output is deterministic.
import base64
import json
import math
import struct

KEYS = 25


def box(sx, sy, sz, cy):
    # 24 vertices (4 per face, each face its own normal), 36 indices; centered on x and z, from cy - sy/2 to cy + sy/2.
    positions, normals, indices = [], [], []
    faces = [((1, 0, 0), (0, 1, 0)), ((-1, 0, 0), (0, 1, 0)), ((0, 1, 0), (0, 0, 1)), ((0, -1, 0), (0, 0, 1)), ((0, 0, 1), (1, 0, 0)), ((0, 0, -1), (1, 0, 0))]
    half = (sx / 2, sy / 2, sz / 2)
    for n, u in faces:
        v = (n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0])
        base = len(positions)
        for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            p = [n[i] * half[i] + a * u[i] * half[i] + b * v[i] * half[i] for i in range(3)]
            p[1] += cy
            positions.append(p)
            normals.append(list(n))
        indices += [base, base + 1, base + 2, base, base + 2, base + 3]
    return positions, normals, indices


def quat_x(angle):
    return [math.sin(angle / 2), 0.0, 0.0, math.cos(angle / 2)]


def quat_y(angle):
    return [0.0, math.sin(angle / 2), 0.0, math.cos(angle / 2)]


class Writer:
    def __init__(self):
        self.data = bytearray()
        self.views = []
        self.accessors = []

    def add(self, floats_or_ints, kind, count, component, target=None, minmax=None):
        while len(self.data) % 4:
            self.data.append(0)
        offset = len(self.data)
        fmt = '<%d%s' % (len(floats_or_ints), 'f' if component == 5126 else 'H')
        self.data += struct.pack(fmt, *floats_or_ints)
        view = {'buffer': 0, 'byteOffset': offset, 'byteLength': len(self.data) - offset}
        if target:
            view['target'] = target
        self.views.append(view)
        accessor = {'bufferView': len(self.views) - 1, 'componentType': component, 'count': count, 'type': kind}
        if minmax:
            accessor['min'], accessor['max'] = minmax
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def main():
    w = Writer()
    meshes = []
    parts = {'body': (box(0.36, 0.5, 0.22, 0.25), 0), 'head': (box(0.22, 0.22, 0.22, 0.11), 1), 'leg': (box(0.12, 0.45, 0.12, -0.225), 2), 'arm': (box(0.09, 0.4, 0.09, -0.2), 2)}
    mesh_index = {}
    for name, ((positions, normals, indices), material) in parts.items():
        flat = [c for p in positions for c in p]
        lo = [min(p[i] for p in positions) for i in range(3)]
        hi = [max(p[i] for p in positions) for i in range(3)]
        pos = w.add(flat, 'VEC3', len(positions), 5126, 34962, (lo, hi))
        nor = w.add([c for n in normals for c in n], 'VEC3', len(normals), 5126, 34962)
        idx = w.add(indices, 'SCALAR', len(indices), 5123, 34963)
        mesh_index[name] = len(meshes)
        meshes.append({'name': name, 'primitives': [{'attributes': {'POSITION': pos, 'NORMAL': nor}, 'indices': idx, 'material': material}]})

    nodes = [
        {'name': 'root', 'children': [1]},
        {'name': 'hips', 'translation': [0.0, 0.45, 0.0], 'children': [2, 4, 5]},
        {'name': 'body', 'mesh': mesh_index['body'], 'children': [3, 6, 7]},
        {'name': 'head', 'mesh': mesh_index['head'], 'translation': [0.0, 0.52, 0.0]},
        {'name': 'leg_L', 'mesh': mesh_index['leg'], 'translation': [0.1, 0.0, 0.0]},
        {'name': 'leg_R', 'mesh': mesh_index['leg'], 'translation': [-0.1, 0.0, 0.0]},
        {'name': 'arm_L', 'mesh': mesh_index['arm'], 'translation': [0.24, 0.46, 0.0]},
        {'name': 'hand_R', 'mesh': mesh_index['arm'], 'translation': [-0.24, 0.46, 0.0]},
    ]

    animations = []
    for clip in ('Walk', 'Idle', 'Turn'):
        times = [i / (KEYS - 1) for i in range(KEYS)]
        time_accessor = w.add(times, 'SCALAR', KEYS, 5126, None, ([0.0], [1.0]))
        channels, samplers = [], []

        def channel(node, path, values, kind):
            samplers.append({'input': time_accessor, 'output': w.add([c for v in values for c in v], kind, KEYS, 5126), 'interpolation': 'LINEAR'})
            channels.append({'sampler': len(samplers) - 1, 'target': {'node': node, 'path': path}})

        walking = clip != 'Idle'
        root = [[0.0, 0.0, 1.2 * t if walking else 0.0] for t in times]
        if clip == 'Turn':
            angles = [0.5 * math.pi * t for t in times]
            radius = 1.2 / angles[-1]
            root = [[radius * (1.0 - math.cos(a)), 0.0, radius * math.sin(a)] for a in angles]
            channel(0, 'rotation', [quat_y(a) for a in angles], 'VEC4')
        hips = [[0.0, 0.45 + (0.03 * abs(math.sin(2 * math.pi * t)) if walking else 0.0), 0.0] for t in times]
        swing = [0.6 * math.sin(2 * math.pi * t) if walking else 0.0 for t in times]
        breath = [0.04 * math.sin(2 * math.pi * t) if not walking else 0.0 for t in times]
        channel(0, 'translation', root, 'VEC3')
        channel(1, 'translation', hips, 'VEC3')
        channel(2, 'rotation', [quat_x(b) for b in breath], 'VEC4')
        channel(4, 'rotation', [quat_x(s) for s in swing], 'VEC4')
        channel(5, 'rotation', [quat_x(-s) for s in swing], 'VEC4')
        channel(6, 'rotation', [quat_x(-0.8 * s) for s in swing], 'VEC4')
        channel(7, 'rotation', [quat_x(0.8 * s) for s in swing], 'VEC4')
        animations.append({'name': clip, 'channels': channels, 'samplers': samplers})

    materials = [
        {'name': 'body', 'pbrMetallicRoughness': {'baseColorFactor': [0.2, 0.45, 0.8, 1.0], 'metallicFactor': 0.0, 'roughnessFactor': 0.6}},
        {'name': 'head', 'pbrMetallicRoughness': {'baseColorFactor': [0.95, 0.75, 0.55, 1.0], 'metallicFactor': 0.0, 'roughnessFactor': 0.6}},
        {'name': 'limb', 'pbrMetallicRoughness': {'baseColorFactor': [0.15, 0.15, 0.2, 1.0], 'metallicFactor': 0.0, 'roughnessFactor': 0.7}},
    ]
    gltf = {
        'asset': {'version': '2.0', 'generator': 'RASM assets/models/gltf/RootMotionWalker/generate.py'},
        'scene': 0,
        'scenes': [{'nodes': [0]}],
        'nodes': nodes,
        'meshes': meshes,
        'materials': materials,
        'animations': animations,
        'accessors': w.accessors,
        'bufferViews': w.views,
        'buffers': [{'byteLength': len(w.data), 'uri': 'data:application/octet-stream;base64,' + base64.b64encode(bytes(w.data)).decode('ascii')}],
    }
    with open('RootMotionWalker.gltf', 'w', newline='\n') as f:
        json.dump(gltf, f, separators=(',', ':'))
        f.write('\n')


if __name__ == '__main__':
    main()
