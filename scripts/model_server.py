"""The part of an MCP server that is the same for every game: a model works one that runs with --listen, by its console.

A game's own script gives the rest (docs/app-shell.md, "A model at a game"): what it is called, instructions for the
model, and a table of tools, and calls main. The game has the rules: a tool is a few console lines.
"""

import base64
import json
import os
import pathlib
import sys
import tempfile
import time

import console

# The protocol without a handshake, and those with one, which many clients still speak.
MODERN = "2026-07-28"
LEGACY = ["2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"]
META = "io.modelcontextprotocol/"

# The widest picture a model is given. The ground sample in a window of 2560 x 1440 is a PNG of 4.5 MB, which a client may
# refuse, and 1.2 MB at this, half as wide, where its panels' 15 pixel text is still read. A window of 16 to 9 is 1196
# tokens so, and no Claude model scales down a picture of up to 1568 pixels and 1568 tokens (its documents, 2026-12-30),
# so a point that a model names is a point of the picture.
PICTURE_WIDTH = 1280

# The whole of a PNG ends with this, its last chunk's name and check.
PNG_END = b"IEND\xaeB`\x82"

KINDS = {"string": str, "integer": int, "number": (int, float), "boolean": bool, "array": list}


class Refused(Exception):
    """What a tool could not do, in words for the model."""


class Unanswerable(Exception):
    """A JSON-RPC error: its code, its message, and its data if any."""


def quoted(argument):
    if any(ord(character) < 0x20 for character in argument):
        raise Refused("an argument is one line with no control characters")
    return '"' + argument.replace("\\", "\\\\").replace('"', '\\"') + '"'


class Game:
    """The console of a game at a socket. How a player starts it is said to a model that finds none there."""

    def __init__(self, path, start="run a development build of it with --listen"):
        self.path = path
        self.start = start

    def ask(self, name, *arguments):
        """What the console printed for the line, and what was logged as it ran."""
        line = " ".join([name, *(quoted(str(argument)) for argument in arguments)])
        try:
            ran, printed = console.ask(self.path, line, seconds=10)
        except TimeoutError:
            raise Refused("the game did not answer in 10 seconds") from None
        except OSError as problem:
            if problem.strerror is None:
                raise Refused(str(problem)) from None
            raise Refused(f"no game answers at {self.path} ({problem.strerror}): {self.start}") from None
        if not ran:
            raise Refused(printed.strip() or "the game refused it and did not say why")
        return printed.strip()

    def tell(self, name, *arguments):
        """The object of JSON, on one line, that a console line printed: the last, as the log is printed too."""
        told = [line for line in self.ask(name, *arguments).splitlines() if line.startswith("{")]
        if not told:
            raise Refused("the game said nothing of it")
        return told[-1]

    def picture(self):
        """What the player sees, as a tool's content."""
        with tempfile.TemporaryDirectory(prefix="model-server-") as directory:
            path = pathlib.Path(directory, "screen.png")
            self.ask("screenshot", path, PICTURE_WIDTH)
            until = time.monotonic() + 10
            while time.monotonic() < until:
                # It is written after the next frame.
                if path.exists() and (picture := path.read_bytes()).endswith(PNG_END):
                    return {"type": "image", "data": base64.b64encode(picture).decode(), "mimeType": "image/png"}
                time.sleep(0.05)
        raise Refused("the game drew no picture in 10 seconds")


SHOW_SCREEN = {
    "description": "A picture of the game as the player sees it now.",
    "annotations": {"readOnlyHint": True},
    "run": Game.picture,
}


def command_tool(description, commands, run=Game.ask):
    """A tool that sends one console command of those listed, by name, with what each does. run is given the game, the
    name and the arguments."""
    return {
        "description": " ".join([description, *(f"{name}: {does}." for name, does in commands.items())]),
        "properties": {
            "name": {"type": "string", "enum": list(commands)},
            "arguments": {"type": "array", "items": {"type": "string"}, "default": []},
        },
        "required": ["name"],
        "annotations": {"readOnlyHint": False, "destructiveHint": False},
        "run": lambda game, name, arguments: run(game, name, *arguments),
    }


def checked(tool, arguments):
    """The arguments with those left out as they are by default. The game checks what they mean."""
    properties = tool.get("properties", {})
    for name, value in arguments.items():
        if name not in properties:
            raise Refused(f"there is no argument '{name}'")
        rule = properties[name]
        # To Python a bool is an int.
        if not isinstance(value, KINDS[rule["type"]]) or isinstance(value, bool) != (rule["type"] == "boolean"):
            raise Refused(f"'{name}' is of type {rule['type']}")
        if "enum" in rule and value not in rule["enum"]:
            raise Refused(f"'{name}' is one of {', '.join(rule['enum'])}")
        if rule["type"] == "array" and not all(isinstance(item, str) for item in value):
            raise Refused(f"'{name}' has strings alone")
    for name in tool.get("required", []):
        if name not in arguments:
            raise Refused(f"'{name}' is missing")
    return {name: rule["default"] for name, rule in properties.items() if "default" in rule} | arguments


