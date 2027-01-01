"""scripts/lib/gate.sh's key and base, scripts/lib/gpus.sh's order and scripts/ci.sh's early checks, on
repositories of their own."""

import os
import shutil
import stat
import subprocess
import sys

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
        # Begun anew: what a run that failed left is taken up by the target graph, and this cmake gives none.
        failed = gate((shader, run), options=("--full", "--force"))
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


PARTS = {
    "CMakeLists.txt": "cmake_minimum_required(VERSION 3.28)\nproject(small NONE)\nenable_testing()\n"
                      "foreach(part one two test)\n\tadd_subdirectory(source/${part})\nendforeach()\n",
    **{f"source/{part}/CMakeLists.txt":
       f"add_custom_target({part} ALL COMMAND sh ${{CMAKE_CURRENT_SOURCE_DIR}}/../build.sh {part} SOURCES part.txt)\n"
       f"add_test(NAME {part} COMMAND sh ${{CMAKE_CURRENT_SOURCE_DIR}}/../test.sh {part})\n"
       f'set_tests_properties({part} PROPERTIES LABELS "fingerprint;smoke")\n' for part in ("one", "two")},
    "source/one/part.txt": "1\n", "source/two/part.txt": "1\n", "source/test/part.txt": "1\n",
    "source/test/CMakeLists.txt": "add_custom_target(render_test ALL SOURCES part.txt)\n",
    "source/test/frames/views.txt": "".join(f"v{index} --scene v{index}\n" for index in range(6)),
    "CMakePresets.json": '{"version": 3, "configurePresets": [' + ", ".join(
        f'{{"name": "{name}", "generator": "Ninja", "binaryDir": "${{sourceDir}}/build/{name}"}}'
        for name in ("clang-debug", "clang-release", "clang-cpu")) + '], "buildPresets": [' + ", ".join(
        f'{{"name": "{name}", "configurePreset": "{name}"}}'
        for name in ("clang-debug", "clang-release", "clang-cpu")) + "]}\n",
    ".gitignore": "build/\n__pycache__/\n", "a.md": "words\n",
}


class SmallGate:
    """ci.sh as it is over a small project that CMake configures, whose builds, suites, smoke test and views do no more
    than note that they ran. A part's file says what is wrong with it: its build, or its suite; a view is wrong where
    its picture is old."""

    def __init__(self, tmp_path):
        self.root = tmp_path / "ci"
        self.notes = tmp_path / "notes"
        self.manifest = tmp_path / "lvp_icd.json"
        self.manifest.write_text('{"library_path": "/mesa-1/lvp.so"}\n')
        stands_in = {
            "scripts/kanban.py": "",
            "scripts/format-check.sh": "#!/usr/bin/env bash\n! grep -rqs unformatted source\n",
            "source/build.sh": f'echo "build $1" >>{self.notes}\n! grep -q "no build" "${{0%/*}}/$1/part.txt"\n',
            "source/test.sh": f'echo "suite $1" >>{self.notes}\n! grep -q "no suite" "${{0%/*}}/$1/part.txt"\n',
            "scripts/smoke-test.sh": f"#!/usr/bin/env bash\necho smoke >>{self.notes}\n! grep -q 'no smoke' source/test/part.txt\n",
            "scripts/capture.sh": f"""#!/usr/bin/env bash
told="$*"
names="${{told##*--references}}"
[ -n "$names" ] || names="$(awk '{{print $1}}' source/test/frames/views.txt | paste -sd' ')"
echo "views" $names >>{self.notes}
mkdir -p build/clang-debug/frames
for name in $names; do ! grep -qs old "source/test/frames/$name.png" || echo "$name"; done >build/clang-debug/frames/undone
[ ! -s build/clang-debug/frames/undone ]
""",
            "bin/lychee": "#!/usr/bin/env bash\n! grep -q 'broken link' a.md\n",
            "bin/uname": "#!/usr/bin/env bash\necho elsewhere\n",
            # Quick, as every run asks: the tools their versions, and pytest for the scripts' tests.
            **{f"bin/{tool}": "#!/usr/bin/env bash\necho version 0\n" for tool in ("clang", "clang-format", "clang-tidy")},
            "bin/python3": f'#!/usr/bin/env bash\n[ "$2" = pytest ] || exec {sys.executable} "$@"\n',
        }
        for name, text in {**PARTS, **stands_in}.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            if text.startswith("#!"):
                path.chmod(0o755)
        (self.root / "scripts" / "lib").mkdir()
        for name in ("ci.sh", "affected.py", "lib/asan.sh", "lib/gate.sh", "lib/gpus.sh", "lib/headless.sh"):
            shutil.copy(os.path.join(HERE, name), self.root / "scripts" / name)
        git(self.root, "init", "-q")
        git(self.root, "add", ".")

    def run(self, *options, **changes):
        """The gate after the changes (a file's name with its slashes and dots as __ and _, its new text), and what ran."""
        for name, text in changes.items():
            path = self.root / name.replace("__", "/").replace("_", ".")
            path.write_text(text + "\n")
        self.notes.write_text("")
        result = subprocess.run(
            [str(self.root / "scripts" / "ci.sh"), *options], cwd=self.root, capture_output=True, text=True,
            env={**os.environ, "JETTISON_HEAVY_HELD": "1", "JETTISON_LAVAPIPE_ICD": str(self.manifest),
                 "PATH": f"{self.root / 'bin'}:{os.environ['PATH']}"})
        self.said = result.stdout + result.stderr
        ran = self.notes.read_text().splitlines()
        return result.returncode, sorted(line for line in ran if not line.startswith("build ")), ran

    def failed(self):
        return [line.split("s  ", 1)[1] for line in self.said.splitlines() if line.startswith("FAIL ")]


