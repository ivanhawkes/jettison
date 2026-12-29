"""scripts/console.py against a socket that answers as a game would."""

import os
import socket
import subprocess
import sys
import threading

import pytest

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "console.py")


@pytest.mark.parametrize(
    "answer, status, printed",
    [(b"ok\none\ntwo\n", 0, "one\ntwo\n"), (b"error\nno such line\n", 1, "no such line\n"), (b"", 1, "")],
)
def test_a_line_is_sent_whole_and_its_answer_printed(tmp_path, answer, status, printed):
    path = str(tmp_path / "console.sock")
    got = []
    with socket.socket(socket.AF_UNIX) as game:
        game.bind(path)
        game.listen()

        def serve():
            caller, _ = game.accept()
            with caller:
                got.append(caller.recv(4096))
                caller.sendall(answer)

        thread = threading.Thread(target=serve)
        thread.start()
        result = subprocess.run([sys.executable, SCRIPT, path, "view", "albedo"], capture_output=True, text=True)
        thread.join()
    assert got == [b"view albedo\n"]
    assert (result.returncode, result.stdout) == (status, printed)


def test_no_game_is_a_failure_that_says_so(tmp_path):
    result = subprocess.run([sys.executable, SCRIPT, str(tmp_path / "none"), "help"], capture_output=True, text=True)
    assert result.returncode == 1
    assert "none" in result.stderr
