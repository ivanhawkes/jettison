// Groups (docs/scene.md, "Groups"): a scene's placements given their parts, changed, saved, added and
// taken away as it runs, and changed in place as their files are.

#include <jettison/scene/Components.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/SceneSystems.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <jettison/animation/ClipFile.h>
#include <jettison/animation/Components.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/Log.h>
#include <jettison/jobs/IoWorker.h>
#include <jettison/resource/ResourceManager.h>
#include <jettison/serialise/Archive.h>
#include <jettison/test/LogCapture.h>
#include <jettison/test/Scratch.h>
#include <jettison/vfs/FileSystem.h>

using namespace Jettison;
using namespace Jettison::Scene;

namespace
{
// A lamp of four parts, its arm turned by a clip and its sparks at rest in its arm's frame.
constexpr const char *kLamp = R"(version: 3
entities:
  - id: stand
    mesh: {shape: cylinder, color: [0.2, 0.2, 0.2]}
  - id: arm
    parent: stand
    transform:
      translation: [0, 2, 0]
    transformAnimation: {axis: [0, 1, 0], speed: 0.5}
  - id: bulb
    parent: arm
    transform:
      translation: [0, 0, 1]
    light: {range: 6, color: [1, 0.5, 0.25]}
    clip:
      file: animations/nod.clip.yaml
      name: nod
      nodes: [{node: head, entity: arm}, {node: self, entity: bulb}]
  - id: sparks
    parent: bulb
    particles: {rate: 5, frame: arm}
)";

constexpr const char *kTwoLamps = R"(version: 3
entities:
  - id: near
    group: groups/lamp.yaml
  - id: far
    transform:
      translation: [10, 0, 0]
    group: groups/lamp.yaml
    changes:
      - entities: !merge=id
          - id: bulb
            light: {range: 9}
          - {id: arm, transformAnimation: ~}
)";


// The mounts of a game's content and of a mod over it, and a scene that reads them.
struct Fixture
{
	Fixture()
	{
		scratch.Put("base/groups/lamp.yaml", kLamp);
		scratch.Put("mod/mod.yaml", "version: 1\n");
		files.AddMount({"base", scratch.Path("base")});
		files.AddMount({"mod:a", scratch.Path("mod")});
		Animation::RegisterRigLoader(resources);
		Animation::RegisterClipFileLoader(resources);
	}


	entt::entity At(std::string_view id)
	{
		return FindById(scene.Registry(), id);
	}


	template <typename Component> const Component &Get(std::string_view id)
	{
		const entt::entity entity = At(id);
		INFO(id);
		REQUIRE(entity != entt::null);
		const auto *pComponent = scene.Registry().try_get<Component>(entity);
		REQUIRE(pComponent != nullptr);
		return *pComponent;
	}


	// Every id in the scene that an entity has.
	std::size_t Count() const
	{
		return scene.Registry().view<const SceneEntityId>().size();
	}


	// A scene of one placement of the group given, which is refused for that reason and leaves nothing.
	void Refuses(const std::string &group, const std::string &reason)
	{
		scratch.Put("base/groups/bad.yaml", "version: 3\nentities:\n" + group);
		CHECK_THROWS_WITH_AS(
		    scene.LoadText("version: 3\nentities:\n  - {id: x, group: groups/bad.yaml}\n"),
		    doctest::Contains(reason.c_str()), std::runtime_error);
		CHECK(Count() == 0);
	}

	Test::Scratch scratch{"scene-groups"};
	Vfs::FileSystem files;
	Jobs::IoWorker worker;
	Resource::ResourceManager resources{files, worker, {.hotReload = false, .pollInterval = {}}};
	Jettison::Scene::Scene scene{&resources};
	SceneUpdateSystem update{&resources};
};


std::string Placed(const std::string &fields)
{
	return "version: 3\nentities:\n  - id: x\n    group: groups/lamp.yaml\n" + fields;
}
} // namespace


TEST_CASE("Groups: a placement has its group's parts under it, each name in them kept inside")
{
	Fixture fixture;
	fixture.scene.LoadText(kTwoLamps);
	CHECK(fixture.Count() == 10);
	const entt::registry &registry = fixture.scene.Registry();
	for (const std::string lamp : {"near", "far"})
	{
		CHECK(fixture.Get<ParentComponent>(lamp + "/stand").entity == fixture.At(lamp));
		CHECK(fixture.Get<ParentComponent>(lamp + "/bulb").entity == fixture.At(lamp + "/arm"));
		CHECK(
		    fixture.Get<ParticleEmitterComponent>(lamp + "/sparks").frame == fixture.At(lamp + "/arm"));
		const auto &nodes = fixture.Get<ClipPlayerComponent>(lamp + "/bulb").nodes;
		REQUIRE(nodes.size() == 2);
		CHECK(nodes[0].entity == fixture.At(lamp + "/arm"));
		CHECK(nodes[1].entity == fixture.At(lamp + "/bulb"));
		CHECK(fixture.Get<GroupPartComponent>(lamp + "/bulb").placement == fixture.At(lamp));
	}
	CHECK(fixture.Get<LightComponent>("near/bulb").range == 6.0f);
	CHECK(fixture.Get<LightComponent>("far/bulb").range == 9.0f);
	CHECK(fixture.Get<LightComponent>("far/bulb").color.g == 0.5f);
	CHECK(registry.all_of<Animation::RotationAnimationComponent>(fixture.At("near/arm")));
	CHECK_FALSE(registry.all_of<Animation::RotationAnimationComponent>(fixture.At("far/arm")));

	fixture.update.Update(fixture.scene.Registry(), 0.0f);
	CHECK(
	    fixture.Get<WorldTransformComponent>("far/bulb").matrix[3] == glm::dvec4{10.0, 2.0, 1.0, 1.0});
}


