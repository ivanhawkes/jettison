# Makes the test content's particle sheets, source/test/content/textures/effects, with Blender, headless, no window:
#
#   blender -b --factory-startup --python scripts/make-particle-sheets.py [-- smoke|camp-fire|narrow-flame|wok-fire]
#
# smoke-mask.png is a puff of smoke from its beginning until it has thinned away, to be played once over a particle's
# life. camp-fire-mask.png is a fire on a bed of wood that burns on, its last frames mixed into those before its first, to
# be played round and round, and holds heat and no colour, which is the material's. Each is 64 frames in rows of eight,
# from the top left (docs/rendering-effects.md, "Particles with pictures"): Blender's gas simulation, seen from the side.
# wok-fire-mask.png is a burner's flame round the test content's wok (models/wok.glb), which is in the simulation, and is
# seen from no side: each frame holds the heat of every place in its box ("Flames with depth").
# The committed files were made by Blender 5.3.1; another version may make others, and the files are what counts.
import os
import shutil
import sys
import tempfile

import bpy
import mathutils
import numpy as np

CONTENT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'source', 'test', 'content')
OUT = os.path.join(CONTENT, 'textures', 'effects')

# The frames across a sheet and down it, and a frame's side in texels.
ACROSS, CELL = 8, 256
FRAMES = ACROSS * ACROSS

# The simulation's cells along a side of its cube.
CELLS = 128

# A flame's frames simulated before its first, for it to be burning by then, those its end is mixed over, and those from
# one swell of a camp fire to the next: 22 a second make two swells of one half a metre wide.
FLAME_BEFORE, FLAME_MIXED, PUFF = 40, 16, 11

# How much smoke, and flame of a density of one, as deep as the cube, stop, give and cover.
SMOKE_THICKNESS, FLAME_HEAT, FLAME_COVER = 10.0, 14.0, 9.0

# The smoke's frames simulated before its first, for its sources to be one puff by then.
SMOKE_BEFORE = 10

# How far from its middle a frame of the smoke reaches, in how far its smoke is from it in the mean.
REACH = 2.5

# The part of a frame's side a flame comes in over from its foot.
FLAME_FOOT = 0.06

# A flame from a nozzle: how wide it is where it leaves, as a share of what the simulation made, and how far up the
# frame it is before it is that wide.
NOZZLE, NOZZLE_REACH = 0.5, 0.3

# How strongly smoke faces its way, in a frame's strongest, below which it is taken more and more for a ball's: where it
# is thin, or its slopes undo one another, what is left changes from one texel to the next, which shows as specks.
FAINT = 0.3

# The part of a frame's side its edges fade over, for nothing to be cut by them.
MARGIN = 0.06

# A volume's levels to a tile, one in each of its channels (particle_volume.glsl).
LEVELS_A_TILE = 4

# The wok's fire: the side in metres of the cube it burns in, how high the wok's lowest place and the burner's ports
# are in it, how far from its middle the ports are, how many there are and how thick a flame leaves one.
WOK_CUBE, WOK_FOOT, PORT_FOOT, PORT_RING, PORTS, PORT = 1.2, 0.21, 0.1, 0.15, 12, 0.018
# Its volume, a drum in the cube's middle: how wide it is, how high it begins and ends, all in metres; the texels across a
# tile; and the tiles across and down a frame.
WOK_WIDE, WOK_FROM, WOK_TO, WOK_TEXELS, WOK_TILES = 1.1, 0.07, 0.87, 96, (4, 3)
# The part of a volume's half width, and of its height from its top, a flame goes out over, for nothing to be cut by them.
WOK_MARGIN = 0.15
# At the ports the least heat there is, for a flame that is fresh from one to have no cool edge, and how high in metres
# above the wok's lowest place cool heats are all let be.
FRESH, FRESH_OVER = 0.45, 0.04


