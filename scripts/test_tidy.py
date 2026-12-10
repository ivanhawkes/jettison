"""scripts/tidy.py's selection of units and its cache, on a project of one unit and a clang-tidy that finds nothing."""

import json
import os
import re
import subprocess
import sys

import tidy

HERE = os.path.dirname(os.path.abspath(__file__))
OWN_FILE = "source/engine/a/a.cpp"


def project(tmp_path, entries):
    """A root with a build directory whose database holds these units (files under the root, by name)."""
    root = tmp_path / "project"
    build = root / "build" / "clang-debug"
    build.mkdir(parents=True)
    (root / ".clang-tidy").write_text("Checks: '-*'\n")
    for name in entries:
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_text("int a;\n")
    (build / "compile_commands.json").write_text(json.dumps([
        {"directory": str(build), "file": str(root / name), "command": f"clang -c {root / name}", "output": "a.o"}
        for name in entries]))
    # What ninja records as the unit's includes, from a build of its own.
    (build / "build.ninja").write_text(
        "rule cc\n  command = echo 'a.o: ../../" + (entries[0] if entries else "x") + "' > a.o.d && touch a.o\n"
        "  depfile = a.o.d\n  deps = gcc\nbuild a.o: cc\n")
    subprocess.run(["ninja", "-C", str(build)], check=True, capture_output=True)
    return root


def tools(tmp_path):
    """A clang-tidy that says nothing, with a version, first on the PATH."""
    bin_dir = tmp_path / "bin"
    bin_dir.mkdir(exist_ok=True)
    (bin_dir / "clang-tidy").write_text('#!/usr/bin/env bash\n[ "$1" = --version ] && echo "fake clang-tidy 1"\nexit 0\n')
    (bin_dir / "clang-tidy").chmod(0o755)
    return {**os.environ, "PATH": f"{bin_dir}:{os.environ['PATH']}", "JETTISON_TIDY_CACHE": str(tmp_path / "cache")}


def run(root, environment, *arguments):
    return subprocess.run(
        [sys.executable, os.path.join(HERE, "tidy.py"), "--root", str(root), *arguments],
        capture_output=True, text=True, env=environment,
    )


def test_a_selection_of_nothing_is_not_clean(tmp_path):
    empty = run(project(tmp_path / "empty", []), tools(tmp_path / "empty"))
    assert empty.returncode == 1
    assert "no units selected" in empty.stderr
    elsewhere = project(tmp_path / "filtered", [OWN_FILE])
    filtered = run(elsewhere, tools(tmp_path / "filtered"), "--sources", r"nowhere/.*\.cpp$")
    assert filtered.returncode == 1 and "nowhere" in filtered.stderr


def test_a_unit_clean_before_is_skipped_and_still_clean(tmp_path):
    root = project(tmp_path, [OWN_FILE])
    environment = tools(tmp_path)
    first = run(root, environment)
    second = run(root, environment)
    assert first.returncode == 0 and "1 of 1 units checked" in first.stdout
    assert second.returncode == 0 and "0 of 1 units checked, 1 unchanged since clean" in second.stdout


def test_fixing_and_checking_select_the_same_units(tmp_path):
    root = project(tmp_path, [OWN_FILE, "source/third_party/b.cpp", "elsewhere/c.cpp"])
    database = root / "build" / "clang-debug" / "compile_commands.json"
    entries = tidy.select_units(database, root.resolve(), tidy.OWN)
    assert [os.path.relpath(entry["file"], root) for entry in entries] == [OWN_FILE]
    command = tidy.fix_command(entries, root / "build" / "clang-debug", 4)
    patterns = command[command.index("-fix") + 1:]
    # Each pattern, as run-clang-tidy matches it, takes the units selected and no other.
    for entry in json.loads(database.read_text()):
        taken = any(re.search(pattern, entry["file"]) for pattern in patterns)
        assert taken == (os.path.relpath(entry["file"], root) == OWN_FILE)
