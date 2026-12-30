"""scripts/model_server.py spoken to as MCP clients do, over a socket that answers as a game would."""

import base64
import json
import pathlib
import socket
import subprocess
import sys
import threading

import model_server
import pytest

HERE = pathlib.Path(__file__).resolve().parent
META = {model_server.META + "protocolVersion": model_server.MODERN, model_server.META + "clientCapabilities": {}}
PICTURE = b"a picture " + model_server.PNG_END


def go(game, place, speed):
    game.ask("face", place)
    return game.ask("go", speed)


TOOLS = {
    "tell": {
        "description": "What the game knows.",
        "properties": {"about": {"type": "string", "enum": ["now", "nothing"]}},
        "required": ["about"],
        "annotations": {"readOnlyHint": True},
        "run": lambda game, about: game.tell("tell", about),
    },
    "go": {
        "description": "Goes to a place.",
        "properties": {
            "place": {"type": "integer"},
            "speed": {"type": "number", "default": 1.5},
        },
        "required": ["place"],
        "annotations": {"readOnlyHint": False},
        "run": go,
    },
    "show_screen": model_server.SHOW_SCREEN,
    "command": model_server.command_tool("The rest.", {"wave": "waves", "name": "names it"}),
}

# A game's own script, as short as one can be.
SCRIPT = """
import sys
sys.path.insert(0, {scripts!r})
import model_server
model_server.main("small", "Instructions.", {{"show_screen": model_server.SHOW_SCREEN}}, "start it")
"""


class PretendGame(threading.Thread):
    """Keeps each line it is sent, and knows no place 9. What it is to print for a line is given with its end."""

    def __init__(self, path, answers=None):
        super().__init__(daemon=True)
        self.lines = []
        self.answers = answers or {}
        self.listener = socket.socket(socket.AF_UNIX)
        self.listener.bind(path)
        self.listener.listen()

    def run(self):
        while True:
            try:
                caller, _ = self.listener.accept()
            except OSError:
                return
            with caller:
                line = caller.recv(4096).decode().removesuffix("\n")
                self.lines.append(line)
                answer = "ok\n" + self.answers.get(line, "")
                if line == 'tell "now"':
                    answer += '{"older": 1}\na line of the log\n{"now": 2}\nanother\n'
                elif line.startswith("screenshot"):
                    pathlib.Path(line.split('"')[1]).write_bytes(PICTURE)
                elif line == 'face "9"':
                    answer = "error\nface: there is no such place\n"
                elif line == "wave":
                    answer = ""
                caller.sendall(answer.encode())


@pytest.fixture
def game(tmp_path):
    pretended = PretendGame(str(tmp_path / "console.sock"))
    pretended.start()
    yield pretended
    pretended.listener.close()


@pytest.fixture
def server(game, tmp_path):
    talks_to = model_server.Game(str(tmp_path / "console.sock"), "start it with --listen")
    return model_server.Server(talks_to, "small", "Instructions.", TOOLS)


def ask(server, method, parameters=None, meta=META):
    parameters = (parameters or {}) | ({"_meta": meta} if meta else {})
    return json.loads(server.answer(json.dumps({"id": 7, "method": method, "params": parameters})))


def call(server, name, arguments):
    result = ask(server, "tools/call", {"name": name, "arguments": arguments})["result"]
    return result["isError"], result["content"][0]


def test_a_client_with_no_handshake(server):
    found = ask(server, "server/discover")["result"]
    assert (found["resultType"], found["supportedVersions"]) == ("complete", [model_server.MODERN])
    assert found["_meta"][model_server.META + "serverInfo"]["name"] == "small"
    listed = ask(server, "tools/list")["result"]
    assert [tool["name"] for tool in listed["tools"]] == list(TOOLS)
    assert all("run" not in tool for tool in listed["tools"])
    assert "wave: waves." in listed["tools"][3]["description"]
    assert ask(server, "tools/list", meta=None)["error"]["code"] == -32602
    old = ask(server, "tools/list", meta=META | {model_server.META + "protocolVersion": "1900-01-01"})
    assert (old["error"]["code"], old["error"]["data"]["requested"]) == (-32022, "1900-01-01")
    assert ask(server, "resources/list")["error"]["code"] == -32601


