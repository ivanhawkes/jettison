#!/usr/bin/env python3
"""Runs a console line in a game started with --listen, and prints its answer.

    scripts/console.py <socket> <line>

The game's log says where its socket is: console.sock in its state directory. Exits with failure where the
line printed an error.
"""

import socket
import sys


def ask(path, line, seconds=None):
    """Whether the line ran with no error, and what it printed; a TimeoutError where nothing came for so long."""
    with socket.socket(socket.AF_UNIX) as game:
        game.settimeout(seconds)
        game.connect(path)
        game.sendall(line.encode() + b"\n")
        with game.makefile(encoding="utf-8", errors="replace") as answer:
            verdict, _, printed = answer.read().partition("\n")
    if verdict not in ("ok", "error"):
        raise ConnectionError("the game ended before it answered")
    return verdict == "ok", printed


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    try:
        ran, printed = ask(sys.argv[1], " ".join(sys.argv[2:]))
    except OSError as problem:
        sys.exit(f"{sys.argv[1]}: {problem}")
    sys.stdout.write(printed)
    return 0 if ran else 1


if __name__ == "__main__":
    sys.exit(main())