TEST_CASE("Groups: a saved scene has the placements and their changes, and never a part")
{
	Fixture fixture;
	fixture.scene.LoadText(std::string{kTwoLamps} + R"(  - id: moth
    parent: near/bulb
    particles: {frame: far/bulb}
)");
	const std::string saved = fixture.scene.SaveText();
	CHECK(saved.find("id: near/") == std::string::npos);
	CHECK(saved.find("cylinder") == std::string::npos);
	CHECK(saved.find("parent: near/bulb") != std::string::npos);
	CHECK(saved.find("- entities: !merge=id") != std::string::npos);
	CHECK(saved.find("light: {range: 9}") != std::string::npos);
	CHECK(saved.find("{id: arm, transformAnimation: ~}") != std::string::npos);

	fixture.update.Update(fixture.scene.Registry(), 0.1f);
	CHECK(fixture.scene.SaveText() == saved);
	fixture.scene.LoadText(saved);
	CHECK(fixture.scene.SaveText() == saved);
	CHECK(fixture.Count() == 11);
	CHECK(fixture.Get<ParentComponent>("moth").entity == fixture.At("near/bulb"));
	CHECK(fixture.Get<LightComponent>("far/bulb").range == 9.0f);
}


TEST_CASE("Groups: a mod patches a group everywhere, and one placement of it over that")
{
	Fixture fixture;
	fixture.scratch.Put("base/scene/main.yaml", kTwoLamps);
	fixture.scratch.Put("mod/groups/lamp.patch.yaml", R"(version: 3
entities: !merge=id
  - id: bulb
    light: {range: 7, color: [0, 0, 1]}
)");
	fixture.scratch.Put("mod/scene/main.patch.yaml", R"(version: 3
entities: !merge=id
  - id: near
    changes: !append
      - entities: !remove=id [sparks]
  - id: far
    changes: !append
      - entities: !merge=id
          - {id: stand, mesh: ~}
  - id: third
    group: groups/lamp.yaml
    changes:
      - entities: !merge=id
          - {id: bulb, light: {range: 3}}
)");
	REQUIRE(fixture.scene.Load(fixture.files, "scene/main.yaml"));
	CHECK(fixture.Get<LightComponent>("near/bulb").range == 7.0f);
	CHECK(fixture.Get<LightComponent>("far/bulb").range == 9.0f);
	CHECK(fixture.Get<LightComponent>("far/bulb").color.b == 1.0f);
	CHECK(fixture.Get<LightComponent>("third/bulb").range == 3.0f);
	CHECK(fixture.At("near/sparks") == entt::null);
	CHECK(fixture.At("far/sparks") != entt::null);
	const entt::registry &registry = fixture.scene.Registry();
	CHECK(registry.all_of<MeshComponent>(fixture.At("near/stand")));
	CHECK_FALSE(registry.all_of<MeshComponent>(fixture.At("far/stand")));
}


TEST_CASE("Groups: a group in a group is placed whole, changed through it, and refused in itself")
{
	Fixture fixture;
	fixture.scratch.Put("base/groups/desk.yaml", R"(version: 3
entities:
  - id: top
  - id: left
    parent: top
    group: groups/lamp.yaml
  - id: right
    parent: top
    group: groups/lamp.yaml
  - id: note
    parent: left/arm
)");
	fixture.scene.LoadText(R"(version: 3
entities:
  - id: a
    group: groups/desk.yaml
    changes:
      - entities: !merge=id
          - id: left
            changes: !append
              - entities: !merge=id
                  - {id: bulb, light: {range: 2}}
  - id: b
    group: groups/desk.yaml
)");
	CHECK(fixture.Count() == 26);
	CHECK(fixture.Get<LightComponent>("a/left/bulb").range == 2.0f);
	CHECK(fixture.Get<LightComponent>("a/right/bulb").range == 6.0f);
	CHECK(fixture.Get<LightComponent>("b/left/bulb").range == 6.0f);
	CHECK(fixture.Get<ParentComponent>("a/note").entity == fixture.At("a/left/arm"));
	CHECK(fixture.Get<ParticleEmitterComponent>("b/right/sparks").frame == fixture.At("b/right/arm"));
	CHECK(fixture.Get<GroupPartComponent>("a/left/bulb").placement == fixture.At("a"));
	const std::string saved = fixture.scene.SaveText();
	CHECK(saved.find("a/") == std::string::npos);
	fixture.scene.LoadText(saved);
	CHECK(fixture.scene.SaveText() == saved);

	fixture.scratch.Put(
	    "base/groups/one.yaml", "version: 3\nentities: [{id: r, group: groups/two.yaml}]\n");
	fixture.scratch.Put(
	    "base/groups/two.yaml", "version: 3\nentities: [{id: r, group: groups/one.yaml}]\n");
	CHECK_THROWS_WITH_AS(
	    fixture.scene.LoadText("version: 3\nentities: [{id: x, group: groups/one.yaml}]\n"),
	    doctest::Contains("groups/one.yaml -> groups/two.yaml -> groups/one.yaml"), std::runtime_error);
}


