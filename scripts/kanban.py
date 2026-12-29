#!/usr/bin/env python3
"""The kanban's cards (docs/kanban/README.md): check them, or move one.

Usage:
  scripts/kanban.py [--root R] check
  scripts/kanban.py [--root R] new <group> <title> <description> [--kind K] [--priority N] [--stage S] [--epic CARD]
  scripts/kanban.py [--root R] move <card> <stage> [--priority N]

--root is the repository whose kanban it is, this one by default: Manifest calls this script with its own.

check holds every card to the front matter definition in docs/kanban/card-front-matter.yaml (the
website's, copied), to its file name and folder, and to the cards its dependencies and references
name. new writes a card with the repository's next free ID (J numbers here, L numbers in Manifest),
listed under its epic's Cards when --epic names one. move takes a card by its file name, with or without the priority and ".md", to another stage
folder (00-epics to 03-done, or a short name: to-do, in-progress, done), setting completionDate on
the way into 03-done and clearing it on the way out; --priority renames it. Every Markdown link to it
in this repository and every card naming it follows, an epic's box for it is ticked once it is
done, and the other repository's files that link it are named.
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
CARD_NAME = re.compile(r"^p(\d)-([a-z]{2})-([a-z]{1,2}\d+[a-z]?)-([a-z0-9]+(?:-[a-z0-9]+)*)\.md$")
# Jettison numbers its items J01 on, Manifest its later tasks L01 on; each links the other.
REPOSITORIES = {"jettison": ("j", "manifest"), "manifest": ("l", "jettison")}
FRONT_MATTER = re.compile(r"^---\n(.*?)\n---\n", re.S)
LINK = re.compile(r"\]\(([^)\s]+)\)")


def card_paths(root):
    """Every file under the stages, as a path relative to root, less what git ignores: a program run from there
    may leave files of its own."""
    listed = subprocess.run(["git", "-C", root, "ls-files", "-z", "--cached", "--others", "--exclude-standard", "--",
                             *(f"{KANBAN}/{stage}" for stage in STAGES)], check=True, capture_output=True, text=True)
    return sorted(p for p in set(listed.stdout.split("\0")) if p and os.path.exists(os.path.join(root, p)))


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
        if path.count(os.sep) != 4:
            problems.append(f"{path}: not in a group's folder in its stage")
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


def repository(root):
    """The repository's ID prefix and the other repository, by its checkout's name (lanes included)."""
    name = os.path.basename(root).split(".")[0]
    if name not in REPOSITORIES:
        sys.exit(f"kanban: {root} is neither Jettison nor Manifest")
    return REPOSITORIES[name]


def slugify(text):
    return re.sub(r"[^a-z0-9]+", "-", re.sub(r"['`’]", "", text.lower())).strip("-")


def new(root, group, title, description, kind, priority, stage, epic):
    stage = STAGE_NAMES.get(stage, stage)
    if stage not in STAGES or (stage == "00-epics") != (kind == "ep"):
        sys.exit("kanban: an epic goes in 00-epics, and anything else in a stage")
    if kind not in KINDS or len(title) > 40 or len(description) > 50:
        sys.exit("kanban: a kind of the website's, a title of 40 characters at most and a description of 50")
    if not re.fullmatch(r"[a-z0-9]+(?:-[a-z0-9]+)*", group):
        sys.exit(f"kanban: group '{group}' is not a folder name")
    prefix = repository(root)[0]
    names = (CARD_NAME.match(os.path.basename(p)) for p in card_paths(root))
    numbers = [int(m.group(1)) for n in names if n and (m := re.match(rf"{prefix}(\d+)[a-z]?$", n.group(3)))]
    identity = f"{prefix}{max(numbers, default=0) + 1:02d}"
    name = f"p{priority}-{kind}-{identity}-{slugify(title)}"
    path = os.path.join(KANBAN, stage, group, name + ".md")
    references = " null"
    epic_path = None
    if epic:
        epic_path = resolve_card(root, epic)
        references = f"\n        - {os.path.basename(epic_path)[:-3]}"
    today = datetime.date.today().isoformat()
    title_yaml, description_yaml = (text.replace("'", "''") for text in (title, description))
    text = (f"---\ntitle: '{title_yaml}'\ndescription: '{description_yaml}'\ndate: '{today}'\n"
            f"author: Ivan Hawkes\nparams:\n    completionDate: {repr(today) if stage == '03-done' else 'null'}\n"
            f"    due: null\n    dependencies: null\n    references:{references}\n---\n\n{description}.\n\n"
            "<!--more-->\n\n## What remains\n\n## Why\n")
    os.makedirs(os.path.dirname(os.path.join(root, path)), exist_ok=True)
    with open(os.path.join(root, path), "x", encoding="utf-8") as f:
        f.write(text)
    if epic_path:
        with open(os.path.join(root, epic_path), encoding="utf-8") as f:
            epic_text = f.read().rstrip("\n")
        if "\n## Cards\n" not in epic_text:
            epic_text += "\n\n## Cards\n"
        link = os.path.relpath(path, os.path.dirname(epic_path))
        with open(os.path.join(root, epic_path), "w", encoding="utf-8") as f:
            f.write(f"{epic_text}\n- [ ] [{title}]({link})\n")
    print(path)
    return path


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
    other = repository(root)[1]  # before anything is written: a root of another name is refused whole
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
            text_from_new = relink_from(root, text, old, new)
            changed = relink(text_from_new, here, old, new)
        else:
            changed = relink(text, here, old, new)
        if stage == "03-done" and path.startswith(KANBAN):  # an epic's box for it, ticked
            link = re.escape(os.path.relpath(new, os.path.dirname(path)))
            changed = re.sub(rf"^- \[ \] (\[[^\]]*\]\({link}\))", r"- [x] \1", changed, flags=re.M)
        if old_name != new_name and path.startswith(KANBAN):
            changed = re.sub(rf"^(        - ){re.escape(old_name)}$", rf"\g<1>{new_name}", changed, flags=re.M)
        if changed != text:
            with open(os.path.join(root, path), "w", encoding="utf-8") as f:
                f.write(changed)
    sibling = os.path.join(os.path.dirname(root), other)
    if os.path.isdir(os.path.join(sibling, ".git")):
        hits = subprocess.run(["git", "-C", sibling, "grep", "-l", os.path.basename(old), "--", "*.md"],
                              capture_output=True, text=True).stdout.split()
        for hit in hits:
            print(f"{other}/{hit} links {os.path.basename(old)}: change it there to {new}")
    print(new)


def relink_from(root, text, old, new):
    """A moved card's own relative links, written from old's folder, rewritten from new's: from root, as
    one into the other repository would be taken for this one's when run from there."""
    def follow(match):
        target = match.group(1)
        path, _, fragment = target.partition("#")
        if not path or re.match(r"^[a-z]+:", path):
            return match.group(0)
        absolute = os.path.join(root, os.path.dirname(old), path)
        moved = os.path.relpath(absolute, os.path.join(root, os.path.dirname(new)))
        return f"]({moved}{'#' + fragment if fragment else ''})"
    return LINK.sub(follow, text)


def main():
    parser = argparse.ArgumentParser(description="The kanban's cards: check them, or move one.")
    parser.add_argument("--root", default=ROOT, help="the repository whose kanban it is")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("check")
    adding = sub.add_parser("new")
    adding.add_argument("group")
    adding.add_argument("title")
    adding.add_argument("description")
    adding.add_argument("--kind", default="ft", choices=KINDS)
    adding.add_argument("--priority", type=int, default=2, choices=range(10))
    adding.add_argument("--stage", default="to-do")
    adding.add_argument("--epic")
    moving = sub.add_parser("move")
    moving.add_argument("card")
    moving.add_argument("stage")
    moving.add_argument("--priority", type=int, choices=range(10))
    args = parser.parse_args()
    root = os.path.abspath(args.root)
    if args.command == "check":
        problems = check(root)
        for problem in problems:
            print(problem, file=sys.stderr)
        if problems:
            sys.exit(f"kanban: {len(problems)} problems in the cards")
        print(f"kanban: {len(card_paths(root))} cards checked")
    elif args.command == "new":
        new(root, args.group, args.title, args.description, args.kind, args.priority, args.stage, args.epic)
    else:
        move(root, args.card, args.stage, args.priority)


if __name__ == "__main__":
    main()
