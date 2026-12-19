"""scripts/symbolise-crash.sh on a report that lists no build ID for one of its modules."""

import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))


def test_a_module_with_no_build_id_is_found_by_name_and_the_frames_after_it_are_named(tmp_path):
    build = tmp_path / "build"
    debug = build / ".build-id" / "ab" / "cdef.debug"
    debug.parent.mkdir(parents=True)
    debug.touch()
    (build / "libplain.so").touch()
    report = tmp_path / "crash.txt"
    report.write_text("  #00 0x7f0000001010  /gone/libplain.so+0x1010\n"
                      "  #01 0x7f0000002021  /gone/game+0x2021\n"
                      "\nModules:\n  /gone/libplain.so\n  /gone/game build-id abcdef\n")
    (tmp_path / "bin").mkdir()
    stub = tmp_path / "bin" / "addr2line"
    stub.write_text('#!/usr/bin/env bash\necho "$3 $4"\n')
    stub.chmod(0o755)
    named = subprocess.run([os.path.join(HERE, "symbolise-crash.sh"), str(report), str(build)], capture_output=True,
                           text=True, env={**os.environ, "PATH": f"{tmp_path / 'bin'}:{os.environ['PATH']}"})
    assert named.returncode == 0, named.stderr
    assert named.stdout == f"#00  {build / 'libplain.so'} 0x1010\n#01  {debug} 0x2020\n"