TEST_CASE("Groups: what a group may not have is refused, naming the group, the placement and why")
{
	Fixture fixture;
	fixture.Refuses("  - {id: r, sun: {}}\n", "Group 'groups/bad.yaml' placed as 'x': 'r' has a sun");
	fixture.Refuses("  - {id: r, sky: {}}\n", "a sky");
	fixture.Refuses("  - {id: r, haze: {}}\n", "a haze");
	fixture.Refuses("  - {id: r, grade: {lut: grades/a.cube}}\n", "a colour grade");
	fixture.Refuses("  - {id: r, exposure: {value: 9}}\n", "an exposure");
	fixture.Refuses("  - {id: r, camera: {active: true}}\n", "the active camera");
	fixture.Refuses("  - id: r\n  - id: s\n", "it has 2 entities with no parent");
	fixture.Refuses("  []\n", "it has 0 entities with no parent");
	fixture.Refuses("  - id: r\n  - {id: s, parent: outside}\n", "Invalid parent 'outside'");
	fixture.Refuses("  - id: r/s\n", "'r/s' has a '/' in its id");
	fixture.Refuses("  - {id: r, lamp: 1}\n", "groups/bad.yaml in 'base'");
	fixture.Refuses("  - {id: r, group: groups/none.yaml}\n", "placed as 'r': no mount has it");
	fixture.Refuses("  - {id: r, group: ../lamp.yaml}\n", "not a virtual path");

	const auto refuses = [&](const std::string &scene, const char *reason)
	{
		CHECK_THROWS_WITH_AS(
		    fixture.scene.LoadText(scene), doctest::Contains(reason), std::runtime_error);
	};
	refuses(Placed("  - id: x/bulb\n"), "a placement changes its parts by its 'changes'");
	refuses("version: 3\nentities:\n  - {id: x, changes: []}\n", "no group to change");
	refuses(Placed("    changes: [3]\n"), "the changes of 'x'");
	refuses(Placed("    changes:\n      - {version: 2}\n"), "version 2");
	refuses(
	    Placed("    changes:\n      - entities: !merge=id\n          - {id: bulb, lite: 1}\n"),
	    "no saved field 'lite' (line 7)");
	refuses(Placed("    changes:\n      - entities: !remove=id [bulb]\n"), "Invalid parent 'bulb'");

	Jettison::Scene::Scene bare;
	CHECK_THROWS_WITH_AS(
	    bare.LoadText(Placed("")), doctest::Contains("a resource manager"), std::runtime_error);
}


TEST_CASE("Groups: a mod's groups are bounded in depth, in parts, in bytes and in the length of an id")
{
	Fixture fixture;
	for (int level = 1; level < 10; ++level)
		fixture.scratch.Put(
		    std::format("base/groups/deep-{}.yaml", level),
		    std::format("version: 3\nentities: [{{id: r, group: groups/deep-{}.yaml}}]\n", level + 1));
	fixture.scratch.Put("base/groups/deep-10.yaml", "version: 3\nentities: [{id: r}]\n");
	const auto place = [&](const std::string &group)
	{ fixture.scene.LoadText("version: 3\nentities: [{id: x, group: groups/" + group + ".yaml}]\n"); };
	place("deep-3");
	CHECK(fixture.At("x/r/r/r/r/r/r/r/r") != entt::null);
	CHECK_THROWS_WITH_AS(place("deep-2"), doctest::Contains("more than 8 deep"), std::runtime_error);

	// Whichever of its groups the scene places first.
	CHECK_THROWS_WITH_AS(
	    fixture.scene.LoadText(
	        "version: 3\nentities: [{id: a, group: groups/deep-3.yaml}, "
	        "{id: x, group: groups/deep-2.yaml}]\n"),
	    doctest::Contains("more than 8 deep"), std::runtime_error);

	std::string many = "version: 3\nentities:\n  - id: r\n";
	for (int index = 0; index < 300; ++index)
		many += std::format("  - {{id: p{}, parent: r, group: groups/some.yaml}}\n", index);
	fixture.scratch.Put("base/groups/many.yaml", many);
	std::string some = "version: 3\nentities:\n  - id: r\n";
	for (int index = 0; index < 300; ++index)
		some += std::format("  - {{id: p{}, parent: r}}\n", index);
	fixture.scratch.Put("base/groups/some.yaml", some);
	CHECK_THROWS_WITH_AS(place("many"), doctest::Contains("more than 65536 parts"), std::runtime_error);

	fixture.scratch.Put(
	    "base/groups/large.yaml",
	    "version: 3\nentities: [{id: r}]\n#" + std::string(16 * 1024 * 1024, 'x'));
	CHECK_THROWS_WITH_AS(place("large"), doctest::Contains("over the 16777216"), std::runtime_error);
	fixture.scratch.Put(
	    "base/groups/long.yaml", "version: 3\nentities: [{id: " + std::string(255, 'r') + "}]\n");
	CHECK_THROWS_WITH_AS(place("long"), doctest::Contains("over 256 letters"), std::runtime_error);
}


