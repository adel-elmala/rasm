# Writes the decal textures of examples/39_decals and the image test `decals` (python generate.py, no dependencies; the
# output is deterministic). Each image is 256 x 256 RGBA8.
#   arrow_albedo.png    a worn yellow road arrow pointing up (+Y of the decal's box): the image's way up
#   impact_albedo.png   a burnt impact: dark, its alpha fading out at the rim
#   impact_normal.png   its crater, rim and cracks as a tangent-space normal map (+Y up, as glTF)
#   impact_orm.png      occlusion in the crater, rough everywhere, not metal
#   plate_albedo.png    a steel plate with rounded corners
#   plate_normal.png    its bevel and rivets
#   plate_orm.png       metal, fairly smooth
#   grid_albedo.png     thin white lines, 8 x 8 cells: shows the mips and any shimmer
#   splat_albedo.png    a red paint splat
# Albedo is sRGB color with alpha; the normal and ORM maps are linear (UNORM). Texels outside a shape keep its color
# with alpha 0, so filtering never pulls in black.
import math
import os
import struct
import zlib

SIZE = 256
HERE = os.path.dirname(os.path.abspath(__file__))


def write_png(name, pixels):
    rows = b"".join(b"\x00" + bytes(pixels[y * SIZE * 4:(y + 1) * SIZE * 4]) for y in range(SIZE))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")
    with open(os.path.join(HERE, name), "wb") as f:
        f.write(png)


def hash2(x, y, seed):
    h = (x * 374761393 + y * 668265263 + seed * 982451653) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def value_noise(u, v, cells, seed):
    x, y = u * cells, v * cells
    x0, y0 = int(math.floor(x)), int(math.floor(y))
    fx, fy = x - x0, y - y0
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a = hash2(x0 % cells, y0 % cells, seed)
    b = hash2((x0 + 1) % cells, y0 % cells, seed)
    c = hash2(x0 % cells, (y0 + 1) % cells, seed)
    d = hash2((x0 + 1) % cells, (y0 + 1) % cells, seed)
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def fbm(u, v, seed):
    return 0.5 * value_noise(u, v, 8, seed) + 0.3 * value_noise(u, v, 16, seed + 1) + 0.2 * value_noise(u, v, 32, seed + 2)


def clamp01(x):
    return max(0.0, min(1.0, x))


def smoothstep(a, b, x):
    t = clamp01((x - a) / (b - a))
    return t * t * (3 - 2 * t)


def to8(x):
    return int(round(clamp01(x) * 255.0))


def image(fn):
    # fn(u, v) -> (r, g, b, a) in 0..1, u to the right and v up from the bottom, at the texel's center.
    pixels = []
    for row in range(SIZE):
        for col in range(SIZE):
            u = (col + 0.5) / SIZE
            v = 1.0 - (row + 0.5) / SIZE
            pixels += [to8(c) for c in fn(u, v)]
    return pixels


def normal_map(height, strength):
    # A tangent-space normal from a height field: x = -dh/du, y = -dh/dv (v up), z = 1, scaled to 0..1.
    h = [[height((col + 0.5) / SIZE, 1.0 - (row + 0.5) / SIZE) for col in range(SIZE)] for row in range(SIZE)]
    pixels = []
    for row in range(SIZE):
        for col in range(SIZE):
            dx = (h[row][min(col + 1, SIZE - 1)] - h[row][max(col - 1, 0)]) * 0.5 * SIZE
            dy = (h[max(row - 1, 0)][col] - h[min(row + 1, SIZE - 1)][col]) * 0.5 * SIZE
            n = (-dx * strength, -dy * strength, 1.0)
            length = math.sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])
            pixels += [to8(c / length * 0.5 + 0.5) for c in n] + [255]
    return pixels


def arrow(u, v):
    # A shaft and a head pointing up, worn by noise.
    x, y = u - 0.5, v - 0.5
    shaft = abs(x) < 0.09 and -0.4 < y < 0.12
    head = y >= 0.08 and y < 0.42 and abs(x) < (0.42 - y) * 0.85
    inside = 1.0 if (shaft or head) else 0.0
    wear = smoothstep(0.52, 0.68, fbm(u, v, 3))
    return (0.95, 0.75, 0.12, inside * (1.0 - 0.6 * wear))


