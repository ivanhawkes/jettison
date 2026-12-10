"""The shared Unreal helpers, with a stand-in for Unreal's module: python3 -m pytest on this file."""
import os
import sys
import types

import pytest

CONTENT = '/projects/metahuman/Content/'
sys.modules['unreal'] = types.SimpleNamespace(Paths=types.SimpleNamespace(
    project_content_dir=lambda: CONTENT, convert_relative_path_to_full=lambda path: path))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jettison_unreal  # noqa: E402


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
