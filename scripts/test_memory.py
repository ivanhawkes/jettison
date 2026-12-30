"""What a run may still take of the memory: the machine's, or a group's limit where that is less."""

import pathlib
import subprocess

MEMORY = pathlib.Path(__file__).parent / "lib" / "memory.sh"
MIB = 1024 * 1024


def free_kib(root, machine_kib, limit):
    group = root / "groups" / "lanes.slice"
    run = group / "run.scope"
    run.mkdir(parents=True)
    (root / "proc" / "self").mkdir(parents=True)
    (root / "proc" / "meminfo").write_text(f"MemTotal: 99 kB\nMemAvailable: {machine_kib} kB\n")
    (root / "proc" / "self" / "cgroup").write_text("0::/lanes.slice/run.scope\n")
    (run / "memory.max").write_text("max\n")
    (group / "memory.max").write_text(f"{limit}\n")
    (group / "memory.current").write_text(f"{900 * MIB}\n")
    (group / "memory.stat").write_text(
        f"anon {700 * MIB}\nfile {200 * MIB}\ninactive_file {50 * MIB}\nactive_file {150 * MIB}\n")
    done = subprocess.run(
        ["bash", "-euo", "pipefail", "-c", f'source {MEMORY}; free_kib "{root}/proc" "{root}/groups"'],
        check=True, capture_output=True, text=True)
    return int(done.stdout)


def test_a_groups_limit_is_what_is_left_of_it_with_its_file_cache(tmp_path):
    assert free_kib(tmp_path, 8000 * 1024, 1000 * MIB) == 300 * 1024


def test_the_machines_where_that_is_less(tmp_path):
    assert free_kib(tmp_path, 100 * 1024, 1000 * MIB) == 100 * 1024


def test_the_machines_with_no_limit(tmp_path):
    assert free_kib(tmp_path, 8000 * 1024, "max") == 8000 * 1024