TEST_CASE("Groups: a file read on every core is what it is read whole, and an error names its line")
{
	Fixture fixture;
	std::string text = "version: 3\n# A comment.\nentities:\n  - id: r\n";
	const auto put = [&](const std::string &end)
	{ fixture.scratch.Put("base/groups/large.yaml", text + end); };
	for (int index = 0; index < 1000; ++index)
		text += std::format(
		    "  - id: p{}\n    parent: r\n\n    # - not a part\n    transform:\n      translation:\n"
		    "        - {}\n        - 0\n        - 1\n",
		    index, index);
	put("");
	fixture.scene.AddGroup("a", "groups/large.yaml");
	CHECK(fixture.Count() == 1002);
	CHECK(fixture.Get<TransformComponent>("a/p0").translation.x == 0.0);
	CHECK(fixture.Get<TransformComponent>("a/p999").translation.x == 999.0);

	// What only the whole of it holds: a value named in one part and used in one far on.
	const std::size_t first = text.find("  - id: p0\n");
	text.insert(first, "  - {id: named, parent: r, transform: &place {translation: [7, 8, 9]}}\n");
	put("  - {id: uses, parent: r, transform: *place}\n");
	fixture.scene.ReloadChangedGroups();
	CHECK(fixture.Get<TransformComponent>("a/uses").translation == glm::dvec3{7.0, 8.0, 9.0});

	const auto lines = std::ranges::count(text, '\n');
	Fixture other;
	other.scratch.Put("base/groups/large.yaml", text + "  - {id: bad, parent: r, colour: 1}\n");
	CHECK_THROWS_WITH_AS(
	    other.scene.AddGroup("b", "groups/large.yaml"),
	    doctest::Contains(std::format("line {}", lines + 1).c_str()), std::runtime_error);
	Fixture twice;
	twice.scratch.Put("base/groups/large.yaml", text + "  - {id: p3, parent: r}\n");
	CHECK_THROWS_WITH_AS(
	    twice.scene.AddGroup("b", "groups/large.yaml"), doctest::Contains("unique"),
	    std::runtime_error);
}


TEST_CASE("Groups: a group comes and its tree goes as the scene runs, and nothing else changes")
{
	Fixture fixture;
	fixture.scene.LoadText(kTwoLamps);
	entt::registry &registry = fixture.scene.Registry();
	fixture.update.Update(registry, 0.1f);
	const std::string saved = fixture.scene.SaveText();
	const std::uint64_t generation = fixture.scene.Generation();
	const entt::entity bulb = fixture.At("near/bulb");
	const float angle = fixture.Get<Animation::RotationAnimationComponent>("near/arm").angle;

	TransformComponent place;
	place.translation = {0.0, 5.0, 0.0};
	const entt::entity added =
	    fixture.scene.AddGroup("extra", "groups/lamp.yaml", place, fixture.At("far"));
	CHECK(fixture.Count() == 15);
	CHECK(added == fixture.At("extra"));
	fixture.update.Update(registry, 0.0f);
	CHECK(
	    fixture.Get<WorldTransformComponent>("extra/bulb").matrix[3] ==
	    glm::dvec4{10.0, 7.0, 1.0, 1.0});
	CHECK(fixture.scene.Generation() == generation);
	CHECK(fixture.At("near/bulb") == bulb);
	CHECK(fixture.Get<Animation::RotationAnimationComponent>("near/arm").angle == angle);

	// The game's, so the file does not have it.
	CHECK(fixture.scene.SaveText() == saved);

	// What cannot be added adds nothing.
	const auto refuses = [&](std::string_view id, std::string_view path, const char *reason)
	{
		CHECK_THROWS_WITH_AS(
		    fixture.scene.AddGroup(id, path), doctest::Contains(reason), std::runtime_error);
		CHECK(fixture.Count() == 15);
	};
	refuses("near", "groups/lamp.yaml", "the scene's already");
	refuses("", "groups/lamp.yaml", "empty");
	refuses("near/x", "groups/lamp.yaml", "only a group's part has");
	refuses("y", "groups/none.yaml", "no mount has it");
	refuses("y", "groups/none", "no extension");
	CHECK(fixture.scene.ReloadChangedGroups() == 0);
	CHECK_THROWS_AS(
	    fixture.scene.AddGroup("y", "groups/lamp.yaml", {}, entt::entity{12345}),
	    std::invalid_argument);
	CHECK(fixture.Count() == 15);

	// Taken away with what a game hung on it.
	const entt::entity hung = registry.create();
	registry.emplace<TransformComponent>(hung);
	registry.emplace<ParentComponent>(hung, fixture.At("extra/arm"));
	fixture.scene.DestroyTree(added);
	CHECK(fixture.Count() == 10);
	CHECK_FALSE(registry.valid(hung));
	CHECK(fixture.scene.Generation() == generation);
	fixture.update.Update(registry, 0.0f);
	CHECK(fixture.scene.SaveText() == saved);

	// An authored one goes from the scene, and from its file.
	fixture.scene.DestroyTree(fixture.At("near"));
	CHECK(fixture.Count() == 5);
	CHECK(fixture.scene.SaveText().find("near") == std::string::npos);
}


TEST_CASE("Scene: all that is under several entities goes at once, and they stay")
{
	Jettison::Scene::Scene scene;
	entt::registry &registry = scene.Registry();
	const auto under = [&](entt::entity parent)
	{
		const entt::entity entity = registry.create();
		if (parent != entt::null)
			registry.emplace<ParentComponent>(entity, parent);
		return entity;
	};
	const std::array<entt::entity, 2> parents{under(entt::null), under(entt::null)};
	const entt::entity apart = under(entt::null);
	const std::array<entt::entity, 3> gone{
	    under(parents[0]), under(parents[1]), under(under(parents[1]))};
	const entt::entity kept = under(apart);
	scene.DestroyUnder(parents);
	for (const entt::entity entity : gone)
		CHECK_FALSE(registry.valid(entity));
	for (const entt::entity entity : {parents[0], parents[1], apart, kept})
		CHECK(registry.valid(entity));
}


