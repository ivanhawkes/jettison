"""scripts/lib/gate.sh's key and base, scripts/lib/gpus.sh's order and scripts/ci.sh's early checks, on
repositories of their own."""

import os
import shutil
import stat
import subprocess

import pytest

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


def test_another_driver_has_everything_tried_again_and_says_why(tmp_path):
    root = repository(tmp_path)
    (root / ".gitignore").write_text("build/\n")
    manifest = tmp_path / "lvp_icd.json"
    environment = {**os.environ, "JETTISON_LAVAPIPE_ICD": str(manifest)}

    def run(command):
        return subprocess.run(["bash", "-c", f"source {GATE}; {command}"], cwd=root, capture_output=True, text=True,
                              env=environment)

    def driver(version):
        manifest.write_text(f'{{\n "ICD": {{\n  "api_version": "1.4.0",\n  "library_path": "/mesa-{version}/lvp.so"\n }}\n}}\n')

    driver("26.2.5")
    none = run("gate_base options")
    assert none.returncode == 1 and "no gate has passed" in none.stdout
    assert "gate passed" in run('gate_record_passed "$(gate_key options)" options').stdout
    before = key(root, environment)
    same = run("gate_base options")
    assert same.returncode == 0
    assert same.stdout == run("gate_tree").stdout

    driver("26.3.2")
    assert key(root, environment).stdout != before.stdout
    other = run("gate_base options")
    assert other.returncode == 1
    assert "/mesa-26.2.5/lvp.so" in other.stdout and "now" in other.stdout and "/mesa-26.3.2/lvp.so" in other.stdout


def test_the_card_with_the_monitor_is_tried_last(tmp_path):
    (tmp_path / "uname").write_text("#!/usr/bin/env bash\necho lythir\n")
    (tmp_path / "nvidia-smi").write_text(
        "#!/usr/bin/env bash\n"
        "echo 'RTX 5060 Ti, 16000, 1000, Enabled'; echo 'RTX 5070 Ti, 16000, 15000, Disabled'\n"
        "echo 'RTX 5090, 32000, 1000, Disabled'\n")
    for name in ("uname", "nvidia-smi"):
        (tmp_path / name).chmod(0o755)
    found = subprocess.run(["bash", "-c", f"source {os.path.join(HERE, 'lib', 'gpus.sh')}; usable_gpus"],
                           capture_output=True, text=True, env={**os.environ, "PATH": f"{tmp_path}:{os.environ['PATH']}"})
    assert found.stdout.splitlines() == ["RTX 5070 Ti", "RTX 5060 Ti"]


@pytest.mark.skipif(not os.path.exists("/dev/dri"), reason="without a GPU the gate draws by lavapipe alone")
def test_the_views_are_tried_on_the_cards_that_have_cause_and_owed_while_only_the_monitors_is_free(tmp_path):
    # ci.sh as it is, in a repository of its own, what it builds and draws with standing in.
    root = tmp_path / "ci"
    scripts = root / "scripts"
    (scripts / "lib").mkdir(parents=True)
    for name in ("ci.sh", "affected.py"):
        shutil.copy(os.path.join(HERE, name), scripts)
    for name in ("asan.sh", "gate.sh", "gpus.sh", "headless.sh"):
        shutil.copy(os.path.join(HERE, "lib", name), scripts / "lib")
    (scripts / "kanban.py").write_text("")
    (root / "source" / "tools" / "unreal").mkdir(parents=True)
    for tests in (scripts / "test_nothing.py", root / "source" / "tools" / "unreal" / "test_jettison_unreal.py"):
        tests.write_text("def test_nothing():\n    pass\n")
    drawn = tmp_path / "drawn"
    busy = tmp_path / "busy"
    broken = tmp_path / "broken"
    stands_in = {
        scripts / "format-check.sh": "", scripts / "smoke-test.sh": "", root / "bin" / "ctest": "",
        root / "bin" / "lychee": "", root / "bin" / "cmake": "echo cmake 0",
        root / "bin" / "uname": "echo lythir",
        # Quick to say their versions, which every run asks more than once.
        **{root / "bin" / tool: "echo version 0" for tool in ("clang", "clang-format", "clang-tidy")},
        scripts / "capture.sh": f'[[ "$*" != *--gpu* ]] || echo "${{*: -1}}" >>{drawn}\n'
                                f'! grep -qse "$(printf %s "$*" | grep -oE -- "--gpu|--beside-card")" {broken}',
        root / "bin" / "nvidia-smi": f"echo 'RTX 5060 Ti, 16, 16, Enabled'; [ -e {busy} ] || echo 'RTX 5070 Ti, 16, 16, Disabled'",
    }
    (root / "bin").mkdir()
    for path, does in stands_in.items():
        path.write_text(f"#!/usr/bin/env bash\n{does}\n")
        path.chmod(0o755)
    (root / "assets" / "shaders").mkdir(parents=True)
    shader = root / "assets" / "shaders" / "a.comp"
    shader.write_text("1\n")
    (root / "a.md").write_text("words\n")
    (root / ".gitignore").write_text("build/\n__pycache__/\n")
    git(root, "init", "-q")
    git(root, "add", ".")
    manifest = tmp_path / "lvp_icd.json"

    def gate(*changes, options=("--full",)):
        for path, text in changes:
            path.write_text(text)
        drawn.write_text("")
        result = subprocess.run(
            [str(scripts / "ci.sh"), *options], cwd=root, capture_output=True, text=True,
            env={**os.environ, "JETTISON_HEAVY_HELD": "1", "JETTISON_LAVAPIPE_ICD": str(manifest),
                 "PATH": f"{root / 'bin'}:{os.environ['PATH']}"})
        return result

    def cards(*changes, options=("--full",)):
        result = gate(*changes, options=options)
        assert result.returncode == 0, result.stdout + result.stderr
        assert ("NOT TRIED" in result.stdout) == busy.exists()
        return drawn.read_text().splitlines()

    both = ["RTX 5070 Ti", "RTX 5060 Ti"]
    assert cards((manifest, '{"library_path": "/mesa-1/lvp.so"}\n')) == both
    assert cards((root / "b.txt", "a file\n")) == []
    assert cards((shader, "2\n")) == both[:1]
    normal = gate((root / "devenv.lock", "another compiler\n"), options=())
    assert normal.returncode == 0 and drawn.read_text() == "", normal.stdout + normal.stderr
    assert "NOT TRIED" in normal.stdout and "off unless --full" in normal.stdout
    assert cards() == both[:1], "what a gate without --full owed, on the same inputs"

    busy.write_text("")
    assert cards((manifest, '{"library_path": "/mesa-2/lvp.so"}\n')) == []
    assert cards((root / "a.md", "other words\n"), options=()) == []
    busy.unlink()
    assert cards() == both, "the same inputs, with the card free"
    assert cards(options=()) == [], "nothing owed, and the same inputs"

    for run, passed in (("--gpu", "lavapipe passed"), ("--beside-card", "RTX 5070 Ti passed")):
        broken.write_text(run)
        failed = gate((shader, run))
        assert failed.returncode != 0 and "gate FAILED" in failed.stdout
        assert passed in failed.stdout and ("lavapipe FAILED" in failed.stdout) == (run == "--beside-card")
        assert ("RTX 5070 Ti FAILED" in failed.stdout) == (run == "--gpu")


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
