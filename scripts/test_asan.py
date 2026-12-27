"""scripts/lib/asan.sh: the sanitised suites' title, targets and pattern, made from one list."""

import glob
import os
import re
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, "..", "source")


def asan(function):
    return subprocess.run(["bash", "-c", f"set -euo pipefail; source {HERE}/lib/asan.sh; {function}; "],
                          capture_output=True, text=True, check=True).stdout


def suites():
    return asan('printf "%s\\n" "${asan_suites[@]}"').split()


def test_title_targets_and_pattern_name_the_same_suites():
    names = suites()
    pattern = asan("asan_pattern").strip()
    assert re.fullmatch(r"\^\((.*)\)\(\\\.\[a-z_\]\+\)\?\$", pattern).group(1).split("|") == names
    for name, runs in (("render", True), ("render.glossy_lights", True), ("script_read_kept", False)):
        assert bool(re.search(pattern, name)) == runs, name
    title = asan("asan_title").strip()
    assert title == f"unit tests: clang-asan ({', '.join(names[:-1])} and {names[-1]})"
    targets = asan("asan_build_targets").split()
    for name in names:
        built = "jettison_collision_bake_tests" if name == "bake_collision" else f"jettison_{name}_tests"
        assert built in targets, name
    assert len(set(targets)) == len(targets)


def test_each_suite_is_one_ctest_registers():
    registered = ""
    for path in glob.glob(f"{SOURCE}/**/CMakeLists.txt", recursive=True):
        with open(path, encoding="utf-8") as f:
            registered += f.read()
    for name in suites():
        assert re.search(rf"jettison_add_module\({name}\b|add_test\(NAME {name}\b", registered), name
