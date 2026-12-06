# Renders a MetaHuman in Unreal as scripts/metahuman-check.sh renders it in Jettison, for comparing the
# two (docs/metahuman-shading.md, "Comparing with Unreal"): the same camera and the same directional light,
# placed from her eyes, on black, at a fixed exposure that maps a pixel's value as ours does, with
# Unreal's global illumination, reflections, bloom, local exposure and tone curve off, her hair drawn as
# cards and then as strands. Written for Unreal Engine 5.8. Run it in Unreal's Output Log with the console
# set to Cmd:
#
#   py "G:/projects/metahuman/capture-comparison.py" betty
#   py "G:/projects/metahuman/capture-comparison.py" betty "G:/projects/characters"
#
# The first argument is the character, whose Blueprint is /Game/MetaHumans/<name>/BP_<name>; the second
# the root of the characters project, G:/projects/characters by default. The frames go to
# <root>/<name>/Reference/compare/unreal-<view>-<hair>.png: key and back, cards and strands, 1920 x 1080.
#
# It works in a level of its own, /Game/JettisonCompare/L_JettisonCompare, made the first time and saved
# empty (delete the folder to be rid of it), and refuses to start while an open map has unsaved changes,
# since it opens that level in their place. Its camera and light are spawned there and not saved.
import math
import os
import sys

import unreal

DEFAULT_ROOT = 'G:/projects/characters'
LEVEL = '/Game/JettisonCompare/L_JettisonCompare'
WIDTH, HEIGHT = 1920, 1080

# The views, as metahuman-check.sh's compare-key and compare-back give them: in metres from the midpoint
# of her eyes along her right, up and forward; the camera looking straight back at her, level, its
# vertical field of view in degrees; the light's direction towards it (right, forward) and its
# illuminance in lux, which is our sun's intensity.
CAMERA_OFFSET = (0.05, -0.02, 0.72)
VERTICAL_FOV = 21.62
LIGHT_LUX = 8.6
VIEWS = {'key': (1.0, 1.0), 'back': (0.0, -1.0)}

# Seconds a screenshot waits for streaming and the temporal accumulation to settle.
SETTLE_SECONDS = 2.0


def fail(message):
    unreal.log_error('capture-comparison: ' + message)
    raise SystemExit(1)


def normalised(v):
    length = math.sqrt(sum(c * c for c in v))
    return tuple(c / length for c in v)


def vector(v):
    return unreal.Vector(v[0], v[1], v[2])


def triple(v):
    return (v.x, v.y, v.z)


def eyes_and_head(actor):
    # The face's eye joints and its head joint, in centimetres in the world.
    for component in actor.get_components_by_class(unreal.SkeletalMeshComponent):
        if component.does_socket_exist('FACIAL_L_Eye') and component.does_socket_exist('FACIAL_R_Eye'):
            left = triple(component.get_socket_location('FACIAL_L_Eye'))
            right = triple(component.get_socket_location('FACIAL_R_Eye'))
            head = triple(component.get_socket_location('head')) if component.does_socket_exist('head') else None
            return left, right, head
    fail('no skeletal mesh of the Blueprint has the joints FACIAL_L_Eye and FACIAL_R_Eye')


def frame(actor):
    # Her right, up and forward, and the midpoint of her eyes: right from her left eye to her right,
    # level; forward across it, on the side of the head the eyes are on, so no axis convention is assumed.
    left, right_eye, head = eyes_and_head(actor)
    middle = tuple((a + b) / 2 for a, b in zip(left, right_eye))
    right = normalised((right_eye[0] - left[0], right_eye[1] - left[1], 0.0))
    up = (0.0, 0.0, 1.0)
    forward = (-right[1], right[0], 0.0)
    behind = head if head is not None else triple(actor.get_actor_location())
    if sum((m - h) * f for m, h, f in zip(middle, behind, forward)) < 0.0:
        forward = tuple(-c for c in forward)
    return middle, right, up, forward


def along(middle, axes, metres):
    return tuple(m + 100.0 * sum(a[i] * x for a, x in zip(axes, metres)) for i, m in enumerate(middle))


def exposure_bias():
    # Manual exposure, the physical camera off, divides by the white point, which the extended luminance
    # range makes 0.78 over the lens attenuation: the bias that cancels it leaves a pixel its value, as
    # Jettison's exposure of 1 does.
    extended = unreal.SystemLibrary.get_console_variable_int_value(
        'r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange')
    attenuation = unreal.SystemLibrary.get_console_variable_float_value('r.EyeAdaptation.LensAttenuation')
    return math.log2(0.78 / max(attenuation, 0.01)) if extended else 0.0


