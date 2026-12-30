"""scripts/driver-probe.sh, which may hang a card, tries only the one it may and once a driver: with a suite
and an nvidia-smi of the test's own."""

import os
import shutil
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
MONITOR = "NVIDIA GeForce RTX 5060 Ti, Enabled, 1.2"


def script(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f"#!/usr/bin/env bash\n{text}\n", encoding="utf-8")
    path.chmod(0o755)


def probe(root, cards, status=0):
    """A run of it, its exit and how many times the suite has been run."""
    (root / "scripts").mkdir(exist_ok=True)
    shutil.copy(os.path.join(HERE, "driver-probe.sh"), root / "scripts")
    script(root / "bin" / "nvidia-smi", "cat <<'E'\n" + "\n".join(cards) + "\nE")
    script(root / "build/clang-debug/source/engine/render/jettison_render_tests",
           f'echo "$JETTISON_PROBE_GPU" >>"{root}/runs"; exit {status}')
    run = subprocess.run([root / "scripts/driver-probe.sh"], capture_output=True, text=True,
                         env={**os.environ, "PATH": f"{root / 'bin'}:{os.environ['PATH']}"})
    runs = root / "runs"
    return run.returncode, runs.read_text(encoding="utf-8").split() if runs.exists() else []


def test_a_card_with_a_monitor_is_never_tried(tmp_path):
    assert probe(tmp_path, [MONITOR]) == (2, [])
    assert probe(tmp_path, [MONITOR, "NVIDIA GeForce RTX 5070 Ti, Enabled, 1.2"]) == (2, [])
    assert probe(tmp_path, [MONITOR, "NVIDIA GeForce RTX 5070 Ti, [N/A], 1.2"]) == (2, [])


def test_each_driver_is_tried_once_whatever_came_of_it(tmp_path):
    cards = [MONITOR, "NVIDIA GeForce RTX 5070 Ti, Disabled, {}"]
    first = [card.format("1.2") for card in cards]
    assert probe(tmp_path, first, status=3) == (3, ["5070"])
    assert probe(tmp_path, first) == (2, ["5070"])
    assert probe(tmp_path, [card.format("1.3") for card in cards]) == (0, ["5070", "5070"])


MODULES = os.path.join(HERE, "..", "source/test/driver-probe")
FREE = [MONITOR, "NVIDIA GeForce RTX 5070 Ti, Disabled, 1.2"]
FILLED = "echo the probes: 9 in 1 volumes, filled over 48 frames"


def fill(root, what, lab, cards=None):
    """A run of the probes' part, with what the lab does: its exit, what it said, and the lab's runs."""
    (root / "scripts").mkdir(exist_ok=True)
    shutil.copy(os.path.join(HERE, "driver-probe.sh"), root / "scripts")
    kept = root / "source/test/driver-probe"
    if not kept.exists():
        shutil.copytree(MODULES, kept)
    script(root / "bin" / "nvidia-smi", "cat <<'E'\n" + "\n".join(cards or FREE) + "\nE")
    release = root / "build/clang-release"
    (release / "assets/shaders").mkdir(parents=True, exist_ok=True)
    script(release / "source/samples/sound-lab/sound-lab",
           f'while [ "$1" != --assets ]; do shift; done\n'
           f'cmp -s "$2/shaders/probe_fill.comp.spv" "{kept}/probe_fill.comp.spv" && echo "$3" >>"{root}/labs"\n{lab}')
    run = subprocess.run([root / "scripts/driver-probe.sh", what], capture_output=True, text=True, timeout=60,
                         env={**os.environ, "PATH": f"{root / 'bin'}:{os.environ['PATH']}"})
    labs = root / "labs"
    return run.returncode, run.stdout, labs.read_text(encoding="utf-8").split() if labs.exists() else []


def test_the_one_step_is_tried_by_the_kept_modules_and_once_a_driver(tmp_path):
    status, said, labs = fill(tmp_path, "one-step", FILLED)
    assert (status, labs) == (0, ["--one-step-probes"] * 6)
    assert "ended 6 times of 6, at a load of" in said
    assert fill(tmp_path, "one-step", FILLED)[0] == 2


def test_a_lost_device_ends_it(tmp_path):
    status, said, labs = fill(tmp_path, "one-step", "echo the graphics device was lost; exit 134")
    assert (status, len(labs)) == (1, 1)
    assert "HUNG in run 1" in said


def test_a_run_that_filled_no_probes_is_no_answer_and_may_be_tried_again(tmp_path):
    for lab in ("exit 0", "exit 7"):
        status, said, labs = fill(tmp_path, "one-step", lab)
        assert status == 2
        assert "not tried" in said
    assert fill(tmp_path, "one-step", FILLED)[0] == 0


def test_the_two_steps_are_tried_as_often_as_asked(tmp_path):
    for runs in (6, 12):
        status, said, labs = fill(tmp_path, "two-steps", FILLED)
        assert (status, labs) == (0, ["--run"] * runs)


def test_the_probes_are_not_tried_on_a_monitors_card_or_by_other_modules(tmp_path):
    assert fill(tmp_path, "one-step", FILLED, [MONITOR])[::2] == (2, [])
    assert fill(tmp_path, "two-steps", FILLED, [MONITOR, "NVIDIA GeForce RTX 5070 Ti, Enabled, 1.2"])[::2] == (2, [])
    (tmp_path / "source/test/driver-probe/probe_ask.comp.spv").write_text("another", encoding="utf-8")
    assert fill(tmp_path, "two-steps", FILLED)[::2] == (2, [])
