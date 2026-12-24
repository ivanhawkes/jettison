"""scripts/lib/gate.sh's key and scripts/ci.sh's early checks, on repositories of their own."""

import os
import shutil
import stat
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
GATE = os.path.join(HERE, "lib", "gate.sh")


def git(root, *arguments):
    subprocess.run(["git", "-C", str(root), *arguments], check=True, capture_output=True)


def repository(tmp_path):
    root = tmp_path / "repo"
    root.mkdir()
    git(root, "init", "-q")
    (root / "input.txt").write_text("old\n")
    git(root, "add", "input.txt")
    return root


def key(root, environment=None):
    return subprocess.run(
        ["bash", "-c", f"source {GATE}; gate_key options"], cwd=root, capture_output=True, text=True,
        env=environment,
    )


def test_the_key_follows_the_working_tree(tmp_path):
    root = repository(tmp_path)
    before = key(root)
    (root / "input.txt").write_text("new\n")
    after = key(root)
    assert before.returncode == 0 and after.returncode == 0
    assert before.stdout != after.stdout


def test_the_key_sees_an_edit_in_the_second_the_file_was_staged(tmp_path):
    # Git tells it by the index being no newer than the file, which the scratch copy has to keep. The
    # same length and time as the file staged, and a change time not looked at, as within one second.
    root = repository(tmp_path)
    git(root, "config", "core.trustctime", "false")
    staged = (1_000_000_000, 1_000_000_000)
    os.utime(root / "input.txt", staged)
    git(root, "add", "input.txt")
    os.utime(root / ".git" / "index", staged)
    before = key(root)
    (root / "input.txt").write_text("new\n")
    os.utime(root / "input.txt", staged)
    after = key(root)
    assert before.returncode == 0 and after.returncode == 0
    assert before.stdout != after.stdout


def test_a_git_that_cannot_stage_gives_no_key(tmp_path):
    root = repository(tmp_path)
    (root / "input.txt").write_text("new\n")
    # git, but for add: the scratch index could not be updated, so the old tree would be hashed.
    wrapper = tmp_path / "bin"
    wrapper.mkdir()
    real = shutil.which("git")
    (wrapper / "git").write_text(
        f'#!/usr/bin/env bash\n[ "$1" = add ] && {{ echo "simulated failure" >&2; exit 1; }}\nexec {real} "$@"\n')
    (wrapper / "git").chmod((wrapper / "git").stat().st_mode | stat.S_IXUSR)
    failed = key(root, {**os.environ, "PATH": f"{wrapper}:{os.environ['PATH']}"})
    assert failed.returncode != 0
    assert failed.stdout == ""
    assert "could not fingerprint" in failed.stderr


def test_an_early_check_that_fails_replaces_the_log_of_a_pass(tmp_path):
    # ci.sh as it is, with a lychee that finds a broken link, in a repository of its own.
    root = tmp_path / "ci"
    (root / "scripts" / "lib").mkdir(parents=True)
    for name in ("ci.sh", "kanban.py"):
        shutil.copy(os.path.join(HERE, name), root / "scripts")
    for name in ("asan.sh", "gate.sh", "gpus.sh", "headless.sh"):
        shutil.copy(os.path.join(HERE, "lib", name), root / "scripts" / "lib")
    (root / "bin").mkdir()
    (root / "bin" / "lychee").write_text('#!/usr/bin/env bash\n[ "$1" = --version ] && echo "lychee 0" && exit 0\n'
                                         'echo "broken link in a.md"; exit 2\n')
    (root / "bin" / "lychee").chmod(0o755)
    (root / "a.md").write_text("[x](missing.md)\n")
    git(root, "init", "-q")
    git(root, "add", "a.md")
    log = root / "build" / "gate.log"
    log.parent.mkdir()
    log.write_text("gate passed\n")
    result = subprocess.run(
        [str(root / "scripts" / "ci.sh"), "--log", "build/gate.log"], cwd=root, capture_output=True, text=True,
        env={**os.environ, "JETTISON_HEAVY_HELD": "1", "PATH": f"{root / 'bin'}:{os.environ['PATH']}"},
    )
    text = log.read_text()
    assert result.returncode != 0
    assert "gate passed" not in text
    assert "broken link in a.md" in text and "gate FAILED" in text