class Server:
    """Answers a client's messages. A tool is a description, annotations, run, and its properties and those required,
    as JSON Schema has them; run is given the game and the arguments by name, and gives back text or a content."""

    def __init__(self, game, name, instructions, tools):
        self.game = game
        self.tools = tools
        self.about = {"capabilities": {"tools": {}}, "instructions": instructions}
        self.information = {"name": name, "version": "1"}
        self.shaken = False

    def call(self, parameters):
        name = parameters.get("name")
        arguments = parameters.get("arguments") or {}
        if not isinstance(name, str) or name not in self.tools or not isinstance(arguments, dict):
            raise Unanswerable(-32602, f"there is no tool '{name}', or its arguments are no object")
        tool = self.tools[name]
        try:
            content, failed = tool["run"](self.game, **checked(tool, arguments)), False
        except Refused as refusal:
            content, failed = str(refusal), True
        if isinstance(content, str):
            # Many a command prints nothing, and a model's client may refuse a text with nothing in it.
            content = {"type": "text", "text": content or "Done."}
        return {"content": [content], "isError": failed}

    def listed(self):
        return [
            {
                "name": name,
                "description": tool["description"],
                "inputSchema": {
                    "type": "object",
                    "properties": tool.get("properties", {}),
                    "required": tool.get("required", []),
                    "additionalProperties": False,
                },
                "annotations": tool["annotations"],
            }
            for name, tool in self.tools.items()
        ]

    def result(self, method, parameters):
        cached = {"ttlMs": 3600000, "cacheScope": "public"}
        if method == "initialize":
            self.shaken = True
            wanted = parameters.get("protocolVersion")
            version = wanted if wanted in LEGACY else LEGACY[0]
            return self.about | {"protocolVersion": version, "serverInfo": self.information}

        meta = parameters.get("_meta") or {}
        if not isinstance(meta, dict):
            raise Unanswerable(-32602, "_meta is an object")
        version = meta.get(META + "protocolVersion")
        if version is None and not self.shaken:
            raise Unanswerable(-32602, f"_meta has no {META}protocolVersion, and there was no initialize")
        if version is not None and version != MODERN:
            raise Unanswerable(
                -32022, "Unsupported protocol version", {"supported": [MODERN, *LEGACY], "requested": version}
            )
        if version is not None and META + "clientCapabilities" not in meta:
            raise Unanswerable(-32602, f"_meta has no {META}clientCapabilities")

        if method == "ping" and version is None:
            return {}
        if method == "server/discover" and version is not None:
            result = self.about | {"supportedVersions": [MODERN]} | cached
        elif method == "tools/list":
            result = {"tools": self.listed()} | (cached if version else {})
        elif method == "tools/call":
            result = self.call(parameters)
        else:
            raise Unanswerable(-32601, f"there is no method '{method}'")
        information = {META + "serverInfo": self.information}
        return result | ({"resultType": "complete", "_meta": information} if version else {})

    def answer(self, line):
        """The line to answer one with, or None for what wants no answer."""
        number = None
        try:
            try:
                message = json.loads(line)
            except ValueError:
                raise Unanswerable(-32700, "that is not JSON") from None
            if not isinstance(message, dict) or not isinstance(message.get("method"), str):
                raise Unanswerable(-32600, "that is no request")
            if "id" not in message:
                return None
            number = message["id"]
            parameters = message.get("params") or {}
            if not isinstance(parameters, dict):
                raise Unanswerable(-32602, "params is an object")
            body = {"result": self.result(message["method"], parameters)}
        except Unanswerable as error:
            body = {"error": dict(zip(("code", "message", "data"), error.args))}
        return json.dumps({"jsonrpc": "2.0", "id": number} | body)


def default_socket(name):
    """Where a game of that name has its socket, run with no --user-dir."""
    state = os.environ.get("XDG_STATE_HOME") or os.path.expanduser("~/.local/state")
    return os.path.join(state, name, "console.sock")


def main(name, instructions, tools, start, path=None):
    """Serves the client that started the script, by its standard streams. Where the script gives no path, its one
    argument is a socket, for a game whose log names another."""
    path = path or (sys.argv[1] if len(sys.argv) > 1 else default_socket(name))
    server = Server(Game(path, start), name, instructions, tools)
    for line in sys.stdin:
        if line.strip() and (answer := server.answer(line)) is not None:
            print(answer, flush=True)
