"""scripts/affected.py: what a change reaches, over a small codemodel of its own and a repository of its own."""

import json
import subprocess

import affected


def codemodel(tmp_path, targets, directories):
    """A source tree with a CMakeLists.txt per directory, and a build tree answering the file API with these
    targets (name: type, dependencies, sources, artifact, definitions with {source} and {build} given) and
    directories (source path: target names)."""
    source = tmp_path / "repo"
    build = source / "build"
    reply = build / ".cmake" / "api" / "v1" / "reply"
    reply.mkdir(parents=True)
    names = list(targets)
    for directory in directories:
        (source / directory).mkdir(parents=True, exist_ok=True)
        (source / directory / "CMakeLists.txt").write_text("")
    entries = []
    for name, (kind, dependencies, sources, artifact, *definitions) in targets.items():
        target = {"name": name, "type": kind, "dependencies": [{"id": f"{d}::@1"} for d in dependencies],
                  "sources": [{"path": path} for path in sources],
                  "compileGroups": [{"defines": [{"define": d.format(source=source, build=build)}
                                                 for d in definitions]}]}
        if artifact:
            target["artifacts"] = [{"path": artifact}]
        (reply / f"target-{name}.json").write_text(json.dumps(target))
        entries.append({"name": name, "jsonFile": f"target-{name}.json"})
    model = {"paths": {"source": str(source), "build": str(build)}, "configurations": [{
        "targets": entries,
        "directories": [{"source": d, "build": d, "targetIndexes": [names.index(n) for n in held]}
                        for d, held in directories.items()]}]}
    (reply / "codemodel-v2-1.json").write_text(json.dumps(model))
    (reply / "index-1.json").write_text(json.dumps({"objects": [{"kind": "codemodel", "jsonFile": "codemodel-v2-1.json"}]}))
    return affected.Codemodel(build)


def engine(tmp_path):
    """Two modules, b on a, a tool on neither, and a module this tree did not add (c)."""
    targets = {
        "a": ("STATIC_LIBRARY", [], ["src/a/a.cpp", "src/a/include/a.h"], "src/a/liba.a"),
        "a_tests": ("EXECUTABLE", ["a"], ["src/a/tests/a_tests.cpp"], "src/a/a_tests"),
        "b": ("STATIC_LIBRARY", ["a"], ["src/b/b.cpp"], "src/b/libb.a"),
        "b_tests": ("EXECUTABLE", ["a", "b"], ["src/b/tests/b_tests.cpp"], "src/b/b_tests"),
        "b_modules": ("UTILITY", [], [], None),
        "tool": ("EXECUTABLE", [], ["src/tool/tool.cpp"], "src/tool/tool"),
        "warnings": ("INTERFACE_LIBRARY", [], [], None),
        # Content a target of its own writes from the source's content directory with the tool, and a suite
        # told where both are.
        "content": ("UTILITY", ["tool"], [], None),
        "c_tests": ("EXECUTABLE", [], ["src/d/tests.cpp"], "src/d/c_tests", 'CONTENT="{source}/src/content"',
                    'COOKED="{build}/src/content/cooked"', "PLAIN=1"),
    }
    directories = {".": ["warnings"], "src": [], "src/a": ["a", "a_tests"], "src/b": ["b", "b_tests", "b_modules"],
                   "src/tool": ["tool"], "src/c": [], "src/content": ["content"], "src/d": ["c_tests"]}
    model = codemodel(tmp_path, targets, directories)
    del model.directories["src/c"]
    return model


def suite(model, name, executable, directory):
    return {"name": name, "command": [str(model.build / executable)],
            "properties": [{"name": "WORKING_DIRECTORY", "value": str(model.build / directory)}]}


def test_the_patterns_decide_what_reaches_everything_and_what_is_documents():
    everything, documents = affected.EVERYTHING + ["source/external/*"], affected.DOCUMENTS
    assert affected.scope(["CMakeLists.txt", "docs/a.md"], everything, documents).startswith("everything")
    assert affected.scope(["src/a/CMakeLists.txt", "docs/a.md"], everything, documents) == "some"
    assert affected.scope(["source/external/x/y.c"], everything, documents).startswith("everything")
    assert affected.scope(["docs/a.md", "README.md", "scripts/ci.sh", "devenv.nix"], everything, documents) == "documents"
    assert affected.scope(["docs/a.md", "src/a/a.cpp"], everything, documents) == "some"


def test_a_source_reaches_its_target_and_every_dependent(tmp_path):
    model = engine(tmp_path)
    assert model.reached(["src/a/a.cpp"]) == {"a", "a_tests", "b", "b_tests"}
    assert model.reached(["src/b/b.cpp"]) == {"b", "b_tests"}


