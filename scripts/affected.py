#!/usr/bin/env python3
"""What a change reaches in a CMake build, for the gate: the targets to build and the CTest suites to run.

The change is the files that differ between two Git trees: --base, the tree of the last gate that passed
with the same options (scripts/lib/gate.sh records it), and --head, the tree being checked. What they
reach comes from CMake's own target graph through its file API (codemodel-v2, asked for by an empty
query file before the configure), so no list kept by hand can fall behind the build:

- A file is a target's when the target lists it as a source (headers included, through file sets).
  Otherwise it is the targets' of the deepest directory holding it that has a CMakeLists.txt: a test's
  data or a script module's source, say. A directory whose CMakeLists.txt this tree did not add (a
  module a CPU-only tree leaves out, the consumer check) holds nothing of this tree's, and nor does the
  top-level directory, whose files the patterns below decide.
- A directory's CMakeLists.txt reaches the targets of that directory and those beneath it.
- A target compiled with a definition naming a path is told where it reads: a file under a source path
  is that target's as well, and a path in the build tree makes it depend on the custom targets of the
  directory that holds the path, which write it (a suite reading the test content, or what the cook
  made of it).
- The targets reached are those files' targets and everything that depends on them.
- A suite runs when its executable's target, or a target of the directory that registered it, is
  reached; a suite with neither (a script of its own) runs whenever anything is reached. Its
  directory's targets are built with it: a suite may read what they make without depending on them.

Some changes reach everything, with no owning target to follow (the top CMakeLists.txt, the presets, the
toolchain): --print scope says "everything" and why. A change of documents alone says "documents", and of a
build file's comments nothing. --print views names the reference views to draw for the change.

--root and --build-dir name the repository and its configured tree, as tidy.py takes them; --everything
and --documents add patterns to the defaults. A pattern without a slash matches a file's name, one with
a slash its path from the root, a star crossing directories.
"""
import argparse
import fnmatch
import json
import subprocess
import sys
import zlib
from pathlib import Path

# What can reach every target without a target of its own. A directory's CMakeLists.txt has its targets.
EVERYTHING = ["/CMakeLists.txt", "*.cmake", "cmake/*", "CMakePresets.json", "CMakeUserPresets.json",
              "devenv.lock", "devenv.yaml", ".envrc", "nix/*", ".clang-format",
              # The libraries' versions, and a game's of the engine.
              "source/external/*"]
# What the document checks cover, the Markdown, the cards and the scripts' tests, which run on every gate; and
# what no build reads: the shell's packages are devenv.lock's, and clang-tidy is not the gate's.
DOCUMENTS = ["*.md", "docs/*", "scripts/*", ".*/*", "devenv.nix", ".clang-tidy"]
# Where a line of # alone says nothing to the build.
COMMENTED = ["CMakeLists.txt", "*.cmake", "*.nix"]
# The reference views, and one in how many of those a change does not touch is drawn all the same.
VIEWS = "source/test/frames/views.txt"
VIEWS_SHARE = 5


def matches(path, patterns):
    name = path.rsplit("/", 1)[-1]
    return any(fnmatch.fnmatchcase("/" + path if pattern.startswith("/") else path if "/" in pattern else name, pattern)
               for pattern in patterns)


def text_at(root, tree, path):
    """A file as a tree has it, empty where it has none."""
    return subprocess.run(["git", "-C", str(root), "show", f"{tree}:{path}"],
                          capture_output=True, text=True, errors="replace").stdout


def words_alone(path, before, after):
    """Whether a build file differs in its comments and blank lines alone."""
    def said(text):
        return [line.rstrip() for line in text.splitlines() if line.strip() and not line.lstrip().startswith("#")]
    return matches(path, COMMENTED) and said(before) == said(after)


