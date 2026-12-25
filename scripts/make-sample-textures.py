#!/usr/bin/env python3
# Rebuilds the test content's panel textures in source/test/content/textures/trims/panels:
# painted plating (its colour), a mask of lit windows (its emissive) and the plating's relief (its
# normal map, glTF's convention, +Y up the image), all 256x256 and tileable; and the generated face's
# wrinkle maps and region masks (below), in source/test/content/textures/characters/face. Writes the
# PNGs to the current directory; the KTX 2 files are encoded from them with KTX-Software's ktx tool (nixpkgs
# ktx-tools, the version the engine reads, in devenv):
#
#   python3 scripts/make-sample-textures.py
#   ktx create --format R8G8B8_SRGB --encode uastc --uastc-quality 2 --zstd 19 \
#       --generate-mipmap panels-color.png \
#       source/test/content/textures/trims/panels/panels-color.ktx2
#   ktx create --format R8G8B8_SRGB --encode basis-lz --clevel 2 --qlevel 192 \
#       --generate-mipmap panels-emissive.png \
#       source/test/content/textures/trims/panels/panels-emissive.ktx2
#
# The two encodings are Basis Universal's two modes, UASTC and ETC1S, so the test content takes
# both through the transcoder. The normal map is the one PNG kept as it is, the cook encoding it
# (cp panels-normal.png source/test/content/textures/trims/panels/). The seed is fixed: the same
# script makes the same images.
import random, struct, zlib

SIZE = 256
random.seed(7)

# RGB, or RGBA where the pixels have four channels, at the pixels' own size.
def png(path, pixels):
    raw = b''.join(b'\0' + bytes(c for px in row for c in px) for row in pixels)
    def chunk(kind, data):
        body = kind + data
        return struct.pack('>I', len(data)) + body + struct.pack('>I', zlib.crc32(body) & 0xffffffff)
    colour = 6 if len(pixels[0][0]) == 4 else 2
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', len(pixels[0]), len(pixels), 8, colour, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw, 9)))
        f.write(chunk(b'IEND', b''))