def crater_height(u, v):
    x, y = u - 0.5, v - 0.5
    r = math.sqrt(x * x + y * y)
    bowl = -0.035 * smoothstep(0.22, 0.0, r)
    rim = 0.012 * math.exp(-((r - 0.24) / 0.05) ** 2)
    angle = math.atan2(y, x)
    cracks = 0.0
    for k in range(7):
        a = k * 0.9 + 0.3 * hash2(k, 1, 9)
        d = abs(math.sin(angle - a)) * r
        cracks -= 0.006 * smoothstep(0.012, 0.0, d) * smoothstep(0.45, 0.2, r) * (1.0 if math.cos(angle - a) > 0 else 0.0)
    return bowl + rim + cracks + 0.002 * fbm(u, v, 5)


def impact(u, v):
    x, y = u - 0.5, v - 0.5
    r = math.sqrt(x * x + y * y)
    soot = smoothstep(0.46, 0.12, r + 0.08 * (fbm(u, v, 7) - 0.5))
    burnt = smoothstep(0.2, 0.0, r)
    c = 0.05 + 0.1 * (1.0 - burnt)
    return (c, c * 0.9, c * 0.8, soot)


def impact_orm(u, v):
    x, y = u - 0.5, v - 0.5
    r = math.sqrt(x * x + y * y)
    return (1.0 - 0.6 * smoothstep(0.22, 0.0, r), 0.92, 0.0, 1.0)


def rounded_box(u, v, half, radius):
    x, y = abs(u - 0.5) - (half - radius), abs(v - 0.5) - (half - radius)
    outside = math.sqrt(max(x, 0.0) ** 2 + max(y, 0.0) ** 2) + min(max(x, y), 0.0) - radius
    return outside


RIVETS = [(0.5 + sx * 0.36, 0.5 + sy * 0.36) for sx in (-1, 1) for sy in (-1, 1)] + [(0.5, 0.5 + s * 0.36) for s in (-1, 1)] + [(0.5 + s * 0.36, 0.5) for s in (-1, 1)]


def plate_height(u, v):
    d = rounded_box(u, v, 0.44, 0.06)
    h = 0.02 * smoothstep(0.0, -0.03, d)
    for cx, cy in RIVETS:
        r = math.sqrt((u - cx) ** 2 + (v - cy) ** 2)
        h += 0.008 * math.sqrt(max(0.0, 1.0 - (r / 0.025) ** 2))
    return h


def plate(u, v):
    d = rounded_box(u, v, 0.44, 0.06)
    alpha = smoothstep(0.004, -0.004, d)
    streak = 0.06 * (fbm(u * 0.2, v * 3.0, 11) - 0.5)
    return (0.62 + streak, 0.64 + streak, 0.67 + streak, alpha)


def plate_orm(u, v):
    return (1.0, 0.3 + 0.15 * fbm(u, v, 13), 1.0, 1.0)


def grid(u, v):
    cell = 1.0 / 8.0
    du = abs((u + cell * 0.5) % cell - cell * 0.5)
    dv = abs((v + cell * 0.5) % cell - cell * 0.5)
    line = max(smoothstep(0.006, 0.002, du), smoothstep(0.006, 0.002, dv))
    border = 1.0 if (u < 0.012 or u > 0.988 or v < 0.012 or v > 0.988) else 0.0
    return (1.0, 1.0, 1.0, max(line, border))


def splat(u, v):
    x, y = u - 0.5, v - 0.5
    r = math.sqrt(x * x + y * y)
    angle = math.atan2(y, x)
    edge = 0.25 + 0.06 * math.sin(angle * 5.0 + 1.0) + 0.05 * math.sin(angle * 11.0) + 0.06 * (fbm(u, v, 17) - 0.5)
    alpha = smoothstep(edge + 0.01, edge - 0.01, r)
    for k in range(9):
        a = k * 0.7 + hash2(k, 3, 19) * 0.5
        d = 0.33 + 0.1 * hash2(k, 4, 19)
        cx, cy = 0.5 + math.cos(a) * d, 0.5 + math.sin(a) * d
        rr = 0.015 + 0.025 * hash2(k, 5, 19)
        alpha = max(alpha, smoothstep(rr + 0.008, rr - 0.004, math.sqrt((u - cx) ** 2 + (v - cy) ** 2)))
    return (0.7, 0.04, 0.05, alpha)


def main():
    write_png("arrow_albedo.png", image(arrow))
    write_png("impact_albedo.png", image(impact))
    write_png("impact_normal.png", normal_map(crater_height, 2.0))
    write_png("impact_orm.png", image(impact_orm))
    write_png("plate_albedo.png", image(plate))
    write_png("plate_normal.png", normal_map(plate_height, 2.0))
    write_png("plate_orm.png", image(plate_orm))
    write_png("grid_albedo.png", image(grid))
    write_png("splat_albedo.png", image(splat))


if __name__ == "__main__":
    main()
