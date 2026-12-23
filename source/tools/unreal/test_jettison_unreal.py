"""The shared Unreal helpers and the face clip's export, with a stand-in for Unreal's module: python3 -m
pytest on this file."""
import importlib.util
import json
import os
import sys
import types

import pytest

CONTENT = '/projects/metahuman/Content/'


class AnimSequence:
    def __init__(self, curves):
        self.curves = curves


ASSETS = {}
LOGGED = []
sys.modules['unreal'] = types.SimpleNamespace(
    Paths=types.SimpleNamespace(
        project_content_dir=lambda: CONTENT, convert_relative_path_to_full=lambda path: path),
    AnimSequence=AnimSequence,
    TopLevelAssetPath=lambda package, name: name,
    ARFilter=lambda **fields: fields,
    AssetRegistryHelpers=types.SimpleNamespace(get_asset_registry=lambda: types.SimpleNamespace(
        get_assets=lambda filter: [
            types.SimpleNamespace(package_name=path, asset_name=path.rsplit('/', 1)[-1])
            for path in ASSETS])),
    EditorAssetLibrary=types.SimpleNamespace(
        does_asset_exist=lambda path: path in ASSETS, load_asset=lambda path: ASSETS[path]),
    RawCurveTrackTypes=types.SimpleNamespace(RCT_FLOAT='float'),
    AnimationLibrary=types.SimpleNamespace(
        get_animation_curve_names=lambda sequence, kind: list(sequence.curves),
        get_float_keys=lambda sequence, name: sequence.curves[name]),
    log=LOGGED.append,
    log_error=LOGGED.append)
FOLDER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, FOLDER)
import jettison_unreal  # noqa: E402

# Named as a command, not a module.
SPEC = importlib.util.spec_from_file_location(
    'export_face_clip', os.path.join(FOLDER, 'export-face-clip.py'))
export_face_clip = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(export_face_clip)


class Thing:
    def __init__(self, error=None):
        self.error = error

    def get_editor_property(self, name):
        if self.error:
            raise Exception(self.error)
        return name.upper()


def test_a_property_the_class_has_is_read():
    assert jettison_unreal.optional_property(Thing(), 'parent') == 'PARENT'


def test_a_property_the_class_lacks_is_the_default():
    missing = Thing("Failed to find property 'parent' for attribute 'parent' on 'Material'")
    assert jettison_unreal.optional_property(missing, 'parent', 'none') == 'none'


def test_any_other_error_is_raised():
    with pytest.raises(Exception, match='sparse data'):
        jettison_unreal.optional_property(Thing("Failed to get sparse data for 'Material'"), 'parent')


@pytest.mark.parametrize('argument, expected', [
    ('/Game/MetaHumans/betty/', '/Game/MetaHumans/betty'),
    ('"/Game/Faces/Bake.Bake"', '/Game/Faces/Bake'),
    ("/Script/Engine.AnimSequence'/Game/Faces/Bake.Bake'", '/Game/Faces/Bake'),
    ('Content/MetaHumans/betty', '/Game/MetaHumans/betty'),
    ('/projects/metahuman/Content/MetaHumans/betty', '/Game/MetaHumans/betty'),
    ('/elsewhere/betty', None),
    ('betty', 'betty'),
    ('MetaHumans/betty', 'MetaHumans/betty'),
])
def test_game_path(argument, expected):
    assert jettison_unreal.game_path(argument) == expected


@pytest.fixture
def assets():
    ASSETS.clear()
    LOGGED.clear()
    return ASSETS


def test_a_sequence_is_found_by_its_path_or_its_name_alone(assets):
    assets['/Game/Lines/AS_hail'] = AnimSequence({})
    for argument in ('/Game/Lines/AS_hail', 'as_hail'):
        assert jettison_unreal.find_sequence(argument, 'test') == (
            '/Game/Lines/AS_hail', assets['/Game/Lines/AS_hail'])
    assert jettison_unreal.find_sequence('/Game/Other/AS_hail', 'test') is None
    assert 'Animation Sequences named AS_hail: /Game/Lines/AS_hail' in LOGGED[-1]
    assets['/Game/Lines/hail'] = object()
    assert jettison_unreal.find_sequence('/Game/Lines/hail', 'test') is None
    assert 'not an Animation Sequence' in LOGGED[-1]


def test_keys_on_a_straight_line_are_left_out_and_the_rest_are_within_the_tolerance():
    times = [frame / 30 for frame in range(61)]
    ramp = [min(time, 1.0) for time in times]
    assert export_face_clip.reduced(times, ramp) == [0, 30, 60]
    assert export_face_clip.reduced([0.5], [1.0]) == [0]

    # A slow curve no neighbour's line is far from still keeps its shape.
    curve = [time * time / 4 for time in times]
    kept = export_face_clip.reduced(times, curve)
    assert len(kept) < len(times) / 2
    for first, last in zip(kept, kept[1:]):
        for index in range(first, last + 1):
            along = (times[index] - times[first]) / (times[last] - times[first])
            line = curve[first] + (curve[last] - curve[first]) * along
            assert abs(line - curve[index]) <= export_face_clip.TOLERANCE


def test_a_face_clip_holds_the_controls_that_leave_rest_by_their_dna_names(assets, tmp_path):
    assets['/Game/Lines/AS_hail'] = AnimSequence({
        'CTRL_expressions_mouthFunnelUL': ([0.0, 0.1, 0.2], [0.0, 0.5, 0.0]),
        'CTRL_expressions_jawOpen': ([0.0, 0.1, 0.2], [0.0, 0.25, 0.5]),
        'CTRL_expressions_browDownL': ([0.0, 0.1, 0.2], [0.0, 0.0005, 0.0]),
        'head_wm1_normal_head_wm1_jawOpen': ([0.0], [1.0])})
    out = tmp_path / 'betty.clips' / 'hail.yaml'
    assert export_face_clip.main(['export-face-clip.py', 'AS_hail', str(out)]) == 0
    assert json.loads(out.read_text()) == {'clips': [{'name': 'hail', 'tracks': [
        {'control': 'CTRL_expressions.jawOpen', 'times': [0.0, 0.2], 'values': [0.0, 0.5]},
        {'control': 'CTRL_expressions.mouthFunnelUL', 'times': [0.0, 0.1, 0.2],
         'values': [0.0, 0.5, 0.0]}]}]}


def test_a_sequence_whose_controls_stay_at_rest_writes_nothing(assets, tmp_path):
    assets['/Game/Lines/AS_hail'] = AnimSequence({'CTRL_expressions_jawOpen': ([0.0], [0.0])})
    out = tmp_path / 'hail.yaml'
    assert export_face_clip.main(['export-face-clip.py', 'AS_hail', str(out)]) == 1
    assert not out.exists()