def simulate(frames, build):
    """The density and the flame of each frame, by height, depth and width, of what build puts in the cube."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.frame_start, scene.frame_end = 1, frames
    cache = tempfile.mkdtemp(prefix='particle-sheets-')
    try:
        bpy.ops.mesh.primitive_cube_add(size=2)
        cube = bpy.context.object
        domain = cube.modifiers.new('fluid', 'FLUID')
        domain.fluid_type = 'DOMAIN'
        settings = domain.domain_settings
        settings.domain_type = 'GAS'
        settings.resolution_max = CELLS
        settings.cache_directory = cache
        settings.cache_type = 'ALL'
        settings.cache_frame_start, settings.cache_frame_end = 1, frames
        settings.use_adaptive_domain = False
        build(settings)
        with bpy.context.temp_override(object=cube, active_object=cube, selected_objects=[cube]):
            bpy.ops.fluid.bake_all()
        for frame in range(1, frames + 1):
            scene.frame_set(frame)
            made = cube.evaluated_get(bpy.context.evaluated_depsgraph_get()).modifiers['fluid'].domain_settings
            shape = tuple(made.domain_resolution)[::-1]
            grids = [np.array(grid[:], dtype=np.float32) for grid in (made.density_grid, made.flame_grid)]
            yield [grid.reshape(shape) if grid.size else np.zeros(shape, np.float32) for grid in grids]
    finally:
        shutil.rmtree(cache)


def source(place, radius, kind, last=None, flat=1.0, **settings):
    """A ball, or a flatter one, that gives off smoke or fire, until its last frame where it has one."""
    bpy.ops.mesh.primitive_uv_sphere_add(radius=radius, location=place)
    ball = bpy.context.object
    ball.scale.z = flat
    fluid = ball.modifiers.new('fluid', 'FLUID')
    fluid.fluid_type = 'FLOW'
    flow = fluid.flow_settings
    flow.flow_type, flow.flow_behavior = kind, 'INFLOW'
    for name, value in settings.items():
        setattr(flow, name, value)
    if last is not None:
        flow.use_inflow = True
        flow.keyframe_insert('use_inflow', frame=last)
        flow.use_inflow = False
        flow.keyframe_insert('use_inflow', frame=last + 1)
    return flow


def smoothed(grid, times):
    for _ in range(times):
        for axis in range(grid.ndim):
            grid = 0.25 * np.roll(grid, 1, axis) + 0.5 * grid + 0.25 * np.roll(grid, -1, axis)
    return grid


def seen(density, thickness):
    """What a camera in front sees of a density: its cover, and the way its surface faces, to the right, up and out."""
    # Depth first, the nearest first.
    depth = np.moveaxis(density, 1, 0) * (thickness / CELLS)
    before = np.cumsum(depth, 0) - depth
    share = np.exp(-before) * (1.0 - np.exp(-depth))
    slopes = np.gradient(smoothed(depth, 3))
    facing = np.stack([-(slope * share).sum(0) for slope in (slopes[2], slopes[1])] + [(slopes[0] * share).sum(0)], -1)
    return 1.0 - np.exp(-depth.sum(0)), facing


def framed(image, middle=(0.5 * CELLS, 0.5 * CELLS), reach=0.5 * CELLS):
    """The square of an image so far about a middle, up and across, as a frame, by cubic curves through its cells."""
    for axis in (0, 1):
        size = image.shape[axis]
        at = middle[axis] + ((np.arange(CELL) + 0.5) / CELL * 2.0 - 1.0) * reach - 0.5
        cell = np.floor(at).astype(int)
        part = (at - cell).reshape([-1 if other == axis else 1 for other in range(image.ndim)])
        # Nothing past its edges.
        held = np.pad(image, [(1, 1) if other == axis else (0, 0) for other in range(image.ndim)])
        take = lambda step: np.take(held, np.clip(cell + step, -1, size) + 1, axis)
        a, b, c, d = (take(step) for step in (-1, 0, 1, 2))
        image = b + 0.5 * part * (c - a + part * (2 * a - 5 * b + 4 * c - d + part * (3 * (b - c) + d - a)))
    return image


def faded(cover):
    """A frame's cover let go to nothing at its edges."""
    away = np.minimum(np.arange(CELL) + 0.5, CELL - np.arange(CELL) - 0.5) / (CELL * MARGIN)
    edge = np.clip(away, 0.0, 1.0)
    edge = edge * edge * (3.0 - 2.0 * edge)
    return np.clip(cover, 0.0, 1.0) * edge[:, None] * edge[None, :]


def normals(facing):
    """A normal map's red and green, a ball's where it hardly faces any way."""
    across = (np.arange(CELL) + 0.5) / CELL * 2.0 - 1.0
    ball = np.stack(np.broadcast_arrays(across[None, :], across[:, None]), -1)
    ball = ball / np.maximum(np.linalg.norm(ball, axis=-1, keepdims=True), 1.0)
    strength = np.maximum(np.linalg.norm(facing, axis=-1, keepdims=True), 1.0e-9)
    share = np.clip(strength / (FAINT * np.quantile(strength, 0.95)), 0.0, 1.0)
    way = facing / strength
    return 0.5 + 0.5 * (way[..., :2] * share + ball * (1.0 - share))