# Panels: rows 32 high, panels 64 wide, every other row offset by half a panel, as plating is.
ROW, WIDE = 32, 64
def panel_of(x, y):
    row = y // ROW
    shift = (WIDE // 2) * (row % 2)
    return row, ((x + shift) % SIZE) // WIDE, (x + shift) % WIDE, y % ROW

tints = {}
for row in range(SIZE // ROW):
    for col in range(SIZE // WIDE):
        tints[(row, col)] = random.uniform(-14, 14)
# A few panels are a darker service colour.
for key in random.sample(sorted(tints), 5):
    tints[key] -= 38

hull, lights = [], []
for y in range(SIZE):
    hull_row, light_row = [], []
    for x in range(SIZE):
        row, col, px, py = panel_of(x, y)
        base = 162 + tints[(row, col)] + random.uniform(-4, 4)
        r, g, b = base, base + 2, base + 7
        if px < 2 or py < 2:
            # The seam between plates.
            r, g, b = 62, 64, 70
        elif (px in (5, WIDE - 6)) and (py in (5, ROW - 6)):
            # Rivets at a plate's corners.
            r, g, b = r + 40, g + 40, b + 40
        elif 2 <= py < 4 or 2 <= px < 4:
            # A highlight along the plate's leading edges.
            r, g, b = r + 12, g + 12, b + 12
        hull_row.append(tuple(max(0, min(255, int(c))) for c in (r, g, b)))

        lit = (0, 0, 0)
        # Windows in every other row: a strip of small ports along the middle of the plate.
        if row % 2 == 1 and 13 <= py < 19 and 8 <= px < WIDE - 8 and (px - 8) % 12 < 7:
            warmth = 0.85 + 0.15 * ((col * 7 + row * 3) % 5) / 4
            if (row * 13 + col * 5 + (px - 8) // 12) % 6 != 0:
                lit = (255, int(214 * warmth), int(150 * warmth))
        light_row.append(lit)
    hull.append(hull_row)
    lights.append(light_row)

png('panels-color.png', hull)
png('panels-emissive.png', lights)

# The plating's relief, a height in texels: the seams sunk, the plates' leading edges bevelled and a
# dome on each rivet. The normal map is its gradient, +Y up the image, so a texel's green grows where
# the height falls towards the bottom of the image.
import math
SEAM_DEPTH, BEVEL, RIVET_RADIUS, RIVET_HEIGHT, SLOPE = 2.0, 1.0, 3.0, 1.5, 1.0

def height(x, y):
    _, _, px, py = panel_of(x % SIZE, y % SIZE)
    if px < 2 or py < 2:
        return -SEAM_DEPTH
    h = 0.0
    if 2 <= px < 4 or 2 <= py < 4:
        h -= BEVEL
    for cx in (5, WIDE - 6):
        for cy in (5, ROW - 6):
            d2 = (px - cx) ** 2 + (py - cy) ** 2
            h += RIVET_HEIGHT * math.sqrt(max(0.0, 1 - d2 / RIVET_RADIUS ** 2))
    return h

relief = []
for y in range(SIZE):
    row = []
    for x in range(SIZE):
        dx = (height(x + 1, y) - height(x - 1, y)) / 2
        dy = (height(x, y + 1) - height(x, y - 1)) / 2
        nx, ny, nz = -dx * SLOPE, dy * SLOPE, 1.0
        length = math.sqrt(nx * nx + ny * ny + nz * nz)
        row.append(tuple(int(round((c / length * 0.5 + 0.5) * 255)) for c in (nx, ny, nz)))
    relief.append(row)
png('panels-normal.png', relief)

# The generated face's wrinkles (docs/characters.md, "Wrinkle maps"; source/test/test_meshes.cpp's
# face), over its texture coordinates: u = 0.5 + atan2(x, z) / 2 pi round it, v = 0.5 - y / 0.24 down
# it, its front at u = 0.5. Two wrinkle maps, 512x512, normal maps of crease depths as the panels' is:
# a, the forehead's lines, the crow's feet at the eyes' outer corners and the nose's bunching; b, the
# frown's two lines between the brows. And two region masks at a quarter of their size, linear, a
# region a channel: mask, forehead, squintLeft, squintRight and nose, which wrinkle map a reads; mask-b,
# the frown, which b reads, and the cheeks, which a reads too, for its blush (face-skin.material.yaml).
# And a's colour map, 256x256: the face's white, as its base colour map is, with the blush over the
# cheeks, kept clear of the other regions' masks so only the blush region flushes. They are kept as
# PNGs, the cook encoding them:
#   cp face-wrinkles-*.png source/test/content/textures/characters/face/
WRINKLE_SIZE, MASK_SIZE = 512, 128
CREASE_DEPTH, CREASE_WIDTH, CREASE_SLOPE = 3.0, 0.004, 1.5
EYE_U, EYE_V, CORNER_U = 0.06, 0.375, 0.105

def segment_distance(u, v, a, b):
    ax, ay, bx, by = a[0], a[1], b[0], b[1]
    dx, dy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((u - ax) * dx + (v - ay) * dy) / (dx * dx + dy * dy)))
    return math.hypot(u - (ax + t * dx), v - (ay + t * dy)), t

# Each crease a groove along a segment, deepest at its middle and fading to nothing at its ends.
def crease_height(u, v, creases):
    h = 0.0
    for a, b in creases:
        d, t = segment_distance(u, v, a, b)
        h -= CREASE_DEPTH * math.exp(-(d / CREASE_WIDTH) ** 2) * math.sin(math.pi * t)
    return h

forehead = [((0.43, v + 0.01 * i), (0.57, v + 0.01 * i)) for i, v in enumerate((0.15, 0.19, 0.23))]
crows = []
for side in (-1, 1):
    corner = (0.5 + side * CORNER_U, EYE_V)
    for angle in (-0.45, 0.0, 0.45):
        crows.append(((corner[0] + side * 0.004, corner[1] + 0.004 * math.sin(angle)),
                      (corner[0] + side * 0.04 * math.cos(angle), corner[1] + 0.04 * math.sin(angle))))
nose = [((0.485, v), (0.515, v)) for v in (0.46, 0.48, 0.50)]
frown = [((0.5 + du, 0.26), (0.5 + du * 1.4, 0.33)) for du in (-0.012, 0.012)]

def wrinkle_map(creases):
    scale = WRINKLE_SIZE
    heights = [[crease_height((x + 0.5) / scale, (y + 0.5) / scale, creases) for x in range(scale)]
               for y in range(scale)]
    rows = []
    for y in range(scale):
        row = []
        for x in range(scale):
            dx = (heights[y][min(x + 1, scale - 1)] - heights[y][max(x - 1, 0)]) / 2
            dy = (heights[min(y + 1, scale - 1)][x] - heights[max(y - 1, 0)][x]) / 2
            nx, ny, nz = -dx * CREASE_SLOPE, dy * CREASE_SLOPE, 1.0
            length = math.sqrt(nx * nx + ny * ny + nz * nz)
            row.append(tuple(int(round((c / length * 0.5 + 0.5) * 255)) for c in (nx, ny, nz)))
        rows.append(row)
    return rows

png('face-wrinkles-a-normal.png', wrinkle_map(forehead + crows + nose))
png('face-wrinkles-b-normal.png', wrinkle_map(frown))

# A region's mask: 1 within a box, easing to 0 over a margin round it.
def box(u, v, u0, u1, v0, v1, margin=0.02):
    du = max(u0 - u, 0.0, u - u1) / margin
    dv = max(v0 - v, 0.0, v - v1) / margin
    return max(0.0, 1.0 - math.hypot(du, dv))

def mask(regions):
    rows = []
    for y in range(MASK_SIZE):
        v = (y + 0.5) / MASK_SIZE
        row = []
        for x in range(MASK_SIZE):
            u = (x + 0.5) / MASK_SIZE
            row.append(tuple(int(round(region(u, v) * 255)) for region in regions))
        rows.append(row)
    return rows

png('face-wrinkles-mask.png', mask([
    lambda u, v: box(u, v, 0.42, 0.58, 0.13, 0.26),
    lambda u, v: box(u, v, 0.5 + CORNER_U, 0.5 + CORNER_U + 0.04, EYE_V - 0.03, EYE_V + 0.03),
    lambda u, v: box(u, v, 0.5 - CORNER_U - 0.04, 0.5 - CORNER_U, EYE_V - 0.03, EYE_V + 0.03),
    lambda u, v: box(u, v, 0.48, 0.52, 0.45, 0.51)]))
CHEEK_U0, CHEEK_U1, CHEEK_V0, CHEEK_V1 = 0.07, 0.15, 0.46, 0.54
def cheeks(u, v, margin=0.02):
    return max(box(u, v, 0.5 + CHEEK_U0, 0.5 + CHEEK_U1, CHEEK_V0, CHEEK_V1, margin),
               box(u, v, 0.5 - CHEEK_U1, 0.5 - CHEEK_U0, CHEEK_V0, CHEEK_V1, margin))

png('face-wrinkles-mask-b.png', mask([
    lambda u, v: box(u, v, 0.48, 0.52, 0.25, 0.34),
    cheeks, lambda u, v: 0.0, lambda u, v: 0.0]))

BLUSH, COLOR_SIZE = (255, 175, 165), 256
png('face-wrinkles-a-color.png', [
    [tuple(int(round(255 + (b - 255) * cheeks((x + 0.5) / COLOR_SIZE, (y + 0.5) / COLOR_SIZE)))
           for b in BLUSH) for x in range(COLOR_SIZE)] for y in range(COLOR_SIZE)])

# The generated eye's maps (source/test/test_meshes.cpp's eye; docs/rendering.md, "Eyes"), over the
# texture coordinates of its front, u = 0.5 + x / 24 mm and v = 0.5 - y / 24 mm, as MetaHuman paints an
# eye about the map's centre, into source/test/content/textures/characters/eye:
#   cp eye-color.png eye-occlusion-color.png eye-tear-line-color.png \
#       source/test/content/textures/characters/eye/
# eye-color: the iris, 6 mm in radius (0.25 of the map), its fibres round a pupil of 1.8 mm, and the
# sclera, paler to the centre, painted flat: the limbal ring is the shader's. eye-occlusion-color: the
# occlusion shell's alpha, over the same coordinates, darkest at the opening's edge and towards the
# upper lid. eye-tear-line-color: the tear line's alpha, u along the lower lid and v across it.
import math
EYE = 512
def smooth(a, b, x):
    t = min(max((x - a) / (b - a), 0.0), 1.0)
    return t * t * (3 - 2 * t)
random.seed(11)
fibres = [(random.randint(20, 90), random.uniform(0, 2 * math.pi), random.uniform(0.3, 1.0))
          for _ in range(9)]
def eye_colour(u, v):
    x, y = u - 0.5, v - 0.5
    r = math.hypot(x, y)
    if r < 0.075:
        return (0.02, 0.02, 0.025)
    if r < 0.25:
        angle = math.atan2(y, x)
        fibre = sum(w * math.sin(n * angle + p + 9 * r) for n, p, w in fibres) / 9
        within = (r - 0.075) / 0.175
        inner, outer = (0.55, 0.38, 0.18), (0.24, 0.42, 0.52)
        mix = smooth(0.15, 0.45, within)
        c = [a + (b - a) * mix for a, b in zip(inner, outer)]
        return tuple(min(max(x * (0.85 + 0.35 * fibre), 0.0), 1.0) for x in c)
    pink = smooth(0.3, 0.5, r)
    return (0.93, 0.89 - 0.08 * pink, 0.86 - 0.1 * pink)
# Two by two samples a texel, averaged in linear light, then written as sRGB.
def srgb(c):
    c = c * 12.92 if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055
    return int(round(min(max(c, 0.0), 1.0) * 255))
def painted(size_x, size_y, paint):
    rows = []
    for j in range(size_y):
        row = []
        for i in range(size_x):
            acc = [0.0] * 4
            for dj in (0.25, 0.75):
                for di in (0.25, 0.75):
                    s = paint((i + di) / size_x, (j + dj) / size_y)
                    for k in range(len(s)):
                        acc[k] += s[k] / 4
            row.append(tuple(srgb(c) for c in acc[:3]) + ((int(round(acc[3] * 255)),) if len(paint(0.5, 0.5)) == 4 else ()))
        rows.append(row)
    return rows
png('eye-color.png', painted(EYE, EYE, eye_colour))
# The occlusion: the opening's almond (half-width 11.5 mm, 6 mm above the axis, 5 mm below) in
# millimetres over the map's 24.
def occlusion(u, v):
    x, y = (u - 0.5) * 24, (0.5 - v) * 24
    q = math.hypot(x / 11.5, y / (6.0 if y >= 0 else 5.0))
    edge = 0.85 * smooth(0.55, 1.0, q)
    top = 0.35 * smooth(-2.0, 6.0, y)
    return (1.0, 1.0, 1.0, min(edge + top * (1 - edge), 1.0))
png('eye-occlusion-color.png', painted(256, 256, occlusion))
def tear(u, v):
    taper = smooth(0.0, 0.15, u) * smooth(0.0, 0.15, 1 - u)
    return (1.0, 1.0, 1.0, 0.6 * taper * math.exp(-((v - 0.4) / 0.25) ** 2))
png('eye-tear-line-color.png', painted(128, 32, tear))

# The hair cards' base colour (source/test/test_meshes.cpp's hair cards; docs/rendering.md, "Alpha-tested
# materials"), into source/test/content/textures/characters/hair-cards:
#   cp hair-cards-color.png source/test/content/textures/characters/hair-cards/
# Strands from their roots at the top of the image (v = 0) towards their tips, each waving, tapering and
# ending at its own length; its alpha one inside it, falling to none across a texel at its edge, so the
# cut-out's edge is the shader's to sharpen. The colour is darker at the roots.
HAIR = 128
random.seed(13)
strands = [(random.uniform(0.08, 0.92), random.uniform(0.012, 0.03), random.uniform(0.7, 1.0),
            random.uniform(0, 2 * math.pi), random.uniform(0.01, 0.03)) for _ in range(14)]
def hair(u, v):
    alpha = 0.0
    for centre, width, length, phase, wave in strands:
        if v > length:
            continue
        half = width * (1 - v / length)
        distance = abs(u - centre - wave * math.sin(phase + 9 * v))
        alpha = max(alpha, 1 - smooth(half - 0.5 / HAIR, half + 0.5 / HAIR, distance))
    shade = 0.6 + 0.4 * v
    return (0.42 * shade, 0.27 * shade, 0.15 * shade, alpha)
png('hair-cards-color.png', painted(HAIR, HAIR, hair))

# A grille's base colour (materials/props/grille.material.yaml), into
# source/test/content/textures/props/grille: a plate with square holes through it, the alpha falling to none
# across a texel at a hole's edge, as the strands' does.
GRILLE_HOLES = 6
def grille(u, v):
    # How far inside a hole's edge, in shares of the image.
    inside = min(0.34 - abs(math.fmod(at * GRILLE_HOLES, 1) - 0.5) for at in (u, v)) / GRILLE_HOLES
    return (0.62, 0.64, 0.68, 1 - smooth(-0.5 / HAIR, 0.5 / HAIR, inside))
png('grille-color.png', painted(HAIR, HAIR, grille))

# Hair finer than a pixel (materials/characters/soft-hair.material.yaml), into
# source/test/content/textures/characters/hair-cards, as above: the cards' strands again, six times as many and a
# quarter as broad, white, for the material to colour, and none at the roots' edge and the tips', where the
# image repeats.
FINE = 256
random.seed(17)
fine = [(random.uniform(0.04, 0.96), random.uniform(0.003, 0.007), random.uniform(0.55, 0.96),
         random.uniform(0, 2 * math.pi), random.uniform(0.01, 0.03)) for _ in range(84)]
def fine_hair(u, v):
    alpha = 0.0
    if v < 0.04:
        return (1, 1, 1, alpha)
    for centre, width, length, phase, wave in fine:
        if v > length:
            continue
        half = width * (1 - v / length)
        distance = abs(u - centre - wave * math.sin(phase + 9 * v))
        alpha = max(alpha, 1 - smooth(half - 0.5 / FINE, half + 0.5 / FINE, distance))
    return (1, 1, 1, alpha)
png('soft-hair-color.png', painted(FINE, FINE, fine_hair))

# A roughness that rises evenly across the image (materials/debug/mirror-ramp.material.yaml), as glTF packs
# it: no occlusion, the roughness in green, all metal. Into source/test/content/textures/debug/roughness-ramp.
png('roughness-ramp-orm.png', [[(255, x, 255) for x in range(SIZE)] for _ in range(4)])