def views_due(now, before, changed, turn):
    """The reference views to draw for a change: those whose line or picture is new or whose line names a
    changed file, and every VIEWS_SHAREth of the rest, by turn, or none of them where it is None."""
    def lines(text):
        return dict((line.split(None, 1) + [""])[:2] for line in text.splitlines()
                    if line.strip() and not line.startswith("#"))
    past = lines(before)
    pictures = {path.rsplit("/", 1)[-1] for path in changed if path.startswith(VIEWS.rsplit("/", 1)[0] + "/")}
    names = {path.rsplit("/", 1)[-1] for path in changed if path.endswith(".yaml")}
    return [name for index, (name, rest) in enumerate(lines(now).items())
            if past.get(name) != rest or f"{name}.png" in pictures or any("/" + each in rest for each in names)
            or turn is not None and index % VIEWS_SHARE == turn % VIEWS_SHARE]


def changed_files(root, base, head):
    """The paths that differ between two trees, a rename as both of its paths."""
    output = subprocess.run(["git", "-C", str(root), "diff", "--name-only", "--no-renames", "-z", base, head],
                            capture_output=True, text=True, check=True).stdout
    return sorted(path for path in output.split("\0") if path)


def scope(changed, everything, documents):
    """'everything: <why>', 'documents' or 'some', for the files changed."""
    for path in changed:
        if matches(path, everything):
            return f"everything: {path} changed"
    if all(matches(path, documents) for path in changed):
        return "documents"
    return "some"


class Codemodel:
    """The targets of a configured tree, their dependencies, sources and directories, from the file API."""

    def __init__(self, build_dir):
        reply = build_dir / ".cmake" / "api" / "v1" / "reply"
        indexes = sorted(reply.glob("index-*.json"))
        if not indexes:
            raise SystemExit(f"affected: {build_dir} has no file API reply; configure it after creating "
                             f"{build_dir}/.cmake/api/v1/query/codemodel-v2")
        objects = json.loads(indexes[-1].read_text())["objects"]
        model = json.loads((reply / next(o["jsonFile"] for o in objects if o["kind"] == "codemodel")).read_text())
        configuration = model["configurations"][0]
        self.source = Path(model["paths"]["source"])
        self.build = Path(model["paths"]["build"])
        self.targets = {}
        self.owners = {}
        self.artifacts = {}
        told = {}
        for entry in configuration["targets"]:
            target = json.loads((reply / entry["jsonFile"]).read_text())
            name = target["name"]
            self.targets[name] = {
                "type": target["type"],
                "dependencies": [d["id"].split("::")[0] for d in target.get("dependencies", [])],
            }
            for source in target.get("sources", []):
                self.owners.setdefault(source["path"], set()).add(name)
            for artifact in target.get("artifacts", []):
                self.artifacts[str((self.build / artifact["path"]).resolve())] = name
            for group in target.get("compileGroups", []):
                for define in group.get("defines", []):
                    value = define["define"].partition("=")[2].strip('"')
                    if value.startswith("/"):
                        told.setdefault(name, set()).add(Path(value))
        names = [entry["name"] for entry in configuration["targets"]]
        self.directories = {}
        self.build_directories = {}
        for directory in configuration["directories"]:
            held = {names[i] for i in directory.get("targetIndexes", [])}
            self.directories[directory["source"]] = held
            self.build_directories[str((self.build / directory["build"]).resolve())] = held
        self.readers = []
        for name, paths in told.items():
            for path in paths:
                if path.is_relative_to(self.build):
                    writers = self.build_directories.get(self.holding(path), set())
                    self.targets[name]["dependencies"] += [
                        writer for writer in writers if writer != name and self.targets[writer]["type"] == "UTILITY"]
                elif path.is_relative_to(self.source):
                    self.readers.append((path.relative_to(self.source).as_posix(), name))

    def holding(self, path):
        """The deepest build directory holding a path in the build tree."""
        held = [d for d in self.build_directories if path.is_relative_to(d)]
        return max(held, key=len) if held else None

    def targets_of(self, path):
        readers = {name for prefix, name in self.readers if path == prefix or path.startswith(prefix + "/")}
        return readers | self.owned(path)

    def owned(self, path):
        if path.startswith(VIEWS.rsplit("/", 1)[0] + "/"):
            # The reference views' lines and pictures, which scripts/capture.sh reads and no target.
            return set()
        if path.endswith("/CMakeLists.txt"):
            # It makes its directory's targets and brings in the directories beneath.
            top = path.rsplit("/", 1)[0]
            return {name for directory, held in self.directories.items()
                    if directory == top or directory.startswith(top + "/") for name in held}
        if path in self.owners:
            return self.owners[path]
        directory = Path(path).parent
        while directory != Path("."):
            if (self.source / directory / "CMakeLists.txt").is_file():
                return self.directories.get(directory.as_posix(), set())
            directory = directory.parent
        return set()

    def reached(self, changed):
        """The targets the files are in, and every target that depends on one of them."""
        dependents = {}
        for name, target in self.targets.items():
            for dependency in target["dependencies"]:
                dependents.setdefault(dependency, set()).add(name)
        pending = [name for path in changed for name in self.targets_of(path)]
        reached = set()
        while pending:
            name = pending.pop()
            if name not in reached:
                reached.add(name)
                pending.extend(dependents.get(name, ()))
        return reached


