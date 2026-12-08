#!/usr/bin/env python3
"""The module review's list: every module, the leaves of the dependency tree first.

Usage: scripts/module-review.py [--repo DIR] [--all]

Prints the modules due a review, each with its path, its lines of code and tests, and what it depends
on: those with no record in docs/reviews/, and those whose files have changed since the commit their
record names. --all prints every module. --repo is the repository to list (default: this one), Jettison
or Manifest. How the review runs: docs/build-and-gates.md, "The module review".
"""

import argparse
import pathlib
import re
import subprocess
import sys

MODULE = re.compile(r"^(?:jettison|manifest)_add_module\((\w+)(.*?)^\)", re.MULTILINE | re.DOTALL)
CODE = {".cpp", ".h", ".comp", ".frag", ".vert", ".glsl", ".slang"}


def modules(root):
    """Each module's directory and the modules it depends on, by name."""
    found = {}
    for path in sorted((root / "source").rglob("CMakeLists.txt")):
        for name, body in MODULE.findall(path.read_text()):
            body = re.sub(r"#.*", "", body)
            depends = re.search(r"\bDEPENDS\b((?:\s+[a-z_0-9]+)*)", body)
            found[name] = (path.parent.relative_to(root), depends.group(1).split() if depends else [])
    return found


def ordered(found):
    """The names, each after everything it depends on, by depth and then by name."""
    depths = {}

    def depth(name, above=()):
        if name in above:
            sys.exit(f"module-review: {' -> '.join((*above, name))} is a cycle")
        if name not in depths:
            below = [depth(each, (*above, name)) for each in found[name][1] if each in found]
            depths[name] = 1 + max(below, default=-1)
        return depths[name]

    return sorted(found, key=lambda name: (depth(name), name))


def due(root, name, path):
    """Why the module is due a review, or None."""
    record = root / "docs" / "reviews" / f"{name}.md"
    commit = re.search(r"^Reviewed at `(\w+)`", record.read_text(), re.MULTILINE) if record.exists() else None
    if not commit:
        return "never reviewed"
    changed = subprocess.run(
        ["git", "-C", root, "diff", "--quiet", commit.group(1), "--", path], check=False).returncode
    return f"changed since {commit.group(1)}" if changed else None


def lines(root, path):
    """The module's lines of code, and of its tests."""
    count = [0, 0]
    for each in (root / path).rglob("*"):
        if each.suffix in CODE:
            count["tests" in each.relative_to(root / path).parts] += len(each.read_bytes().splitlines())
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repo", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parent.parent)
    parser.add_argument("--all", action="store_true")
    options = parser.parse_args()
    root = options.repo.resolve()
    found = modules(root)
    if not found:
        sys.exit(f"module-review: no modules in {root}")
    for name in ordered(found):
        path, depends = found[name]
        why = due(root, name, path)
        if why or options.all:
            code, tests = lines(root, path)
            print(f"{name}\t{path}\t{code}+{tests}\t{why or 'reviewed'}\t{' '.join(depends) or '-'}")


if __name__ == "__main__":
    main()