def test_a_client_with_a_handshake_by_a_games_own_script(game, tmp_path):
    script = tmp_path / "small.py"
    script.write_text(SCRIPT.format(scripts=str(HERE)))
    lines = [
        {"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}}},
        {"method": "notifications/initialized"},
        {"id": 2, "method": "tools/call", "params": {"name": "show_screen"}},
        {"id": 3, "method": "ping"},
    ]
    done = subprocess.run(
        [sys.executable, script, tmp_path / "console.sock"],
        input="".join(json.dumps(line) + "\n" for line in lines) + "nonsense\n",
        capture_output=True,
        text=True,
        check=True,
    )
    first, shown, ping, nonsense = map(json.loads, done.stdout.splitlines())
    assert (first["result"]["protocolVersion"], first["result"]["instructions"]) == ("2025-06-18", "Instructions.")
    assert base64.b64decode(shown["result"]["content"][0]["data"]) == PICTURE
    assert ping["result"] == {}
    assert nonsense["error"]["code"] == -32700


@pytest.mark.parametrize(
    "parameters",
    [{"name": "nothing"}, {"name": ["tell"]}, {"name": "tell", "arguments": [1]}, {"name": "tell", "_meta": [1]}, {}],
)
def test_what_is_no_call_is_an_error_and_not_the_servers_end(server, parameters):
    message = {"id": 7, "method": "tools/call", "params": {"_meta": META} | parameters}
    assert json.loads(server.answer(json.dumps(message)))["error"]["code"] == -32602


def test_the_last_json_is_told_and_not_the_log(server):
    assert call(server, "tell", {"about": "now"}) == (False, {"type": "text", "text": '{"now": 2}'})
    assert call(server, "tell", {"about": "nothing"})[0]


def test_a_tool_is_its_console_lines_with_what_was_left_out(server, game):
    assert call(server, "go", {"place": 2}) == (False, {"type": "text", "text": "Done."})
    assert game.lines == ['face "2"', 'go "1.5"']


def test_what_the_game_refuses_is_told_and_goes_no_further(server, game):
    failed, content = call(server, "go", {"place": 9})
    assert failed
    assert "no such place" in content["text"]
    assert game.lines == ['face "9"']


@pytest.mark.parametrize(
    "name, arguments",
    [
        ("command", {"name": "quit"}),
        ("command", {"name": "name", "arguments": ["a\nquit"]}),
        ("command", {"name": "name", "arguments": [1]}),
        ("go", {"place": "1"}),
        ("go", {"place": True}),
        ("go", {"place": 1, "far": 1}),
        ("tell", {}),
        ("tell", {"about": "all"}),
    ],
)
def test_nothing_is_sent_that_is_not_listed_or_is_no_line(server, game, name, arguments):
    assert call(server, name, arguments)[0]
    assert game.lines == []


def test_an_argument_keeps_its_quotes_and_backslashes(server, game):
    assert not call(server, "command", {"name": "name", "arguments": ['A "Triton" \\ left', "b"]})[0]
    assert game.lines == [r'name "A \"Triton\" \\ left" "b"']


def test_the_screen_is_a_picture_whose_file_is_gone(server, game):
    failed, content = call(server, "show_screen", {})
    assert not failed
    assert base64.b64decode(content["data"]) == PICTURE
    assert game.lines[0].endswith(f' "{model_server.PICTURE_WIDTH}"')
    assert not pathlib.Path(game.lines[0].split('"')[1]).exists()


def test_a_game_that_ended_and_no_game_are_told_apart(server):
    assert "before it answered" in call(server, "command", {"name": "wave"})[1]["text"]
    server.game.path += ".none"
    failed, content = call(server, "tell", {"about": "now"})
    assert failed
    assert "start it with --listen" in content["text"]