def test_a_file_no_target_lists_is_its_directorys(tmp_path):
    model = engine(tmp_path)
    # A header not in the file set, and a test's data, under the module's directory.
    assert model.targets_of("src/a/include/extra.h") == {"a", "a_tests"}
    assert model.targets_of("src/b/tests/data/x.yaml") == {"b", "b_tests", "b_modules"}
    # A module this tree left out, and the top-level directory, hold nothing of this tree's.
    assert model.targets_of("src/c/c.cpp") == set()
    assert model.targets_of("README.txt") == set()
    assert model.reached(["src/c/c.cpp", "docs/a.md"]) == set()


def test_a_directorys_build_file_reaches_its_targets_and_those_beneath(tmp_path):
    model = engine(tmp_path)
    assert model.reached(["src/b/CMakeLists.txt"]) == {"b", "b_tests", "b_modules"}
    assert model.reached(["src/a/CMakeLists.txt"]) == {"a", "a_tests", "b", "b_tests"}
    assert model.reached(["src/CMakeLists.txt"]) == set(model.targets) - {"warnings"}


def test_a_build_files_comments_reach_nothing():
    assert affected.words_alone("src/a/CMakeLists.txt", "# one\nadd(a)\n", "# two\n\nadd(a)\n")
    assert not affected.words_alone("src/a/CMakeLists.txt", "# one\nadd(a)\n", "# one\nadd(b)\n")
    assert not affected.words_alone("src/a/a.cpp", "# if 0\n", "# if 1\n")


def test_the_views_a_change_touches_are_drawn_and_a_share_of_the_rest():
    before = "# words\n" + "".join(f"v{i} --scene $CONTENT/scene/s{i}.yaml\n" for i in range(10))
    now = before.replace("s3.yaml", "s3.yaml --more") + "new --scene $CONTENT/scene/new.yaml\n"
    changed = ["source/test/content/scene/s6.yaml", "source/test/frames/v8.png", "src/a.cpp"]
    assert affected.views_due(now, before, changed, 0) == ["v0", "v3", "v5", "v6", "v8", "new"]
    drawn = set().union(*(affected.views_due(now, now, [], turn) for turn in range(affected.VIEWS_SHARE)))
    assert len(drawn) == 11, "every view has its turn"


def test_a_path_a_target_is_told_of_is_what_it_reads(tmp_path):
    model = engine(tmp_path)
    # Under a source path: the content's own file is the suite's too.
    assert model.reached(["src/content/scene.yaml"]) == {"content", "c_tests"}
    # In the build tree: the suite depends on what writes there, and so on what that is made with.
    assert model.reached(["src/tool/tool.cpp"]) == {"tool", "content", "c_tests"}
    assert model.reached(["src/contented.txt"]) == set()


def test_the_suites_reached_run_and_their_directorys_targets_build(tmp_path):
    model = engine(tmp_path)
    tests = [suite(model, "a", "src/a/a_tests", "src/a"), suite(model, "b", "src/b/b_tests", "src/b"),
             # A suite whose command is a script, not a target, registered where no target is.
             {"name": "words", "command": ["/bin/cmake", "-P", "x.cmake"],
              "properties": [{"name": "WORKING_DIRECTORY", "value": str(model.build / "src")}]}]
    selected, build = affected.selection(model, model.reached(["src/b/b.cpp"]), tests)
    assert selected == ["b", "words"]
    assert build == ["b", "b_modules", "b_tests"]
    selected, build = affected.selection(model, model.reached(["src/a/a.cpp"]), tests)
    assert selected == ["a", "b", "words"]
    assert "warnings" not in build
    assert affected.selection(model, model.reached(["docs/a.md"]), tests) == ([], [])


def test_the_files_changed_are_those_between_two_trees(tmp_path):
    root = tmp_path / "repo"
    root.mkdir()

    def git(*arguments):
        return subprocess.run(["git", "-C", str(root), *arguments], capture_output=True, text=True,
                              check=True).stdout.strip()

    git("init", "-q")
    (root / "kept.txt").write_text("kept\n")
    (root / "old.txt").write_text("old\n")
    git("add", "-A")
    base = git("write-tree")
    (root / "old.txt").rename(root / "new.txt")
    (root / "kept.txt").write_text("changed\n")
    git("add", "-A")
    head = git("write-tree")
    assert affected.changed_files(root, base, head) == ["kept.txt", "new.txt", "old.txt"]