def save(name, frames):
    """Frames whose rows go up, as a sheet whose first is at the top left."""
    rows = [np.concatenate(frames[row * ACROSS:(row + 1) * ACROSS], 1) for row in reversed(range(ACROSS))]
    sheet = np.clip(np.concatenate(rows, 0), 0.0, 1.0).astype(np.float32)
    image = bpy.data.images.new(name, sheet.shape[1], sheet.shape[0], alpha=True)
    image.colorspace_settings.name = 'Non-Color'
    image.alpha_mode = 'CHANNEL_PACKED'
    image.pixels.foreach_set(sheet.ravel())
    image.filepath_raw = os.path.join(OUT, name)
    image.file_format = 'PNG'
    image.save()


def make_smoke():
    def build(settings):
        settings.alpha, settings.beta = 0.0, 0.07
        settings.vorticity = 0.1
        for place, radius in (((-0.13, 0.05, -0.55), 0.17), ((0.14, -0.10, -0.50), 0.15), ((0.02, 0.13, -0.36), 0.16),
                              ((-0.05, -0.15, -0.42), 0.14), ((0.08, 0.09, -0.66), 0.15)):
            source(place, radius, 'SMOKE', 5, density=1.0, volume_density=1.0, temperature=1.5,
                   use_initial_velocity=True, velocity_coord=(2.0 * place[0], 2.0 * place[1], 0.2), velocity_random=0.5)

    # Its middle and how wide it is, smooth from frame to frame, for each frame to be full of it.
    seen_frames, places = [], []
    for density, _ in simulate(SMOKE_BEFORE + FRAMES, build):
        seen_frames.append(seen(density, SMOKE_THICKNESS))
        weights = density.sum(1)
        total = max(weights.sum(), 1.0e-6)
        up, across = np.mgrid[0:weights.shape[0], 0:weights.shape[1]] + 0.5
        middle = (weights * up).sum() / total, (weights * across).sum() / total
        away = np.sqrt((weights * ((up - middle[0]) ** 2 + (across - middle[1]) ** 2)).sum() / total)
        places.append((*middle, REACH * away))
    places = np.array(places)
    at = np.arange(len(places))
    places = np.stack([np.polyval(np.polyfit(at[3:], places[3:, part], 5), at) for part in range(3)], -1)
    masks = []
    for (cover, facing), (up, across, reach) in list(zip(seen_frames, places))[SMOKE_BEFORE:]:
        cover, facing = (framed(image, (up, across), reach) for image in (cover, facing))
        cover = faded(cover)
        masks.append(np.concatenate([normals(facing), np.zeros((CELL, CELL, 1)), cover[..., None]], -1))
    save('smoke-mask.png', masks)


def gusting(flow, frames, fuel, course, swelling=0.9, least=0.0):
    """A source's fuel over its frames: swelling as the whole fire does, and by gusts of its own."""
    for frame in range(1, frames + 1, 2):
        gust = 3.3 * mathutils.noise.noise((frame * 0.09 + 31.7 * course, 7.1, 0.0))
        swell = swelling * np.sin(2.0 * np.pi * frame / PUFF + 0.3 * course)
        flow.fuel_amount = max(least, fuel * (1.0 + gust + swell))
        flow.keyframe_insert('fuel_amount', frame=frame)


def pinched(image):
    """A frame drawn in about its middle towards its foot, as a flame is where it leaves a nozzle."""
    rise = np.clip(((np.arange(CELL) + 0.5) / CELL - FLAME_FOOT) / NOZZLE_REACH, 0.0, 1.0)
    width = NOZZLE + (1.0 - NOZZLE) * rise * rise * (3.0 - 2.0 * rise)
    across = np.arange(CELL) + 0.5 - 0.5 * CELL
    return np.stack([np.interp(across / share, across, row, left=0.0, right=0.0) for row, share in zip(image, width)])


def looped(cells, mixed=lambda last, first, share: last * (1.0 - share) + first * share):
    """A sheet's frames of what was simulated, its last ones mixed into those before its first."""
    for frame in range(FRAMES):
        share = np.clip((frame + 1 - (FRAMES - FLAME_MIXED)) / (FLAME_MIXED + 1), 0.0, 1.0)
        last = cells[FLAME_BEFORE + frame]
        yield mixed(last, cells[FLAME_BEFORE + frame - FRAMES], share) if share > 0.0 else last


