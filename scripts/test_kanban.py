"""scripts/kanban.py's check and move, on a kanban of three cards in a repository of its own."""

import os
import shutil
import subprocess

import kanban

HERE = os.path.dirname(os.path.abspath(__file__))


def card(title, done=None, dependencies=None, body=""):
    deps = "".join(f"\n        - {name}" for name in dependencies) if dependencies else " null"
    return (f"---\ntitle: '{title}'\ndescription: 'A card'\ndate: '2026-12-01'\nauthor: Ivan Hawkes\n"
            f"params:\n    completionDate: {repr(done) if done else 'null'}\n    due: null\n"
            f"    dependencies:{deps}\n    references: null\n---\n\nA card.\n\n<!--more-->\n{body}")


def make(root, files):
    for path, text in files.items():
        os.makedirs(os.path.dirname(os.path.join(root, path)), exist_ok=True)
        with open(os.path.join(root, path), "w", encoding="utf-8") as f:
            f.write(text)
    shutil.copy(os.path.join(HERE, "..", "docs", "kanban", "card-front-matter.yaml"),
                os.path.join(root, "docs", "kanban"))
    subprocess.run(["git", "init", "-q", root], check=True)
    subprocess.run(["git", "-C", root, "add", "."], check=True)


def read(root, path):
    with open(os.path.join(root, path), encoding="utf-8") as f:
        return f.read()


FIRST = "docs/kanban/01-to-do/render/p3-ft-j01-first.md"
SECOND = "docs/kanban/03-done/render/p2-ft-j02-second.md"


def kanban_of_three(root):
    make(root, {
        FIRST: card("First", body="\nSee [the guide](../../../guide.md#start) and [second](../../03-done/render/p2-ft-j02-second.md).\n"),
        SECOND: card("Second", done="2026-11-30", dependencies=["p3-ft-j01-first"]),
        "docs/guide.md": "# Guide\n\n## Start\n\n[First](kanban/01-to-do/render/p3-ft-j01-first.md#more), [web](https://example.com).\n",
    })


def jettison(tmp_path):
    """A repository named as Jettison's checkout is, so its IDs are J numbers."""
    root = tmp_path / "jettison"
    root.mkdir()
    return str(root)


def test_a_sound_kanban_passes(tmp_path):
    root = jettison(tmp_path)
    kanban_of_three(root)
    assert kanban.check(root) == []


def test_each_fault_is_named(tmp_path):
    root = jettison(tmp_path)
    kanban_of_three(root)
    make(root, {
        "docs/kanban/01-to-do/render/p3-ft-j03-long.md": card("A title much longer than forty characters in all"),
        "docs/kanban/01-to-do/render/p3-ft-j04-early.md": card("Early", done="2026-11-01"),
        "docs/kanban/03-done/render/p3-ft-j05-late.md": card("Late"),
        "docs/kanban/01-to-do/render/p3-ep-j06-epic.md": card("Epic"),
        "docs/kanban/01-to-do/render/p3-ft-j07-lost.md": card("Lost", dependencies=["p3-ft-j99-none"]),
        "docs/kanban/01-to-do/render/p4-ft-j01-first.md": card("First again"),
        "docs/kanban/01-to-do/render/first.md": card("Unnamed"),
    })
    problems = "\n".join(kanban.check(root))
    for expected in ("j03-long.md: title", "j04-early.md: open, with a completionDate",
                     "j05-late.md: done, with no completionDate", "j06-epic.md: an epic belongs",
                     "names 'p3-ft-j99-none', which is no card", "p4-ft-j01-first.md: the same card",
                     "first.md: not named"):
        assert expected in problems


def test_a_file_git_ignores_is_no_card(tmp_path):
    root = jettison(tmp_path)
    kanban_of_three(root)
    make(root, {".gitignore": "imgui.ini\n"})
    stage = os.path.join(root, "docs", "kanban", "01-to-do")
    for folder in (stage, os.path.join(stage, "render")):
        with open(os.path.join(folder, "imgui.ini"), "w", encoding="utf-8") as f:
            f.write("[Window]\n")
    assert kanban.check(root) == []
    with open(os.path.join(stage, "p3-ft-j03-loose.md"), "w", encoding="utf-8") as f:
        f.write(card("Loose"))
    assert kanban.check(root) == ["docs/kanban/01-to-do/p3-ft-j03-loose.md: not in a group's folder in its stage"]


