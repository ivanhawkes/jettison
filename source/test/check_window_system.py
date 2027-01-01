#!/usr/bin/env python3
"""A program run on a virtual display by scripts/lib/headless.sh opens its window there, by X11, and never on the desktop
of whoever runs it: with WAYLAND_DISPLAY set and without, a stand-in for the desktop's compositor is not so much as
connected to.

    check_window_system.py <render_test> <headless.sh> <a folder to write in>
"""

import os
import socket
import subprocess
import sys
import tempfile

program, headless, folder = sys.argv[1:]
RUN = ('source "$1"; headless_use_lavapipe && headless_start_xvfb 640x480x24 || exit 1; shift; '
       'timeout --kill-after=10 120 "$@"')  # one that waits on the stand-in, which answers nothing

# A socket's path may be no longer than some hundred characters, which one in a build tree can be.
with tempfile.TemporaryDirectory() as runtime, socket.socket(socket.AF_UNIX) as compositor:
    # The name libwayland looks for where none is given.
    compositor.bind(os.path.join(runtime, "wayland-0"))
    compositor.listen()
    compositor.setblocking(False)
    desktop = {**os.environ, "XDG_RUNTIME_DIR": runtime, "XDG_SESSION_TYPE": "wayland"}
    desktop.pop("WAYLAND_DISPLAY", None)
    for environment in ({**desktop, "WAYLAND_DISPLAY": "wayland-0"}, desktop):
        run = subprocess.run(
            ["bash", "-c", RUN, "check_window_system", headless, program, "--window", "320x180", "--no-sound",
             "--user-dir", os.path.join(folder, "user"), "--after-frames", "1",
             "--screenshot", os.path.join(folder, "window.png")],
            env=environment, capture_output=True, text=True, check=False)
        assert run.returncode == 0, run.stdout[-2000:] + run.stderr[-2000:]
        assert "The window is on X11" in run.stdout + run.stderr, run.stdout[-2000:]
        try:
            compositor.accept()
        except BlockingIOError:
            continue
        sys.exit("the desktop's compositor was connected to")
print("on X11 both times, and the desktop's compositor left alone")