TEST_CASE("Groups: a tree taken away lets go of the rigs it held")
{
	Fixture fixture;
	fixture.scratch.Put(
	    "base/groups/crate.yaml",
	    "version: 3\nentities: [{id: box, mesh: {model: models/crate.gltf}}]\n");
	const entt::entity crate = fixture.scene.AddGroup("crate", "groups/crate.yaml");
	const auto rig = fixture.Get<RigComponent>("crate/box").rig;
	CHECK(fixture.resources.StatusOf(rig) == Resource::Status::Loading);
	fixture.scene.DestroyTree(crate);
	CHECK(fixture.resources.StatusOf(rig) == Resource::Status::Invalid);
}


TEST_CASE("Groups: a group's file changed is every placement's change, in place")
{
	Fixture fixture;
	fixture.scene.LoadText(kTwoLamps);
	entt::registry &registry = fixture.scene.Registry();
	fixture.scene.AddGroup("extra", "groups/lamp.yaml");
	const std::uint64_t generation = fixture.scene.Generation();
	const entt::entity bulb = fixture.At("near/bulb");
	fixture.update.Update(registry, 0.1f);
	const float angle = fixture.Get<Animation::RotationAnimationComponent>("near/arm").angle;
	REQUIRE(angle > 0.0f);
	registry.emplace<OutlineComponent>(fixture.At("near/arm"));
	registry.emplace<PlacementComponent>(bulb);
	CHECK(fixture.scene.ReloadChangedGroups() == 0);

	std::string lamp = kLamp;
	const auto change = [&](const std::string &from, const std::string &to)
	{
		REQUIRE(lamp.find(from) != std::string::npos);
		lamp.replace(lamp.find(from), from.size(), to);
		fixture.scratch.Put("base/groups/lamp.yaml", lamp);
	};
	change("range: 6, color: [1, 0.5, 0.25]", "range: 5, color: [0, 1, 0]");
	Core::SetLogLevel("resource", Core::Severity::Debug);
	const Test::LogCapture said{"resource", Core::Severity::Debug};
	CHECK(fixture.scene.ReloadChangedGroups() == 3);
	// One line, though three placements are of it.
	CHECK(said.Messages() == std::vector<std::string>{"'groups/lamp.yaml' reloaded"});
	Core::ResetLogLevel("resource");
	CHECK(fixture.scene.ReloadChangedGroups() == 0);
	CHECK(fixture.Get<LightComponent>("near/bulb").range == 5.0f);
	CHECK(fixture.Get<LightComponent>("extra/bulb").range == 5.0f);

	// A placement's own change stays over the file's.
	CHECK(fixture.Get<LightComponent>("far/bulb").range == 9.0f);
	CHECK(fixture.Get<LightComponent>("far/bulb").color.g == 1.0f);

	// The parts are the entities they were, with what a game gave them, and one whose record did not
	// change is as it was.
	CHECK(fixture.scene.Generation() == generation);
	CHECK(fixture.At("near/bulb") == bulb);
	CHECK(registry.all_of<PlacementComponent>(bulb));
	CHECK(fixture.Get<Animation::RotationAnimationComponent>("near/arm").angle == angle);
	CHECK(registry.all_of<OutlineComponent>(fixture.At("near/arm")));
	CHECK(fixture.Get<ParentComponent>("near/bulb").entity == fixture.At("near/arm"));

	// One a game destroyed is back once the file changes.
	fixture.scene.DestroyTree(fixture.At("extra/arm"));
	change("range: 5", "range: 5.5");
	CHECK(fixture.scene.ReloadChangedGroups() == 2);
	CHECK(fixture.Get<ParticleEmitterComponent>("extra/sparks").frame == fixture.At("extra/arm"));
	change("range: 5.5", "range: 5");
	CHECK(fixture.scene.ReloadChangedGroups() == 2);

	// A part gone goes with what hung on it, and a new one comes.
	const std::size_t before = fixture.Count();
	change("id: sparks\n    parent: bulb", "id: smoke\n    parent: arm");
	CHECK(fixture.scene.ReloadChangedGroups() == 3);
	CHECK(fixture.Count() == before);
	CHECK(fixture.At("far/sparks") == entt::null);
	CHECK(fixture.Get<ParentComponent>("far/smoke").entity == fixture.At("far/arm"));
	CHECK(fixture.Get<ParticleEmitterComponent>("far/smoke").frame == fixture.At("far/arm"));

	// A mod's patch put beside it counts, and one taken away.
	fixture.scratch.Put(
	    "mod/groups/lamp.patch.yaml",
	    "version: 3\nentities: !merge=id\n  - {id: bulb, light: {range: 4}}\n");
	CHECK(fixture.scene.ReloadChangedGroups() == 2);
	CHECK(fixture.Get<LightComponent>("near/bulb").range == 4.0f);
	fixture.scratch.Remove("mod/groups/lamp.patch.yaml");
	CHECK(fixture.scene.ReloadChangedGroups() == 2);
	CHECK(fixture.Get<LightComponent>("near/bulb").range == 5.0f);
	fixture.update.Update(registry, 0.0f);
	const std::string saved = fixture.scene.SaveText();
	fixture.scene.LoadText(saved);
	CHECK(fixture.scene.SaveText() == saved);
}