def turbulence(strength, size):
    """The air about a fire, which tears its tongues off."""
    bpy.ops.object.effector_add(type='TURBULENCE')
    air = bpy.context.object
    air.field.strength, air.field.size, air.field.flow, air.field.seed = strength, size, 0.0, 1
    for frame in (1, FLAME_BEFORE + FRAMES):
        air.location = (0.0, 0.0, 3.0 * (frame - 1) / 24.0)
        air.keyframe_insert('location', frame=frame)


def flame_sheet(name, build, shape=lambda image: image):
    """A flame that burns on: how hot what is seen of it is, and what of it covers."""
    cells = []
    for _, flame in simulate(FLAME_BEFORE + FRAMES, build):
        heat, _ = seen(flame * flame, FLAME_HEAT)
        cover, _ = seen(flame, FLAME_COVER)
        cells.append(np.stack([heat, cover], -1))
    # What burns by its sources, whose shape shows, comes in from nothing.
    risen = np.clip((np.arange(CELL) + 0.5) / (CELL * FLAME_FOOT), 0.0, 1.0) ** 2
    masks = []
    for image in map(framed, looped(cells)):
        heat, cover = (faded(shape(image[..., part])) * risen[:, None] for part in (0, 1))
        # It gives light and takes none, so it faces no way.
        masks.append(np.stack([np.full_like(heat, 0.5), np.full_like(heat, 0.5), heat, cover], -1))
    save(name, masks)


def make_camp_fire():
    def build(settings):
        # It rises by its own heat alone, from a low bed that burns here and there by turns.
        settings.burning_rate, settings.flame_smoke, settings.flame_vorticity = 0.9, 0.5, 0.1
        settings.flame_ignition, settings.flame_max_temp = 1.0, 1.6
        settings.vorticity = 0.05
        bed = np.random.default_rng(1)
        for index in range(7):
            angle, away = 2.0 * np.pi * (index + 0.3 * bed.random()) / 7, 0.38 * (0.45 + 0.55 * bed.random())
            place = away * np.cos(angle), away * np.sin(angle), -0.86
            flow = source(place, 0.07 * (0.7 + 0.6 * bed.random()), 'FIRE', flat=0.45, fuel_amount=1.2)
            gusting(flow, FLAME_BEFORE + FRAMES, 1.2, index)
        turbulence(0.6, 0.3)

    flame_sheet('camp-fire-mask.png', build)


def make_narrow_flame():
    def build(settings):
        # One jet from the cube's foot, thrown up fast: a torch's, a burner's or a jet's.
        settings.burning_rate, settings.flame_vorticity = 0.75, 0.5
        settings.vorticity = 0.3
        source((0.0, 0.0, -0.86), 0.10, 'FIRE', fuel_amount=1.0,
               use_initial_velocity=True, velocity_coord=(0.0, 0.0, 3.0), velocity_random=0.5)

    flame_sheet('narrow-flame-mask.png', build, pinched)


def obstacle(model, place, scale):
    """A model of the test content's, in the way of what burns."""
    bpy.ops.import_scene.gltf(filepath=os.path.join(CONTENT, 'models', model))
    for thing in [each for each in bpy.context.selected_objects if each.type == 'MESH']:
        thing.location, thing.scale = place, (scale, scale, scale)
        fluid = thing.modifiers.new('fluid', 'FLUID')
        fluid.fluid_type = 'EFFECTOR'
        # It is thinner than a cell, and is felt half of one off.
        fluid.effector_settings.surface_distance = 0.5


def eased(share):
    share = np.clip(share, 0.0, 1.0)
    return share * share * (3.0 - 2.0 * share)


def resampled(grid, axis, count, begin, end):
    """A grid from one place to another along an axis, as shares of it, in so many even cells, by straight lines."""
    size = grid.shape[axis]
    at = np.clip((begin + (np.arange(count) + 0.5) / count * (end - begin)) * size - 0.5, 0.0, size - 1.0)
    cell = np.minimum(at.astype(int), size - 2)
    part = (at - cell).reshape([-1 if other == axis else 1 for other in range(grid.ndim)])
    return np.take(grid, cell, axis) * (1.0 - part) + np.take(grid, cell + 1, axis) * part