def post_process():
    settings = unreal.PostProcessSettings()
    values = {
        'auto_exposure_method': unreal.AutoExposureMethod.AEM_MANUAL,
        'auto_exposure_apply_physical_camera_exposure': False,
        'auto_exposure_bias': exposure_bias(),
        'tone_curve_amount': 0.0,
        'blue_correction': 0.0,
        'expand_gamut': 0.0,
        'bloom_intensity': 0.0,
        'vignette_intensity': 0.0,
        'film_grain_intensity': 0.0,
        'lens_flare_intensity': 0.0,
        'motion_blur_amount': 0.0,
        'local_exposure_highlight_contrast_scale': 1.0,
        'local_exposure_shadow_contrast_scale': 1.0,
        'dynamic_global_illumination_method': unreal.DynamicGlobalIlluminationMethod.NONE,
        'reflection_method': unreal.ReflectionMethod.NONE,
    }
    for name, value in values.items():
        settings.set_editor_property('override_' + name, True)
        settings.set_editor_property(name, value)
    return settings


def main(arguments):
    if not arguments:
        fail('give the character, as: py capture-comparison.py betty [characters root]')
    name = arguments[0]
    root = arguments[1] if len(arguments) > 1 else DEFAULT_ROOT
    out = os.path.join(root, name, 'Reference', 'compare')
    blueprint = '/Game/MetaHumans/{0}/BP_{0}'.format(name)
    if not unreal.EditorAssetLibrary.does_asset_exist(blueprint):
        fail('there is no ' + blueprint)
    if unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages():
        fail('an open map has unsaved changes: save or discard them first')

    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    opened = levels.load_level(LEVEL) if unreal.EditorAssetLibrary.does_asset_exist(LEVEL) else levels.new_level(LEVEL)
    if not opened:
        fail('could not open ' + LEVEL)

    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    character = actors.spawn_actor_from_class(
        unreal.EditorAssetLibrary.load_blueprint_class(blueprint), unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    middle, right, up, forward = frame(character)

    camera = actors.spawn_actor_from_class(
        unreal.CameraActor, vector(along(middle, (right, up, forward), CAMERA_OFFSET)),
        unreal.MathLibrary.make_rot_from_x(vector(tuple(-c for c in forward))))
    lens = camera.camera_component
    aspect = WIDTH / HEIGHT
    lens.set_editor_property('aspect_ratio', aspect)
    lens.set_editor_property('constrain_aspect_ratio', True)
    lens.set_editor_property(
        'field_of_view', math.degrees(2.0 * math.atan(math.tan(math.radians(VERTICAL_FOV) / 2.0) * aspect)))
    lens.set_editor_property('post_process_settings', post_process())
    lens.set_editor_property('post_process_blend_weight', 1.0)

    light = actors.spawn_actor_from_class(unreal.DirectionalLight, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    light.light_component.set_intensity(LIGHT_LUX)
    light.light_component.set_light_color(unreal.LinearColor(1.0, 1.0, 1.0, 1.0))

    os.makedirs(out, exist_ok=True)
    shots = [(view, hair) for hair in ('cards', 'strands') for view in VIEWS]
    state = {'task': None, 'next': 0}

    def finish():
        unreal.SystemLibrary.execute_console_command(None, 'r.HairStrands.UseCardsInsteadOfStrands 0')
        for actor in (camera, light, character):
            actors.destroy_actor(actor)
        unreal.log('capture-comparison: wrote {} frames to {}'.format(len(shots), out))

    def tick(_):
        task = state['task']
        if task is not None and not task.is_task_done():
            return
        if state['next'] == len(shots):
            unreal.unregister_slate_post_tick_callback(state['handle'])
            finish()
            return
        view, hair = shots[state['next']]
        state['next'] += 1
        towards = normalised(tuple(VIEWS[view][0] * r + VIEWS[view][1] * f for r, f in zip(right, forward)))
        light.set_actor_rotation(unreal.MathLibrary.make_rot_from_x(vector(tuple(-c for c in towards))), False)
        unreal.SystemLibrary.execute_console_command(
            None, 'r.HairStrands.UseCardsInsteadOfStrands {}'.format(1 if hair == 'cards' else 0))
        path = os.path.join(out, 'unreal-{}-{}.png'.format(view, hair))
        state['task'] = unreal.AutomationLibrary.take_high_res_screenshot(
            WIDTH, HEIGHT, path, camera, delay=SETTLE_SECONDS)
        unreal.log('capture-comparison: ' + path)

    state['handle'] = unreal.register_slate_post_tick_callback(tick)


main(sys.argv[1:])