TEST_CASE(
    "Groups: a changed group the scene cannot have leaves every placement as it was, and says why")
{
	Fixture fixture;
	fixture.scene.LoadText(std::string{kTwoLamps} + "  - {id: moth, parent: near/sparks}\n");
	const std::string saved = fixture.scene.SaveText();
	const entt::entity bulb = fixture.At("near/bulb");
	Test::LogCapture log{"scene", Core::Severity::Warning};
	const auto refuses = [&](std::string_view lamp, std::string_view reason)
	{
		fixture.scratch.Put("base/groups/lamp.yaml", lamp);
		CHECK(fixture.scene.ReloadChangedGroups() == 0);
		CHECK(log.Contains(reason));
		log.Clear();

		// Said once, and the scene as it was.
		CHECK(fixture.scene.ReloadChangedGroups() == 0);
		CHECK(log.Records().empty());
		CHECK(fixture.Count() == 11);
		CHECK(fixture.At("near/bulb") == bulb);
		CHECK(fixture.Get<LightComponent>("near/bulb").range == 6.0f);
		CHECK(fixture.Get<ClipPlayerComponent>("near/bulb").nodes.size() == 2);
		CHECK(fixture.Get<ParticleEmitterComponent>("near/sparks").rate == 5.0f);
		CHECK(fixture.scene.SaveText() == saved);
	};
	refuses("version: 3\nentities: [", "groups/lamp.yaml in 'base'");
	refuses("version: 3\nentities: [{id: stand}]\n", "Group 'groups/lamp.yaml' placed as");

	// Something else names a part that is no longer there.
	std::string lamp = kLamp;
	lamp.resize(lamp.find("  - id: sparks"));
	refuses(lamp, "Invalid parent 'near/sparks'");

	// Two parts changed, the first's flame read and the second's not there to be.
	fixture.scratch.Put(
	    "base/materials/green.material.yaml",
	    "version: 1\nprogram: particle\nheat:\n  - {at: 0, color: [0, 1, 0.5], nits: 100}\n");
	lamp = kLamp;
	const auto change = [&](const std::string &from, const std::string &to)
	{
		REQUIRE(lamp.find(from) != std::string::npos);
		lamp.replace(lamp.find(from), from.size(), to);
	};
	change("range: 6, color: [1, 0.5, 0.25]", "range: 7, flame: materials/green.material.yaml");
	change(
	    "rate: 5, frame: arm}",
	    "rate: 8, frame: arm}\n    light: {range: 2, flame: materials/none.material.yaml}");
	refuses(lamp, "Flame 'materials/none.material.yaml' is in no mount");

	// The file as it was changes nothing, and nothing is missing.
	fixture.scratch.Put("base/groups/lamp.yaml", kLamp);
	CHECK(fixture.scene.ReloadChangedGroups() == 0);
	CHECK(fixture.scene.SaveText() == saved);

	// One that waits for a group not yet written is read as that is.
	refuses(
	    std::string{kLamp} + "  - {id: shade, parent: arm, group: groups/shade.yaml}\n",
	    "no mount has it");
	fixture.scratch.Put("base/groups/shade.yaml", "version: 3\nentities: [{id: cloth}]\n");
	CHECK(fixture.scene.ReloadChangedGroups() == 2);
	CHECK(fixture.At("far/shade/cloth") != entt::null);
}


TEST_CASE("Groups: a sequence finds a part by its id, and plays on as groups come and go")
{
	Fixture fixture;
	RegisterSequenceLoader(fixture.resources);
	fixture.scratch.Put("base/cinematics/near.sequence.yaml", R"(version: 1
shots:
  - duration: 4
    frame: near/bulb
    rail: [[0, 0, 3]]
    look: near/bulb
    lookAt: [0, 0, 0]
)");
	fixture.scene.LoadText(std::string{kTwoLamps} + "  - {id: camera, camera: {active: true}}\n");
	entt::registry &registry = fixture.scene.Registry();
	const entt::entity camera = fixture.At("camera");
	registry.emplace<SequencePlayerComponent>(camera).file = "cinematics/near.sequence.yaml";
	SequenceSystem system{fixture.resources};
	const auto frame = [&](float seconds)
	{
		fixture.update.Update(registry, seconds);
		system.Update(registry, seconds, nullptr);
		fixture.worker.WaitIdle();
		fixture.resources.Update();
	};
	for (int load = 0; load < 4; ++load)
		frame(0.0f);
	REQUIRE(registry.all_of<SequencePlayerComponent>(camera));
	const auto &player = registry.get<SequencePlayerComponent>(camera);
	REQUIRE(player.started);
	CHECK(player.pose.position.y == doctest::Approx(2.0));
	const entt::entity extra = fixture.scene.AddGroup("extra", "groups/lamp.yaml");
	frame(0.05f);
	const double time = registry.get<SequencePlayerComponent>(camera).time;
	CHECK(time > 0.0);
	fixture.scene.DestroyTree(extra);
	frame(0.05f);
	REQUIRE(registry.all_of<SequencePlayerComponent>(camera));
	CHECK(registry.get<SequencePlayerComponent>(camera).time > time);
}


