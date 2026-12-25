# Writes TextureSettings.gltf: quads for the wrap modes of glTF samplers, and for normal maps under a texture transform
# (the image test texture_settings). Run it in this folder: python generate.py
import base64
import json
import math
import struct
import zlib

REPEAT, MIRROR, CLAMP = 10497, 33648, 33071
NEAREST, LINEAR = 9728, 9729


def to_uri(mime, data):
    return f'data:{mime};base64,' + base64.b64encode(data).decode()


def make_png(size, bits, get_pixel):
    """An RGB image of 8 or 16 bits per channel: get_pixel(x, y) gives its three integers, y down."""
    texel = '>HHH' if bits == 16 else '>BBB'
    rows = b''.join(b'\0' + b''.join(struct.pack(texel, *get_pixel(x, y)) for x in range(size)) for y in range(size))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, bits, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b'')


def get_flag(x, y):
    """An F on white, with another color along each edge: every flip, repeat and clamp looks different."""
    if x == 0:
        return 220, 40, 40
    if x == 15:
        return 40, 160, 60
    if y == 0:
        return 40, 80, 220
    if y == 15:
        return 230, 180, 30
    stem = 5 <= x <= 6 and 3 <= y <= 12
    bars = 5 <= x <= 11 and y in (3, 4) or 5 <= x <= 9 and y in (7, 8)
    return (30, 30, 30) if stem or bars else (235, 235, 235)


def get_dome(x, y):
    """A 16-bit normal map of one dome, up and left of the middle. Its y points up in the image."""
    dx, dy = (x + 0.5) / 64 - 0.38, (y + 0.5) / 64 - 0.38
    distance = math.hypot(dx, dy)
    slope = 0.75 * math.sin(math.pi * distance / 0.3) if distance < 0.3 else 0.0
    nx, ny = (dx / distance * slope, -dy / distance * slope) if distance > 0 else (0.0, 0.0)
    return tuple(round(32767.5 + 32767.5 * n) for n in (nx, ny, math.sqrt(1 - nx * nx - ny * ny)))