def beside_iron(flame, free):
    """A frame's heats, each evened with those beside it that fire gets to: the cells stand up the iron as steps, and would show
    on it as rows of dashes."""
    def even(grid):
        for axis in range(3):
            grid = 0.5 * grid + 0.25 * (np.roll(grid, 1, axis) + np.roll(grid, -1, axis))
        return grid
    return np.where(free > 0.0, even(flame) / np.maximum(even(free), 1.0e-6), 0.0)


def wok_volume(flame):
    """What a frame of the wok's fire keeps of its cube, by height, depth and width."""
    levels = LEVELS_A_TILE * WOK_TILES[0] * WOK_TILES[1]
    side = 0.5 * (1.0 - WOK_WIDE / WOK_CUBE)
    flame = resampled(flame, 0, levels, WOK_FROM / WOK_CUBE, WOK_TO / WOK_CUBE)
    for axis in (1, 2):
        flame = resampled(flame, axis, WOK_TEXELS, side, 1.0 - side)
    share = (np.arange(levels) + 0.5) / levels
    height = WOK_FROM + share * (WOK_TO - WOK_FROM)
    least = FRESH * (1.0 - eased((height - PORT_FOOT) / (WOK_FOOT + FRESH_OVER - PORT_FOOT)))[:, None, None]
    flame = flame * np.where(least > 0.0, eased(flame / np.maximum(least, 1.0e-6) - 0.5), 1.0)
    across = (np.arange(WOK_TEXELS) + 0.5) / WOK_TEXELS * 2.0 - 1.0
    away = np.sqrt(across[:, None] ** 2 + across[None, :] ** 2)
    return np.clip(flame * eased((1.0 - away) / WOK_MARGIN) * eased((1.0 - share) / WOK_MARGIN)[:, None, None], 0.0, 1.0)


def make_wok_fire():
    unit = 2.0 / WOK_CUBE

    def build(settings):
        settings.burning_rate, settings.flame_smoke, settings.flame_vorticity = 0.45, 0.3, 0.3
        settings.flame_ignition, settings.flame_max_temp = 1.0, 1.8
        settings.vorticity = 0.2
        obstacle('wok.glb', (0.0, 0.0, WOK_FOOT * unit - 1.0), unit)
        # No two ports alike, and all a little aslant: where two even flames meet they stand as a flat sheet.
        uneven = np.random.default_rng(1)
        for port in range(PORTS):
            angle = 2.0 * np.pi * (port + 0.5 + uneven.uniform(-0.3, 0.3)) / PORTS
            way = np.array([np.cos(angle), np.sin(angle), 0.0])
            ring = PORT_RING * uneven.uniform(0.92, 1.08) * unit
            sent = 0.6 * way + 0.5 * np.array([-way[1], way[0], 0.0]) + (0.0, 0.0, uneven.uniform(2.0, 3.0))
            flow = source(ring * way + (0.0, 0.0, PORT_FOOT * unit - 1.0), PORT * unit, 'FIRE', fuel_amount=1.0,
                          use_initial_velocity=True, velocity_coord=sent, velocity_random=0.3)
            gusting(flow, FLAME_BEFORE + FRAMES, 1.0, port, swelling=0.0, least=0.05)
        turbulence(1.0, 0.25)

    flames = [flame for _, flame in simulate(FLAME_BEFORE + FRAMES, build)]
    free = (np.max(flames, 0) > 0.0).astype(np.float32)
    volumes = [wok_volume(beside_iron(flame, free)) for flame in flames]
    # The last frames into those before the first by the hotter of the two, each going out: their mean would be cooler, and red.
    out = lambda share: np.clip(2.0 * (1.0 - share), 0.0, 1.0)
    masks = []
    for volume in looped(volumes, lambda last, first, share: np.maximum(last * out(share), first * out(1.0 - share))):
        tiles = np.moveaxis(volume.reshape(-1, LEVELS_A_TILE, WOK_TEXELS, WOK_TEXELS), 1, -1)
        rows = [np.concatenate(tiles[row * WOK_TILES[0]:(row + 1) * WOK_TILES[0]], 1) for row in reversed(range(WOK_TILES[1]))]
        masks.append(np.concatenate(rows, 0))
    save('wok-fire-mask.png', masks)


os.makedirs(OUT, exist_ok=True)
SHEETS = {'smoke': make_smoke, 'camp-fire': make_camp_fire, 'narrow-flame': make_narrow_flame, 'wok-fire': make_wok_fire}
for each in sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else SHEETS:
    SHEETS[each]()