TEST_CASE("Groups: a file changed as its group is on the way is changed in it too")
{
	Fixture fixture;
	fixture.scene.LoadText("version: 3\nentities: [{id: ground}]\n");
	const auto put = [&](int range)
	{
		std::string lamp = kLamp;
		const std::string from = "range: 6";
		fixture.scratch.Put(
		    "base/groups/lamp.yaml",
		    lamp.replace(lamp.find(from), from.size(), std::format("range: {}", range)));
	};

	// Continues a group by so many steps once it is read, or until it is whole.
	const auto go = [&](Jettison::Scene::Scene::ComingGroup &group, std::size_t steps)
	{
		const std::size_t given = steps;
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{60};
		while (!fixture.scene.ContinueGroup(group, steps) && steps == given)
		{
			REQUIRE(std::chrono::steady_clock::now() < until);
			std::this_thread::sleep_for(std::chrono::microseconds{200});
		}
	};
	constexpr std::size_t kAll = 1000;

	// Half made of the file as it was, it is changed once it is whole, and not before.
	const auto near = fixture.scene.BeginGroup("near", "groups/lamp.yaml", fixture.At("ground"));
	go(*near, 7);
	CHECK(fixture.At("near") != entt::null);
	CHECK(fixture.At("near/bulb") == entt::null);
	put(5);
	CHECK(fixture.scene.ReloadChangedGroups() == 0);
	go(*near, kAll);
	CHECK(fixture.Get<LightComponent>("near/bulb").range == 6.0f);
	CHECK(fixture.scene.ReloadChangedGroups() == 1);
	CHECK(fixture.Get<LightComponent>("near/bulb").range == 5.0f);
	CHECK(fixture.Get<ParentComponent>("near").entity == fixture.At("ground"));

	// The file read again for the rest of the scene since it was read for this one, so it is for it
	// too.
	const auto far = fixture.scene.BeginGroup("far", "groups/lamp.yaml", fixture.At("ground"));
	go(*far, 1);
	put(4);
	CHECK(fixture.scene.ReloadChangedGroups() == 1);
	while (fixture.At("far/bulb") == entt::null)
		go(*far, kAll);
	CHECK(fixture.Get<LightComponent>("far/bulb").range == 4.0f);
	CHECK(fixture.scene.ReloadChangedGroups() == 0);
	put(3);
	CHECK(fixture.scene.ReloadChangedGroups() == 2);
	CHECK(fixture.Get<LightComponent>("far/bulb").range == 3.0f);

	// Refused as AddGroup refuses, and none of it left.
	const std::size_t count = fixture.Count();
	std::size_t steps = kAll;
	const auto taken = fixture.scene.BeginGroup("near", "groups/lamp.yaml", fixture.At("ground"));
	CHECK_THROWS_WITH_AS(
	    go(*taken, kAll), doctest::Contains("the scene's already"), std::runtime_error);
	const entt::entity post = fixture.scene.AddGroup("post", "groups/lamp.yaml");
	const auto hung = fixture.scene.BeginGroup("hung", "groups/lamp.yaml", post);
	go(*hung, 7);
	fixture.scene.DestroyTree(post);
	CHECK_THROWS_AS(fixture.scene.ContinueGroup(*hung, steps), std::invalid_argument);
	CHECK(fixture.Count() == count);
	fixture.update.Update(fixture.scene.Registry(), 0.0f);
}


namespace
{
// A triangle, and one with a room about it.
std::string Triangle(std::string_view room)
{
	return std::format(
	    R"({{"asset": {{"version": "2.0"}},
		"buffers": [{{"byteLength": 36, "uri": "data:application/octet-stream;base64,{}"}}],
		"bufferViews": [{{"buffer": 0, "byteLength": 36}}],
		"accessors": [{{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}}],
		"meshes": [{{"primitives": [{{"attributes": {{"POSITION": 0}}}}]}}],
		"nodes": [{{"name": "body", "mesh": 0, "children": [1]}}, {{"name": "{}"}}],
		"scenes": [{{"nodes": [0]}}], "scene": 0}})",
	    "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA", room);
}


// Six parts that stand still, two of them huts, among some that need an entity each.
constexpr const char *kYard = R"(version: 3
entities:
  - {id: root, transform: {translation: [1, 2, 3], rotation: [0, 0.5, 0]}}
  - {id: a, parent: root, transform: {translation: [4, 0, 0], scale: [1, 2, 1]}, mesh: {model: models/crate.gltf}}
  - {id: hut-a, parent: root, mesh: {model: models/hut.gltf}}
  - {id: b, parent: root, transform: {rotation: [0.1, 0.2, 0.3]}, mesh: {model: models/crate.gltf}}
  - {id: c, parent: root, transform: {translation: [0, 0, 5]}, mesh: {model: models/crate.gltf}}
  - {id: hut-b, parent: root, transform: {translation: [9, 0, 0]}, mesh: {model: models/hut.gltf}}
  - {id: under, parent: root, mesh: {model: models/crate.gltf}}
  - {id: over, parent: under, transform: {translation: [0, 1, 0]}, mesh: {model: models/crate.gltf}}
  - {id: lit, parent: root, mesh: {model: models/crate.gltf}, light: {range: 2}}
  - {id: grey, parent: root, mesh: {model: models/crate.gltf, material: materials/grey.yaml}}
  - {id: mirrored, parent: root, transform: {scale: [-1, 1, 1]}, mesh: {model: models/crate.gltf}}
  - {id: layered, parent: root, layer: effects, mesh: {model: models/crate.gltf}}
  - {id: named, parent: root, mesh: {model: models/crate.gltf}}
  - {id: sparks, parent: root, particles: {rate: 5, frame: named}}
)";


struct Yard : Fixture
{
	Yard()
	{
		scratch.Put("base/models/crate.gltf", Triangle("plank"));
		scratch.Put("base/models/hut.gltf", Triangle("room-hut"));
		scratch.Put("base/materials/grey.yaml", "version: 1\n");
		scratch.Put("base/groups/yard.yaml", kYard);
	}


	void Settle()
	{
		for (int load = 0; load < 4; ++load)
		{
			worker.WaitIdle();
			resources.Update();
			update.Update(scene.Registry(), 0.0f);
		}
	}


	// Whether an entity has the id, none made for one that does not.
	bool Has(const std::string &id) const
	{
		for (const auto [entity, name] : scene.Registry().view<const SceneEntityId>().each())
			if (name.value == id)
				return true;
		return false;
	}