def main():
    buffer = b''
    views, accessors = [], []

    def add(values, kind, component=5126, bounds=False):
        nonlocal buffer
        flat = [v for value in values for v in value] if kind != 'SCALAR' else values
        data = struct.pack(f'<{len(flat)}{"f" if component == 5126 else "H"}', *flat)
        views.append({'buffer': 0, 'byteOffset': len(buffer), 'byteLength': len(data)})
        accessor = {'bufferView': len(views) - 1, 'componentType': component, 'count': len(values), 'type': kind}
        if bounds:
            accessor.update(min=[min(c) for c in zip(*values)], max=[max(c) for c in zip(*values)])
        accessors.append(accessor)
        buffer += data
        return len(accessors) - 1

    # A quad of 1 x 1 that faces +z. v grows downwards, so its tangent is +x with w = 1.
    corners = [(-0.5, -0.5), (0.5, -0.5), (0.5, 0.5), (-0.5, 0.5)]
    position = add([(x, y, 0.0) for x, y in corners], 'VEC3', bounds=True)
    normal = add([(0.0, 0.0, 1.0)] * 4, 'VEC3')
    # Normals that lean outwards, as on a coarse smooth mesh: interpolated, they are shorter than 1 in the middle.
    round_normal = add([(2 * x / math.sqrt(3), 2 * y / math.sqrt(3), 1 / math.sqrt(3)) for x, y in corners], 'VEC3')
    tangent = add([(1.0, 0.0, 0.0, 1.0)] * 4, 'VEC4')
    uv_three = add([(3 * (x + 0.5) - 1, 3 * (0.5 - y) - 1) for x, y in corners], 'VEC2')    # -1 to 2: a repeat on each side
    uv_one = add([(x + 0.5, 0.5 - y) for x, y in corners], 'VEC2')
    index = add([0, 1, 2, 0, 2, 3], 'SCALAR', 5123)

    samplers, textures, materials, meshes, nodes = [], [], [], [], []

    def add_quad(name, attributes, material, x, y):
        materials.append({'name': name, **material})
        meshes.append({'name': name, 'primitives': [{'attributes': attributes, 'indices': index, 'material': len(materials) - 1}]})
        nodes.append({'name': name, 'mesh': len(meshes) - 1, 'translation': [x, y, 0.0]})

    # Left: u's mode by column and v's by row (repeat, mirror, clamp). Every second quad takes the nearest filter, which half
    # of those give as minFilter only.
    modes = [('repeat', REPEAT), ('mirror', MIRROR), ('clamp', CLAMP)]
    for row, (v_name, wrap_t) in enumerate(modes):
        for column, (u_name, wrap_s) in enumerate(modes):
            cell = row * 3 + column
            filters = {'magFilter': LINEAR, 'minFilter': 9987} if cell % 2 == 0 else {'magFilter': NEAREST} if cell % 4 == 1 else {'minFilter': NEAREST}
            samplers.append({'wrapS': wrap_s, 'wrapT': wrap_t, **filters})
            textures.append({'sampler': len(samplers) - 1, 'source': 0})
            material = {'pbrMetallicRoughness': {'baseColorTexture': {'index': len(textures) - 1}, 'metallicFactor': 0.0, 'roughnessFactor': 1.0}}
            add_quad(f'{u_name}_{v_name}', {'POSITION': position, 'NORMAL': normal, 'TEXCOORD_0': uv_three}, material, -2.75 + 1.1 * column, 1.1 - 1.1 * row)

    # Right: the dome under a transform, with the mesh's tangents and, beside it, without. Both must be lit from the same side.
    samplers.append({'wrapS': REPEAT, 'wrapT': REPEAT, 'magFilter': LINEAR, 'minFilter': 9987})
    textures.append({'sampler': len(samplers) - 1, 'source': 1})
    # The turn is by 60 degrees around the image's middle.
    turn = -math.pi / 3
    around_middle = [0.5 - 0.5 * (math.cos(turn) + math.sin(turn)), 0.5 - 0.5 * (math.cos(turn) - math.sin(turn))]
    transforms = [('none', None), ('turned', {'rotation': turn, 'offset': around_middle}), ('mirrored', {'scale': [-1.0, 1.0], 'offset': [1.0, 0.0]})]
    for row, (name, transform) in enumerate(transforms):
        for column, frame in enumerate(('tangents', 'derivatives')):
            reference = {'index': len(textures) - 1}
            if transform:
                reference['extensions'] = {'KHR_texture_transform': transform}
            attributes = {'POSITION': position, 'NORMAL': round_normal if name == 'turned' else normal, 'TEXCOORD_0': uv_one}
            if frame == 'tangents':
                attributes['TANGENT'] = tangent
            material = {'pbrMetallicRoughness': {'baseColorFactor': [0.6, 0.6, 0.65, 1.0], 'metallicFactor': 0.0, 'roughnessFactor': 0.6}, 'normalTexture': reference}
            add_quad(f'{name}_{frame}', attributes, material, 1.2 + 1.1 * column, 1.1 - 1.1 * row)

    gltf = {
        'asset': {'version': '2.0', 'generator': 'RASM assets/models/gltf/TextureSettings/generate.py'},
        'extensionsUsed': ['KHR_texture_transform'],
        'scene': 0,
        'scenes': [{'nodes': list(range(len(nodes)))}],
        'nodes': nodes,
        'meshes': meshes,
        'materials': materials,
        'textures': textures,
        'samplers': samplers,
        'images': [{'name': 'flag', 'uri': to_uri('image/png', make_png(16, 8, get_flag))}, {'name': 'dome', 'uri': to_uri('image/png', make_png(64, 16, get_dome))}],
        'accessors': accessors,
        'bufferViews': views,
        'buffers': [{'byteLength': len(buffer), 'uri': to_uri('application/octet-stream', buffer)}],
    }
    with open('TextureSettings.gltf', 'w', newline='\n') as f:
        json.dump(gltf, f, indent=1)
        f.write('\n')


if __name__ == '__main__':
    main()
