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