def test_a_move_carries_its_links(tmp_path):
    root = jettison(tmp_path)
    kanban_of_three(root)
    kanban.move(root, "ft-j01-first", "done", 2)
    moved = "docs/kanban/03-done/render/p2-ft-j01-first.md"
    assert not os.path.exists(os.path.join(root, FIRST))
    text = read(root, moved)
    assert "    completionDate: '" in text
    assert "[the guide](../../../guide.md#start)" in text
    assert "[second](p2-ft-j02-second.md)" in text
    assert "[First](kanban/03-done/render/p2-ft-j01-first.md#more)" in read(root, "docs/guide.md")
    assert "        - p2-ft-j01-first\n" in read(root, SECOND)
    assert kanban.check(root) == []
    kanban.move(root, "p2-ft-j01-first", "to-do", None)
    assert "    completionDate: null" in read(root, "docs/kanban/01-to-do/render/p2-ft-j01-first.md")


def test_a_move_keeps_links_into_the_other_repository_run_from_there(tmp_path, monkeypatch):
    here = jettison(tmp_path)
    kanban_of_three(here)
    root = str(tmp_path / "manifest")
    os.mkdir(root)
    link = "](../../../../../jettison/docs/guide.md#start)"
    first = "docs/kanban/01-to-do/render/p3-ft-l01-first.md"
    make(root, {first: card("First", body=f"\nSee [the guide{link}.\n")})
    monkeypatch.chdir(here)
    kanban.move(root, "ft-l01-first", "to-do", 4)
    assert link in read(root, first.replace("p3-", "p4-"))


def test_a_new_card_takes_the_next_number_and_joins_its_epic(tmp_path):
    root = jettison(tmp_path)
    kanban_of_three(root)
    make(root, {"docs/kanban/00-epics/render/p3-ep-j09-epic.md": card("Epic", body="\n## Cards\n")})
    path = kanban.new(root, "render", "Third's title", "What it is", "ft", 4, "to-do", "ep-j09-epic")
    assert path == "docs/kanban/01-to-do/render/p4-ft-j10-thirds-title.md"
    assert "        - p3-ep-j09-epic\n" in read(root, path)
    epic = "docs/kanban/00-epics/render/p3-ep-j09-epic.md"
    assert "- [ ] [Third's title](../../01-to-do/render/p4-ft-j10-thirds-title.md)" in read(root, epic)
    subprocess.run(["git", "-C", root, "add", "."], check=True)
    assert kanban.check(root) == []
    kanban.move(root, "ft-j10-thirds-title", "done", None)
    assert "- [x] [Third's title](../../03-done/render/p4-ft-j10-thirds-title.md)" in read(root, epic)


def test_another_repository_is_checked_by_its_root(tmp_path):
    root = jettison(tmp_path)
    kanban_of_three(root)
    run = subprocess.run(["python3", os.path.join(HERE, "kanban.py"), "--root", root, "check"],
                         capture_output=True, text=True)
    assert run.returncode == 0, run.stderr
    assert run.stdout == "kanban: 2 cards checked\n"


def test_a_move_in_a_root_of_another_name_is_refused_before_it_writes(tmp_path):
    root = str(tmp_path / "checkout")
    os.mkdir(root)
    kanban_of_three(root)
    staged = subprocess.run(["git", "-C", root, "status", "--short"], capture_output=True, text=True).stdout
    run = subprocess.run(["python3", os.path.join(HERE, "kanban.py"), "--root", root, "move", "ft-j01-first", "done"],
                         capture_output=True, text=True)
    assert run.returncode != 0 and "neither Jettison nor Manifest" in run.stderr
    assert subprocess.run(["git", "-C", root, "status", "--short"], capture_output=True, text=True).stdout == staged
    assert os.path.exists(os.path.join(root, FIRST))
    assert "completionDate: null" in read(root, FIRST)