def suites(build_dir):
    """CTest's tests as it lists them: name, command and properties."""
    output = subprocess.run(["ctest", "--test-dir", str(build_dir), "--show-only=json-v1"],
                            capture_output=True, text=True, check=True).stdout
    return json.loads(output)["tests"]


def selection(model, reached, tests, owed=()):
    """The suites to run and the targets to build: what is reached, the suites owed whatever changed, and the
    selected suites' targets."""
    selected = []
    build = set(reached)
    for test in tests:
        properties = {p["name"]: p["value"] for p in test.get("properties", [])}
        command = test.get("command") or [""]
        own = set(model.build_directories.get(str(Path(properties.get("WORKING_DIRECTORY", "")).resolve()), set()))
        if str(Path(command[0]).resolve()) in model.artifacts:
            own.add(model.artifacts[str(Path(command[0]).resolve())])
        if (own & reached) or (not own and reached) or test["name"] in owed:
            selected.append(test["name"])
            build |= own
    # An interface library is no build target.
    return selected, sorted(name for name in build if model.targets[name]["type"] != "INTERFACE_LIBRARY")


def main():
    parser = argparse.ArgumentParser(description="the targets and CTest suites a change reaches")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    parser.add_argument("--base", required=True, help="the tree of the last gate that passed")
    parser.add_argument("--head", required=True, help="the tree checked now")
    parser.add_argument("--build-dir", help="a configured tree, from the root; needed for targets and tests")
    parser.add_argument("--everything", action="append", default=[], help="a pattern that reaches everything")
    parser.add_argument("--documents", action="append", default=[], help="a pattern of documents")
    parser.add_argument("--owed", default="", help="suites to run whatever changed, space-separated: those that failed")
    parser.add_argument("--touched", action="store_true", help="of the views, those the change touches alone")
    parser.add_argument("--print", nargs="+", required=True, choices=["scope", "changed", "targets", "tests", "views"],
                        help="a line each, the names space-separated")
    arguments = parser.parse_args()

    root = Path(arguments.root).resolve()
    changed = [path for path in changed_files(root, arguments.base, arguments.head)
               if not matches(path, COMMENTED) or not words_alone(
                   path, text_at(root, arguments.base, path), text_at(root, arguments.head, path))]
    lines = {"scope": scope(changed, EVERYTHING + arguments.everything, DOCUMENTS + arguments.documents),
             "changed": " ".join(changed),
             "views": " ".join(views_due(text_at(root, arguments.head, VIEWS), text_at(root, arguments.base, VIEWS),
                                         changed, None if arguments.touched else zlib.crc32(arguments.head.encode())))}
    if {"targets", "tests"} & set(arguments.print):
        if not arguments.build_dir:
            parser.error("targets and tests need --build-dir")
        build_dir = root / arguments.build_dir
        model = Codemodel(build_dir)
        selected, build = selection(model, model.reached(changed), suites(build_dir), arguments.owed.split())
        lines["targets"] = " ".join(build)
        lines["tests"] = " ".join(selected)
    for item in arguments.print:
        print(lines[item])
    return 0


if __name__ == "__main__":
    sys.exit(main())
