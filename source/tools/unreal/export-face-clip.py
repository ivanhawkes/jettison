# Writes the face controls of an Animation Sequence as a clip of a MetaHuman's, its lip sync for a line of
# dialogue (docs/characters.md, "Lip sync"): each raw control's curve (CTRL_expressions_jawOpen in
# Unreal, CTRL_expressions.jawOpen in her DNA), as jettison_cook takes a clip file. Written for Unreal
# Engine 5.8. Run it in Unreal's Output Log with the console set to Cmd (with it set to Python, leave out
# the leading py):
#
#   py "<checkout>/source/tools/unreal/export-face-clip.py" /Game/<path>/<sequence> <name>.clips/<line>.yaml
#
# <name>.clips is the folder beside <name>.metahuman.yaml in the cook's source tree, made if it is not
# there; <line> is the name of the line's sound file without its extension, and the clip's. The sequence
# may be given as its path, as the Content Browser's Copy Reference gives it, or by its name alone.
#
# A control that stays at rest is left out, and so is a key a straight line between those kept gives,
# as an exported sequence keys every control on every frame.
import json
import os
import sys

import unreal

# The helpers the Unreal scripts share, beside this one.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jettison_unreal import find_sequence, float_curves  # noqa: E402

UNREAL_PREFIX = 'CTRL_expressions_'
DNA_PREFIX = 'CTRL_expressions.'
# How far a control, which runs from 0 to 1, may be from the sequence's: a thousandth of the jaw's whole
# opening is under a tenth of a millimetre at the chin.
TOLERANCE = 1e-3
# Decimals of a second and of a control written: a hundredth of a millisecond, and a hundredth of the
# tolerance.
DECIMALS = 5


def reduced(times, values):
    """The indices of the keys to keep, so that a straight line between them is within the tolerance of
    each one left out: the ends, and between any two kept the key furthest from their line, while it is
    past the tolerance."""
    kept = {0, len(times) - 1}
    spans = [(0, len(times) - 1)]
    while spans:
        first, last = spans.pop()
        furthest, distance = None, TOLERANCE
        for index in range(first + 1, last):
            along = (times[index] - times[first]) / (times[last] - times[first])
            off = abs(values[first] + (values[last] - values[first]) * along - values[index])
            if off > distance:
                furthest, distance = index, off
        if furthest is not None:
            kept.add(furthest)
            spans += [(first, furthest), (furthest, last)]
    return sorted(kept)


def tracks(curves):
    """A clip's tracks from a sequence's float curves by name: its controls that leave rest."""
    found = []
    for name, (times, values) in sorted(curves.items()):
        if not name.startswith(UNREAL_PREFIX) or all(abs(value) <= TOLERANCE for value in values):
            continue
        keys = reduced(times, values)
        found.append({'control': DNA_PREFIX + name[len(UNREAL_PREFIX):],
                      'times': [round(times[key], DECIMALS) for key in keys],
                      'values': [round(values[key], DECIMALS) for key in keys]})
    return found


def main(argv):
    if len(argv) != 3 or not argv[2].endswith('.yaml'):
        unreal.log_error('usage: export-face-clip.py <sequence asset path> <name>.clips/<line>.yaml')
        return 2
    out = os.path.abspath(os.path.expanduser(argv[2]))
    found = find_sequence(argv[1], 'export-face-clip')
    if found is None:
        return 1
    asset, sequence = found
    clip = {'name': os.path.basename(out)[:-len('.yaml')], 'tracks': tracks(float_curves(sequence))}
    if not clip['tracks']:
        unreal.log_error(f'export-face-clip: no {UNREAL_PREFIX}* curve of {asset} leaves rest: nothing '
                         'is written')
        return 1
    os.makedirs(os.path.dirname(out), exist_ok=True)

    # JSON, a track a line, which the cook reads as the YAML it also is.
    lines = ',\n'.join(json.dumps(track) for track in clip['tracks'])
    with open(out, 'w', encoding='utf-8', newline='\n') as file:
        file.write(f'{{"clips": [{{"name": {json.dumps(clip["name"])}, "tracks": [\n{lines}\n]}}]}}\n')
    keys = sum(len(track['times']) for track in clip['tracks'])
    unreal.log(f'export-face-clip: {clip["name"]}, {len(clip["tracks"])} controls and {keys} keys, '
               f'from {asset}; written to {out}')
    return 0


if __name__ == '__main__':
    # Unreal's py command does not exit; the status is logged above.
    main(sys.argv)
