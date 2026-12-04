#!/usr/bin/env python3
"""The kanban's cards (docs/kanban/README.md): check them, or move one.

Usage:
  scripts/kanban.py check
  scripts/kanban.py move <card> <stage> [--priority N]

check holds every card to the front matter definition in docs/kanban/card-front-matter.yaml (the
website's, copied), to its file name and folder, and to the cards its dependencies and references
name. move takes a card by its file name, with or without the priority and ".md", to another stage
folder (00-epics to 03-done, or a short name: to-do, in-progress, done), setting completionDate on
the way into 03-done and clearing it on the way out; --priority renames it. Every Markdown link to it
in this repository and every card naming it follows, and Manifest's files that link it are named.
"""

import argparse
import datetime
import os
import re
import subprocess
import sys

import jsonschema
import yaml

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
KANBAN = "docs/kanban"
STAGES = ("00-epics", "01-to-do", "02-in-progress", "03-done")
STAGE_NAMES = {"epics": "00-epics", "to-do": "01-to-do", "todo": "01-to-do", "in-progress": "02-in-progress",
               "done": "03-done"}
# The website's kinds (its technical specification's table).
KINDS = ("ac", "dl", "dp", "ep", "ft", "id", "is", "rl", "sf", "sp", "ts", "us")
CARD_NAME = re.compile(r"^p(\d)-([a-z]{2})-([a-z]{1,2}\d{2,}[a-z]?)-([a-z0-9]+(?:-[a-z0-9]+)*)\.md$")
FRONT_MATTER = re.compile(r"^---\n(.*?)\n---\n", re.S)
LINK = re.compile(r"\]\(([^)\s]+)\)")


def card_paths(root):
    """Every card, as a path relative to root: the Markdown files two folders under the kanban."""
    out = []
    for stage in STAGES:
        base = os.path.join(root, KANBAN, stage)
        if not os.path.isdir(base):
            continue
        for group in sorted(os.listdir(base)):
            for name in sorted(os.listdir(os.path.join(base, group))):
                out.append(os.path.join(KANBAN, stage, group, name))
    return out


def front_matter(text):
    match = FRONT_MATTER.match(text)
    return (yaml.safe_load(match.group(1)), match) if match else (None, None)


def dates_as_text(value):
    """YAML reads an unquoted date as a date; the definition wants its text."""
    if isinstance(value, dict):
        return {key: dates_as_text(item) for key, item in value.items()}
    if isinstance(value, list):
        return [dates_as_text(item) for item in value]
    return value.isoformat() if isinstance(value, datetime.date) else value


def check(root):
    with open(os.path.join(root, KANBAN, "card-front-matter.yaml"), encoding="utf-8") as f:
        definition = yaml.safe_load(f)
    validator = jsonschema.Draft202012Validator(
        {**definition, "$ref": "#/kanban-card"}, format_checker=jsonschema.FormatChecker())
    problems, names, seen, links = [], set(), {}, []
    for path in card_paths(root):
        stage, name = path.split(os.sep)[2], os.path.basename(path)
        match = CARD_NAME.match(name)
        if not match:
            problems.append(f"{path}: not named p<priority>-<kind>-<id>-<slug>.md")
            continue
        kind = match.group(2)
        if kind not in KINDS:
            problems.append(f"{path}: kind '{kind}' is not one of {', '.join(KINDS)}")
        if (kind == "ep") != (stage == "00-epics"):
            problems.append(f"{path}: an epic belongs in 00-epics, and only an epic")
        identity = name[3:]
        if identity in seen:
            problems.append(f"{path}: the same card as {seen[identity]}, but for its priority")
        seen[identity] = path
        names.add(name[:-3])
        with open(os.path.join(root, path), encoding="utf-8") as f:
            data, _ = front_matter(f.read())
        data = dates_as_text(data)
        if not isinstance(data, dict):
            problems.append(f"{path}: no front matter")
            continue
        for error in validator.iter_errors(data):
            problems.append(f"{path}: {'/'.join(map(str, error.path)) or '/'}: {error.message}")
        params = data.get("params")
        params = params if isinstance(params, dict) else {}
        done = params.get("completionDate")
        if stage == "03-done" and not done:
            problems.append(f"{path}: done, with no completionDate")
        if stage in ("01-to-do", "02-in-progress") and done:
            problems.append(f"{path}: open, with a completionDate")
        for key in ("dependencies", "references"):
            links.extend((path, key, other) for other in params.get(key) or [])
    for path, key, other in links:
        if other not in names:
            problems.append(f"{path}: {key} names '{other}', which is no card")
    return problems


def resolve_card(root, given):
    given = os.path.basename(given).removesuffix(".md")
    found = [p for p in card_paths(root)
             if given in (os.path.basename(p)[:-3], os.path.basename(p)[3:-3])]
    if len(found) != 1:
        sys.exit(f"kanban: '{given}' names {len(found)} cards")
    return found[0]