def test_a_gate_tells_every_fault_in_one_run_and_the_next_does_those_alone(tmp_path):
    gate = SmallGate(tmp_path)
    status, ran, _ = gate.run()
    assert status == 0, gate.said
    # The Debug, Release and CPU trees' suites, as no gate has passed.
    assert ran == ["smoke", *["suite one"] * 3, *["suite two"] * 3, "views v0 v1 v2 v3 v4 v5"]

    status, ran, _ = gate.run(source__one__part_txt="no suite", source__test__part_txt="2",
                              source__test__frames__v2_png="old")
    assert status == 1 and "gate FAILED" in gate.said
    assert "suite one" in ran and "suite two" not in ran and "smoke" in ran and " v2" in ran[-1], ran
    assert len(gate.failed()) == 2, gate.said
    assert gate.failed()[0].startswith("unit tests: clang-debug") and gate.failed()[1].startswith("reference frames")

    status, ran, _ = gate.run()
    assert status == 1 and ran == ["suite one", "views v2"], "the same inputs: what failed, and it fails again"

    status, ran, _ = gate.run(source__one__part_txt="3", source__test__frames__v2_png="new")
    assert status == 0 and "gate passed" in gate.said, gate.said
    assert ran == ["suite one", "views v2"]
    assert gate.run() == (0, [], []) and "the inputs are those of the gate passed" in gate.said


def test_a_mend_has_all_it_reaches_done_again(tmp_path):
    gate = SmallGate(tmp_path)
    assert gate.run()[0] == 0, gate.said
    status, drawn, _ = gate.run(source__test__part_txt="2", source__test__frames__v2_png="old")
    assert status == 1 and drawn[0] == "smoke" and " v2" in drawn[1]

    # The mend is of what draws: every view chosen for the change, and the smoke test, though it had passed.
    status, ran, _ = gate.run(source__test__part_txt="3", source__test__frames__v2_png="new", source__two__part_txt="2")
    assert status == 0, gate.said
    assert ran == ["smoke", "suite two", drawn[1]]


def test_a_view_that_failed_and_was_taken_away_is_owed_no_more(tmp_path):
    gate = SmallGate(tmp_path)
    assert gate.run()[0] == 0, gate.said
    assert gate.run(source__test__frames__v2_png="old")[:2] == (1, ["views v2"])
    fewer = PARTS["source/test/frames/views.txt"].replace("v2 --scene v2\n", "")
    assert gate.run(source__test__frames__views_txt=fewer)[:2] == (0, []), gate.said


def test_what_did_not_build_is_not_run_and_is_not_forgotten(tmp_path):
    gate = SmallGate(tmp_path)
    assert gate.run()[0] == 0, gate.said
    broken = gate.run(source__one__part_txt="no build", source__two__part_txt="no build", source__test__part_txt="2",
                      a_md="a broken link")
    assert broken[0] == 1 and broken[1] == [], "no suite, no smoke test and no view of an earlier build"
    assert {"build one", "build two"} <= set(broken[2]), "all that does not build is told"
    assert [name.split(":")[0] for name in gate.failed()] == ["documents", "build"], gate.said

    # Unformatted as well, which fails again until it is mended.
    status, ran, _ = gate.run(source__one__part_txt="unformatted", source__two__part_txt="no suite", a_md="words")
    assert status == 1 and ran[:3] == ["smoke", "suite one", "suite two"] and ran[3].startswith("views")
    assert [name.split(" ")[0] for name in gate.failed()] == ["format", "unit"], gate.said
    status, ran, _ = gate.run(source__one__part_txt="3", source__two__part_txt="3")
    assert status == 0 and ran == ["suite one", "suite two"], gate.said


def test_a_run_that_failed_is_not_begun_from_where_it_would_not_be_the_same(tmp_path):
    gate = SmallGate(tmp_path)
    assert gate.run()[0] == 0, gate.said
    wrong = {"source__one__part_txt": "no suite", "source__two__part_txt": "2"}
    assert gate.run(**wrong)[1] == ["suite one", "suite two"]
    assert gate.run()[1] == ["suite one"]
    assert gate.run("--force")[1] == ["suite one", "suite two"], "begun anew"
    assert len(gate.run("--full")[1]) == 8, "one that did not go through everything is no beginning for one that does"
    # That one did, and what it left is whole: the suite that failed in each of its three trees.
    assert gate.run()[1] == ["suite one"] * 3
    gate.manifest.write_text('{"library_path": "/mesa-2/lvp.so"}\n')
    assert len(gate.run()[1]) == 8, "another driver"
    assert gate.run(source__one__part_txt="3")[0] == 0, gate.said


def test_a_change_whose_reach_is_not_found_passes_nothing(tmp_path):
    gate = SmallGate(tmp_path)
    assert gate.run()[0] == 0, gate.said
    script = gate.root / "scripts" / "affected.py"
    script.write_text("import sys\nif '--build-dir' in sys.argv:\n    sys.exit('no target graph')\n" + script.read_text())
    status, ran, _ = gate.run(source__one__part_txt="2")
    assert status != 0 and ran == [] and "gate FAILED" in gate.said