	// The still things of a placement that stand, by their ids.
	std::vector<std::string> Still(const std::string &placement) const
	{
		std::vector<std::string> still;
		const entt::registry &registry = scene.Registry();
		for (const auto [holder, things, parts] :
		     registry.view<const StillThingsComponent, const StillPartsComponent>().each())
			for (std::size_t model = 0; model < parts.models.size(); ++model)
				for (std::size_t thing = 0; thing < parts.models[model].ends.size(); ++thing)
					if ((*things.models[model].places)[thing] != kTakenOut &&
					    registry.get<SceneEntityId>(parts.placement).value == placement)
						still.emplace_back(parts.models[model].Id(thing));
		return still;
	}
};
} // namespace


TEST_CASE("Groups: parted, what stands still has no entity until it is named, and then a whole one")
{
	Yard yard;
	yard.scene.LoadText("version: 3\nentities: [{id: ground}]\n");
	yard.scene.AddGroup("whole", "groups/yard.yaml");
	const std::size_t whole = yard.Count();
	CHECK(yard.Still("whole").empty());
	yard.scene.AddGroup("at-once", "groups/yard.yaml", {}, entt::null, true);
	const auto coming = yard.scene.BeginGroup("beside", "groups/yard.yaml", yard.At("ground"));
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{60};
	for (std::size_t steps = 1; !yard.scene.ContinueGroup(*coming, steps); steps = 1)
		REQUIRE(std::chrono::steady_clock::now() < until);
	using Ids = std::vector<std::string>;
	CHECK(
	    yard.Still("at-once") ==
	    Ids{"at-once/over", "at-once/a", "at-once/b", "at-once/c", "at-once/hut-a", "at-once/hut-b"});
	CHECK(yard.Still("beside").size() == 6);
	CHECK(yard.Count() == whole + 2 * (whole - 1 - 6));

	// A model with a room is heard, so its things are entities once that is known.
	yard.Settle();
	for (const std::string placement : {"at-once", "beside"})
	{
		CHECK(yard.Still(placement).size() == 4);
		CHECK(yard.Has(placement + "/hut-a"));
		CHECK(yard.Has(placement + "/hut-b"));
		CHECK_FALSE(yard.Has(placement + "/a"));
	}

	// Named, each is what it is in the group that was never parted, in that frame, and its place is
	// empty.
	const entt::registry &registry = yard.scene.Registry();
	const std::size_t before = yard.Count();
	for (const std::string placement : {"at-once", "beside"})
		for (const std::string part :
		     {"/a", "/b", "/c", "/over", "/hut-a", "/hut-b", "/named", "/mirrored"})
		{
			INFO(placement, part);
			const entt::entity named = yard.At(placement + part);
			REQUIRE(named != entt::null);
			CHECK(yard.At(placement + part) == named);
			CHECK(registry.all_of<BuiltComponent>(named));
			CHECK(registry.get<GroupPartComponent>(named).placement == yard.At(placement));
			const auto &transform = registry.get<TransformComponent>(named);
			const auto &same = yard.Get<TransformComponent>("whole" + part);
			CHECK(transform.translation == same.translation);
			CHECK(transform.rotation == same.rotation);
			CHECK(transform.scale == same.scale);
			CHECK(
			    registry.get<WorldTransformComponent>(named).matrix ==
			    yard.Get<WorldTransformComponent>("whole" + part).matrix);
			CHECK(
			    registry.get<MeshComponent>(named).model ==
			    yard.Get<MeshComponent>("whole" + part).model);
			CHECK(registry.get<RigComponent>(named).rig == yard.Get<RigComponent>("whole" + part).rig);
			CHECK(registry.get<Animation::SkeletonComponent>(named).meshes.size() == 1);
		}
	CHECK(yard.Count() == before + 8);
	CHECK(yard.Still("at-once").empty());
	CHECK(yard.At("at-once/none") == entt::null);
	CHECK(yard.Get<ParentComponent>("at-once/over").entity == yard.At("at-once/under"));

	// All of it goes with the placements, the last hold on the models too.
	const auto rig = yard.Get<RigComponent>("whole/a").rig;
	for (const char *pPlacement : {"whole", "at-once", "beside"})
		yard.scene.DestroyTree(yard.At(pPlacement));
	yard.resources.Update();
	CHECK(yard.Count() == 1);
	CHECK(yard.resources.RevisionOf(rig) == 0);
}


TEST_CASE("Groups: a parted group's file changed is changed in it, and other groups stay parted")
{
	Yard yard;
	yard.scratch.Put("base/groups/other.yaml", kYard);
	yard.scene.LoadText("version: 3\nentities: [{id: ground}]\n");
	yard.scene.AddGroup("changed", "groups/yard.yaml", {}, entt::null, true);
	yard.scene.AddGroup("same", "groups/other.yaml", {}, entt::null, true);
	const entt::entity taken = yard.At("changed/b");
	std::string text = kYard;
	const std::string from = "translation: [0, 0, 5]";
	text.replace(text.find(from), from.size(), "translation: [0, 0, 60]");
	const std::string gone = text.substr(text.find("  - {id: a,"));
	text.erase(text.find(gone), gone.find('\n') + 1);
	yard.scratch.Put("base/groups/yard.yaml", text);
	CHECK(yard.scene.ReloadChangedGroups() == 1);
	CHECK(yard.Get<TransformComponent>("changed/c").translation.z == 60.0);
	CHECK(yard.At("changed/a") == entt::null);
	CHECK(yard.At("changed/b") == taken);
	CHECK(yard.Still("changed").empty());
	CHECK(yard.Still("same").size() == 6);
	yard.Settle();
	CHECK(yard.Get<MeshComponent>("changed/hut-b").model == "models/hut.gltf");
}