def tracked_markdown(root):
    out = subprocess.run(["git", "-C", root, "ls-files", "*.md"], check=True, capture_output=True, text=True)
    return [p for p in out.stdout.splitlines() if os.path.exists(os.path.join(root, p))]


def relink(text, here, old, new):
    """text, a file at here, with each link to old (paths relative to the repository) now to new."""
    def follow(match):
        target = match.group(1)
        path, _, fragment = target.partition("#")
        if not path or re.match(r"^[a-z]+:", path):
            return match.group(0)
        if os.path.normpath(os.path.join(os.path.dirname(here), path)) != old:
            return match.group(0)
        moved = os.path.relpath(new, os.path.dirname(here))
        return f"]({moved}{'#' + fragment if fragment else ''})"
    return LINK.sub(follow, text)


def move(root, given, stage, priority):
    stage = STAGE_NAMES.get(stage, stage)
    if stage not in STAGES:
        sys.exit(f"kanban: no stage '{stage}'")
    old = resolve_card(root, given)
    group, name = old.split(os.sep)[3], os.path.basename(old)
    if (stage == "00-epics") != (name.split("-")[1] == "ep"):
        sys.exit("kanban: an epic stays in 00-epics, and only an epic goes there")
    if priority is not None:
        name = f"p{priority}{name[2:]}"
    new = os.path.join(KANBAN, stage, group, name)
    if new == old:
        sys.exit("kanban: the card is there already")
    os.makedirs(os.path.dirname(os.path.join(root, new)), exist_ok=True)
    subprocess.run(["git", "-C", root, "mv", old, new], check=True)

    with open(os.path.join(root, new), encoding="utf-8") as f:
        text = f.read()
    if stage == "03-done" and re.search(r"^    completionDate: null$", text, re.M):
        today = datetime.date.today().isoformat()
        text = re.sub(r"^    completionDate: null$", f"    completionDate: '{today}'", text, count=1, flags=re.M)
    elif stage in ("01-to-do", "02-in-progress"):
        text = re.sub(r"^    completionDate: .*$", "    completionDate: null", text, count=1, flags=re.M)
    with open(os.path.join(root, new), "w", encoding="utf-8") as f:
        f.write(text)

    old_name, new_name = os.path.basename(old)[:-3], name[:-3]
    for path in tracked_markdown(root):
        with open(os.path.join(root, path), encoding="utf-8") as f:
            text = f.read()
        here = new if path in (old, new) else path
        if path == new:  # its own links were written from where it was
            text_from_new = relink_from(text, old, new)
            changed = relink(text_from_new, here, old, new)
        else:
            changed = relink(text, here, old, new)
        if old_name != new_name and path.startswith(KANBAN):
            changed = re.sub(rf"^(        - ){re.escape(old_name)}$", rf"\g<1>{new_name}", changed, flags=re.M)
        if changed != text:
            with open(os.path.join(root, path), "w", encoding="utf-8") as f:
                f.write(changed)
    manifest = os.path.join(os.path.dirname(root), "manifest")
    if os.path.isdir(os.path.join(manifest, ".git")):
        hits = subprocess.run(["git", "-C", manifest, "grep", "-l", os.path.basename(old), "--", "*.md"],
                              capture_output=True, text=True).stdout.split()
        for hit in hits:
            print(f"manifest/{hit} links {os.path.basename(old)}: change it there to {new}")
    print(new)


def relink_from(text, old, new):
    """A moved card's own relative links, written from old's folder, rewritten from new's."""
    def follow(match):
        target = match.group(1)
        path, _, fragment = target.partition("#")
        if not path or re.match(r"^[a-z]+:", path):
            return match.group(0)
        absolute = os.path.normpath(os.path.join(os.path.dirname(old), path))
        moved = os.path.relpath(absolute, os.path.dirname(new))
        return f"]({moved}{'#' + fragment if fragment else ''})"
    return LINK.sub(follow, text)


def main():
    parser = argparse.ArgumentParser(description="The kanban's cards: check them, or move one.")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("check")
    moving = sub.add_parser("move")
    moving.add_argument("card")
    moving.add_argument("stage")
    moving.add_argument("--priority", type=int, choices=range(10))
    args = parser.parse_args()
    if args.command == "check":
        problems = check(ROOT)
        for problem in problems:
            print(problem, file=sys.stderr)
        if problems:
            sys.exit(f"kanban: {len(problems)} problems in the cards")
        print(f"kanban: {len(card_paths(ROOT))} cards checked")
    else:
        move(ROOT, args.card, args.stage, args.priority)


if __name__ == "__main__":
    main()
