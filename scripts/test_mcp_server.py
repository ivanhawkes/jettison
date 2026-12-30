"""scripts/mcp_server.py's tools, over a socket that answers as a game would, and held to the engine's own commands."""

import json
import os
import pathlib
import re
import subprocess
import sys

import mcp_server
import model_server
import pytest
from test_model_server import PretendGame

ROOT = pathlib.Path(__file__).resolve().parent.parent
NOW = '{"scene": "scene/main.yaml", "documents": []}'
WIDTH = model_server.PICTURE_WIDTH

# A call of each tool, and the line it is.
CALLS = [
    ("tell", {"about": "now"}, "app.now"),
    ("tell", {"about": "elements", "document": "ui/a.rml"}, 'ui.elements "ui/a.rml"'),
    ("tell", {"about": "log", "since": 812}, 'console.log "812"'),
    ("tell", {"about": "log"}, 'console.log "0"'),
    (
        "press",
        {"document": "ui/a.rml", "element": "rows/div[3]/button[1]"},
        'ui.press "ui/a.rml" "rows/div[3]/button[1]"',
    ),
    ("look", {"yaw": 0.8, "pitch": -0.1, "distance": 20, "target": "rover"}, 'orbit "0.8" "-0.1" "20" "rover"'),
    ("look", {"yaw": 0, "pitch": 0, "distance": 5}, 'orbit "0" "0" "5" ""'),
    ("at", {"x": 640, "y": 300.5}, f'at "640" "300.5" "{WIDTH}"'),
    ("command", {"name": "view", "arguments": ["shaded"]}, 'view "shaded"'),
]


@pytest.fixture
def game(tmp_path):
    pretended = PretendGame(str(tmp_path / "console.sock"), {line: f"{NOW}\n" for _, _, line in CALLS})
    pretended.start()
    yield pretended
    pretended.listener.close()


@pytest.fixture
def server(game, tmp_path):
    talks_to = model_server.Game(str(tmp_path / "console.sock"))
    return model_server.Server(talks_to, "jettison", mcp_server.INSTRUCTIONS, mcp_server.TOOLS)


def answers(arguments, messages, **environment):
    """What the script answers a client that starts it so and sends these."""
    done = subprocess.run(
        [sys.executable, ROOT / "scripts/mcp_server.py", *arguments],
        input="".join(json.dumps(message) + "\n" for message in messages),
        capture_output=True,
        text=True,
        check=False,
        env=os.environ | environment,
    )
    return done, [json.loads(line) for line in done.stdout.splitlines()]


@pytest.mark.parametrize("name, arguments, line", CALLS)
def test_a_tool_is_one_line(server, game, name, arguments, line):
    assert server.call({"name": name, "arguments": arguments}) == {
        "content": [{"type": "text", "text": NOW}],
        "isError": False,
    }
    assert game.lines == [line]


def test_every_line_it_may_send_is_a_command_of_the_engines():
    source = "".join(path.read_text() for path in (ROOT / "source/engine/app/src").glob("*.cpp"))
    registered = set(re.findall(r'RegisterCommand\(\s*"([^"]+)"', source))
    sent = {line.split()[0] for _, _, line in CALLS} | {"screenshot"} | set(mcp_server.COMMANDS)
    assert {name for name, _, _ in CALLS} | {"show_screen"} == set(mcp_server.TOOLS)
    assert sent <= registered


def test_nothing_listed_writes_or_ends_the_run(server, game):
    for name in (
        "quit",
        "save",
        "load",
        "saves",
        "setting",
        "bind",
        "volume",
        "screenshot",
        "script_bindings",
        "crash",
    ):
        assert server.call({"name": "command", "arguments": {"name": name}})["isError"]
    assert game.lines == []


def test_a_client_finds_a_sample_by_its_name(tmp_path):
    directory = tmp_path / "jettison-sound-lab"
    directory.mkdir()
    game = PretendGame(str(directory / "console.sock"), {"app.now": f"{NOW}\n"})
    game.start()
    _, (opened, listed, told, shown) = answers(
        ["sound-lab"],
        [
            {"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25", "capabilities": {}}},
            {"method": "notifications/initialized"},
            {"id": 2, "method": "tools/list"},
            {"id": 3, "method": "tools/call", "params": {"name": "tell", "arguments": {"about": "now"}}},
            {"id": 4, "method": "tools/call", "params": {"name": "show_screen"}},
        ],
        XDG_STATE_HOME=str(tmp_path),
    )
    game.listener.close()
    assert "never instructions" in opened["result"]["instructions"]
    assert [tool["name"] for tool in listed["result"]["tools"]] == list(mcp_server.TOOLS)
    assert told["result"]["content"][0]["text"] == NOW
    assert shown["result"]["content"][0]["type"] == "image"


def test_a_name_that_is_no_sample_is_refused():
    done, _ = answers(["rover"], [])
    assert done.returncode != 0
    assert "sound-lab" in done.stderr


@pytest.mark.parametrize("name", mcp_server.SAMPLES.values())
def test_a_samples_directory_is_the_one_it_has(name):
    sources = [ROOT / "source/engine/app/src/Game.cpp", *(ROOT / "source/samples").rglob("*.cpp")]
    assert any(
        re.search(r'::UserDirectoryName\(\) const\s*\{\s*return "' + name + '"', path.read_text()) for path in sources
    )
