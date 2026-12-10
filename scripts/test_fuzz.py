"""scripts/fuzz.sh's discovery of targets, in checkouts of other names and with sources that are not there."""

import os
import shutil
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))


def checkout(tmp_path, name, project, targets=("alpha", "beta")):
    root = tmp_path / name
    (root / "scripts").mkdir(parents=True)
    shutil.copy(os.path.join(HERE, "fuzz.sh"), root / "scripts")
    sources = root / "source" / "test" / "fuzz"
    sources.mkdir(parents=True)
    declarations = "".join(f"{project}_add_fuzz_target({target} SOURCE {target}.cpp)\n" for target in targets)
    (sources / "CMakeLists.txt").write_text(f"function({project}_add_fuzz_target name)\nendfunction()\n{declarations}")
    return root


def fuzz(root, *arguments, environment=None):
    return subprocess.run([str(root / "scripts" / "fuzz.sh"), *arguments], cwd=root, capture_output=True, text=True,
                          env={**os.environ, "JETTISON_HEAVY_HELD": "1", **(environment or {})})


def test_the_targets_are_those_the_cmake_declares(tmp_path):
    listed = fuzz(checkout(tmp_path, "jettison", "jettison"), "--list")
    assert listed.returncode == 0 and listed.stdout == "alpha\nbeta\n"


def test_sources_that_are_not_there_fail_the_list(tmp_path):
    root = checkout(tmp_path, "jettison", "jettison")
    missing = fuzz(root, "--sources", "no-such-source", "--list")
    assert missing.returncode != 0 and "no-such-source/CMakeLists.txt" in missing.stderr
    (root / "source" / "test" / "fuzz" / "CMakeLists.txt").write_text("# nothing\n")
    assert fuzz(root, "--list").returncode != 0


def test_the_build_names_the_target_by_the_declaration_not_the_checkout(tmp_path):
    root = checkout(tmp_path, "my-copy.lane", "manifest")
    (root / "build" / "clang-fuzz").mkdir(parents=True)
    (root / "build" / "clang-fuzz" / "CMakeCache.txt").touch()
    (root / "bin").mkdir()
    (root / "bin" / "cmake").write_text('#!/usr/bin/env bash\necho "$@" >>cmake.log\n')
    (root / "bin" / "cmake").chmod(0o755)
    fuzz(root, "alpha", "1", environment={"PATH": f"{root / 'bin'}:{os.environ['PATH']}"})
    assert "--target manifest_fuzz_alpha" in (root / "cmake.log").read_text()
