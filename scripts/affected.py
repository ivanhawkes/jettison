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
- A target compiled with a definition naming a path is told where it reads: a file under a source path
  is that target's as well, and a path in the build tree makes it depend on the custom targets of the
  directory that holds the path, which write it (a suite reading the test content, or what the cook
  made of it).
- The targets reached are those files' targets and everything that depends on them.
- A suite runs when its executable's target, or a target of the directory that registered it, is
  reached; a suite with neither (a script of its own) runs whenever anything is reached. Its
  directory's targets are built with it: a suite may read what they make without depending on them.

Some changes reach everything, with no owning target to follow (the build's files, the toolchain, the
gate itself): --print scope says "everything" and why. A change of documents alone says "documents".

--root and --build-dir name the repository and its configured tree, as tidy.py takes them; --everything
and --documents add patterns to the defaults. A pattern without a slash matches a file's name, one with
a slash its path from the root, a star crossing directories.
"""
import argparse
import fnmatch
import json
import subprocess
import sys
from pathlib import Path

# What can reach every target without a target of its own.
EVERYTHING = ["CMakeLists.txt", "*.cmake", "cmake/*", "CMakePresets.json", "CMakeUserPresets.json",
              "devenv.nix", "devenv.lock", "devenv.yaml", ".envrc", "nix/*", ".clang-tidy", ".clang-format",
              "scripts/ci.sh", "scripts/lib/*", "scripts/affected.py"]
# What the document checks cover: the Markdown, the cards and the scripts' tests, which run on every gate.
DOCUMENTS = ["*.md", "docs/*", "scripts/*", ".*/*"]


def matches(path, patterns):
    name = path.rsplit("/", 1)[-1]
    return any(fnmatch.fnmatchcase(path if "/" in pattern else name, pattern) for pattern in patterns)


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


def selection(model, reached, tests):
    """The suites to run and the targets to build: what is reached, and the selected suites' targets."""
    selected = []
    build = set(reached)
    for test in tests:
        properties = {p["name"]: p["value"] for p in test.get("properties", [])}
        command = test.get("command") or [""]
        own = set(model.build_directories.get(str(Path(properties.get("WORKING_DIRECTORY", "")).resolve()), set()))
        if str(Path(command[0]).resolve()) in model.artifacts:
            own.add(model.artifacts[str(Path(command[0]).resolve())])
        if (own & reached) or (not own and reached):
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
    parser.add_argument("--print", nargs="+", required=True, choices=["scope", "changed", "targets", "tests"],
                        help="a line each, the names space-separated")
    arguments = parser.parse_args()

    root = Path(arguments.root).resolve()
    changed = changed_files(root, arguments.base, arguments.head)
    lines = {"scope": scope(changed, EVERYTHING + arguments.everything, DOCUMENTS + arguments.documents),
             "changed": " ".join(changed)}
    if {"targets", "tests"} & set(arguments.print):
        if not arguments.build_dir:
            parser.error("targets and tests need --build-dir")
        build_dir = root / arguments.build_dir
        model = Codemodel(build_dir)
        selected, build = selection(model, model.reached(changed), suites(build_dir))
        lines["targets"] = " ".join(build)
        lines["tests"] = " ".join(selected)
    for item in arguments.print:
        print(lines[item])
    return 0


if __name__ == "__main__":
    sys.exit(main())
