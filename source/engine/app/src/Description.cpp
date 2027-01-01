#include "Description.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/ClipFile.h>
#include <jettison/animation/ClothFile.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/app/PanelDefinition.h>
#include <jettison/core/Assert.h>
#include <jettison/core/File.h>
#include <jettison/core/Text.h>
#include <jettison/core/Version.h>
#include <jettison/geometry/Material.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/Sequence.h>
#include <jettison/script/ScriptDefinition.h>
#include <jettison/serialise/Archive.h>
#include <jettison/serialise/Describe.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/ui/Amount.h>
#include <jettison/ui/Published.h>
#include <jettison/vfs/FileSystem.h>

#include "ModScreens.h"

namespace Jettison::App
{
namespace
{
// The files that are no definition's: where one is by habit, since what names it gives its whole path.
struct FileKind
{
	std::string_view what;
	std::string_view path;
	std::string_view type;
	std::uint32_t version;
};

// What stands for a file's own name in its kind's path.
constexpr std::string_view kName{"<name>"};
constexpr std::string_view kSceneType{"Scene"};
constexpr std::string_view kSceneFiles{"scene/<name>.yaml"};

constexpr std::array kFileKinds{
    FileKind{"a scene", kSceneFiles, kSceneType, Scene::Scene::kFormatVersion},
    FileKind{
        "a group of entities, placed in scenes", "groups/<name>.yaml", kSceneType,
        Scene::Scene::kFormatVersion},
    FileKind{
        "a material", "materials/<name>.material.yaml", "Geometry.MaterialDefinition",
        Geometry::kMaterialFormatVersion},
    FileKind{
        "a shader's program, with the parameters and textures a material gives it",
        "shaders/<name>.program.yaml", "Geometry.ProgramDefinition", Geometry::kProgramFormatVersion},
    FileKind{
        "a sequence of shots", "cinematics/<name>.sequence.yaml", "Scene.Sequence",
        Scene::kSequenceVersion},
    FileKind{
        "what chooses a model's clips", "animations/<name>.control.yaml", "Animation.ControlFile",
        Animation::kControlFileVersion},
    FileKind{
        "clips blended by speed", "animations/<name>.blendspace.yaml", "Animation.BlendSpace",
        Animation::kBlendSpaceVersion},
    FileKind{
        "what a garment is made of", "cloths/<name>.cloth.yaml", "Animation.Cloth",
        Animation::kClothFileVersion},
    FileKind{
        "clips on a scene's entities", "animations/<name>.clip.yaml", "Animation.ClipFile",
        Animation::kClipFileVersion},
    FileKind{
        "a mod's panel on the HUD, with no code", "ui/panels/<name>.yaml", "App.PanelDefinition",
        kPanelVersion},
    FileKind{
        "a script of the screen's alone, which a mod for the client alone may have",
        "ui/scripts/<name>.yaml", "Script.ScriptDefinition", Script::kScriptVersion}};

// The mounts' files of a kind, whole or patched, each once and by its whole file's path.
std::set<std::string> PathsOf(const Vfs::FileSystem &files, std::string_view kind)
{
	const std::size_t name = kind.find(kName);
	const std::string_view directory = kind.substr(0, name - 1);
	const std::string_view ending = kind.substr(name + kName.size());
	std::set<std::string> paths;
	for (std::string path : files.Enumerate(directory))
	{
		constexpr std::string_view kPatch{".patch.yaml"};
		if (path.ends_with(kPatch))
			path.replace(path.size() - kPatch.size(), kPatch.size(), ".yaml");
		if (path.ends_with(ending))
			paths.insert(std::move(path));
	}
	return paths;
}

// More than a sample's materials, and few enough to read past.
constexpr std::size_t kMostNames = 100;


// The names of the mounts' files of a kind, "concrete, grass", the first of them where they are very
// many.
std::string NamesOf(const Vfs::FileSystem &files, std::string_view kind)
{
	const std::size_t before = kind.find(kName);
	const std::size_t after = kind.size() - before - kName.size();
	const std::set<std::string> paths = PathsOf(files, kind);
	std::string names = Core::Join(
	    paths | std::views::take(kMostNames), ", ",
	    [&](const std::string &path) { return path.substr(before, path.size() - before - after); });
	if (paths.size() > kMostNames)
		names += std::format(" and {} more", paths.size() - kMostNames);
	return names;
}


constexpr std::string_view kModelFiles{"models/<name>.glb"};

constexpr std::string_view kHowItIsWritten = R"(
How a file is written

  YAML, with "version: <number>" beside the file's own fields. A field left out has the default told here
  after "=". A field that is not told here is refused, and so is a number outside its limits.
  vec2, vec3 and vec4 are lists of that many numbers, and quat and dquat of four: x, y, z, w.
  Metres, seconds and kilograms. A scene's angles are in radians, a rotation's about X, Y and Z, but for a
  camera's fov; that, and the angles of a sequence, a control file, a plant and a walker, are in degrees.
  Y is up, and what looks ahead looks along -Z. Colours are linear red, green and blue.
  A scene's shape, room, door, decal and volume of probes is from -1 to 1 along each axis at a scale of 1, so
  its scale is half a box's sides and a ball's radius: a box a metre wide has a scale of 0.5.
  What a scene holds is drawn, lit and heard, and nothing runs into it or stands on it: what is solid is made
  by the game's code. An entity's "body" is a planet's or a moon's name, and makes nothing solid.
  A virtual path is from the top of the mounts below, with forward slashes. A later mount's file is read
  in place of an earlier one's, and its <name>.patch.yaml is laid over <name>.yaml, changing the fields
  it names.
)";

constexpr std::string_view kHowItIsTried = R"(
How it is tried

  --check                    says all that is wrong with what the program reads, each fault with its file
                             and its line where it has one, and fails if there is any; it draws nothing,
                             and writes nothing but an empty data directory where the user has none
  --scene <file>             runs, or checks, a scene from a file of its own
  --content <directory>      runs other content in place of the game's own
  --offscreen --frame-step 1/60 --screenshot <file.png>
                             draws one frame with no window, once everything has loaded, and ends: what
                             the scene's active camera sees, which a game may move to follow its player
  --run "<line>"             gives the console a line before the first frame, any number of times
)";

#ifndef NDEBUG
constexpr std::string_view kHowItIsAsked =
    R"(  --listen                   takes console lines from this user's programs as it runs, at console.sock in
                             its state directory, <directory>/state with --user-dir: a connection sends
                             one line, and is given ok or error, then what the line printed
)";
#endif
} // namespace


namespace
{
// A value's type as a document reads it, and what is in it under it. A class within itself is named and
// not told again.
std::string PublishedText(
    const entt::meta_type &type, const std::string &indent, std::vector<entt::meta_type> &within)
{
	if (const std::optional<Reflect::Leaf> leaf = Reflect::LeafOf(type))
		return std::string{leaf->name};
	if (type.is_sequence_container())
		return "list of " + PublishedText(type.template_arg(0), indent, within);
	std::string text{type.name()};
	if (!type.is_class() || std::ranges::find(within, type) != within.end())
		return text;
	within.push_back(type);
	for (const entt::meta_data &field : Reflect::Fields(type))
		text += std::format(
		    "\n{}{}: {}", indent, field.name(), PublishedText(field.type(), indent + "  ", within));
	for (const Ui::WorkedOut &what : Ui::WorkedOutOf(type))
		text += std::format("\n{}{}: double, worked out", indent, what.name);
	within.pop_back();
	return text;
}
} // namespace


std::string DescribePublished(const Ui::Published &published)
{
	std::string text;
	for (const Ui::Published::Value &value : published.Values())
	{
		std::vector<entt::meta_type> within;
		const std::string type = PublishedText(value.type, "    ", within);
		const std::size_t line = std::min(type.find('\n'), type.size());
		text += std::format(
		    "  {}: {}. {}{}\n", value.name, type.substr(0, line), value.about, type.substr(line));
	}
	return text;
}


std::string DescribeOffer(const Script::ScriptOffer &offer)
{
	if (offer.kind == Script::OfferKind::Event)
		return std::format("{}/{}, an event of {}", offer.mod, offer.name, offer.takes);
	if (offer.kind == Script::OfferKind::Value)
		return std::format("{{{{{}}}}}, a value of {}", SharedName(offer.mod, offer.name), offer.takes);
	std::string text = std::format("{}{}/{}", Script::kCallPrefix, offer.mod, offer.name);
	if (!offer.takes.empty())
		text += ", which takes " + offer.takes;
	if (!offer.answers.empty())
		text += std::format(
		    "{} {}", offer.takes.empty() ? ", which answers" : " and answers", offer.answers);
	return text;
}


namespace
{
// Each mod's, and under them the shapes they are of.
std::string DescribeOffers(std::span<const Script::ScriptOffer> offers)
{
	std::string text;
	std::set<std::string> shapes;
	for (const Script::ScriptOffer &offer : offers)
	{
		text += std::format("  {}\n", DescribeOffer(offer));
		shapes.insert({offer.takes, offer.answers});
	}
	shapes.erase(std::string{});
	for (const std::string &shape : shapes)
	{
		std::vector<entt::meta_type> within;
		text += std::format("  {}\n", PublishedText(Reflect::Resolve(shape), "    ", within));
	}
	return text;
}
} // namespace


std::string DescribeRun(const DescribedRun &run)
{
	std::string text = std::format(
	    "{}: the text it reads, told by its own code (Jettison {})\n", run.title,
	    Core::EngineVersion());
	text += kHowItIsWritten;
	text += kHowItIsTried;
#ifndef NDEBUG
	text += kHowItIsAsked;
#endif

	text += "\nThe mounts, the first at the bottom\n\n";
	for (const Vfs::Mount &mount : run.presentation.Files().Mounts())
		text += std::format("  {}: {}\n", mount.name, mount.source.string());

	std::vector<entt::meta_type> types;
	const auto add = [&types](std::string_view name)
	{
		types.push_back(Reflect::Resolve(name));
		JETTISON_ASSERT(types.back());
	};
	text += std::format("\nThe files, of which the game starts in {}\n\n", run.scene);
	for (const FileKind &kind : kFileKinds)
	{
		text += std::format(
		    "  {}: {}, of type {}, version {}: {}\n", kind.what, kind.path, kind.type, kind.version,
		    NamesOf(run.presentation.Files(), kind.path));
		add(kind.type);
	}
	text += std::format(
	    "  a model, which is glTF and no text: {}: {}\n", kModelFiles,
	    NamesOf(run.presentation.Files(), kModelFiles));

	// By directory: what the world and presentation both read is told once.
	text += "\nThe definitions, each by its name, its file's in the directory\n\n";
	std::map<std::string_view, std::string> definitions;
	for (const Sim::DefinitionRegistry *pRegistry : {&run.world, &run.presentation})
		for (const Sim::DefinitionDirectory &directory : pRegistry->Directories())
			if (definitions.try_emplace(directory.path).second)
			{
				definitions[directory.path] = std::format(
				    "  {}/<name>.yaml, of type {}, version {}: {}\n", directory.path,
				    directory.type.name(), directory.version,
				    Core::Join(pRegistry->Names(directory.type), ", "));
				types.push_back(directory.type);
			}
	for (const auto &[path, line] : definitions)
		text += line;

	const std::vector<std::string> components = run.simulation.ComponentNames();
	text +=
	    "\nThe components of the simulation's entities, which its saves hold and no file here does\n\n";
	for (const std::string &name : components)
	{
		text += std::format("  {}\n", name);
		add(name);
	}

	text += std::format(
	    "\nWhat the game publishes for a mod's documents to show, read by data-model=\"{}\" and "
	    "written by "
	    "none\n\n",
	    Ui::kPublishedModel);
	text += DescribePublished(run.published);

	text += std::format(
	    "\nWhat the mods loaded offer each other: a function by its grant, an event by its name in a "
	    "script's events, and a value under data-model=\"{}\"\n\n",
	    Ui::kSharedModel);
	text += DescribeOffers(run.offers);

	text += "\nThe console's lines\n\n";
	for (const std::string &command : run.commands)
		text += std::format("  {}\n", command);

	text += "\nEvery type named here, and its fields\n\n";
	return text + Serialise::DescribeTypes(types);
}


std::size_t CheckFiles(
    const Vfs::FileSystem &files, const std::filesystem::path &scene,
    const std::function<void(const std::string &fault)> &told)
{
	// What it reads and what reading it throws, which is a fault of the file's too.
	std::size_t read = 0;
	const auto check = [&](std::string_view path, const auto &look)
	{
		++read;
		try
		{
			look();
		}
		catch (const std::runtime_error &fault)
		{
			told(std::format("{}: {}", path, fault.what()));
		}
	};
	if (!scene.empty())
		check(
		    scene.native(),
		    [&]
		    {
			    const std::string text = Core::ReadTextFile(scene);
			    const Serialise::YamlLayer layer{scene.native(), text};
			    Scene::Scene::Check({&layer, 1}, files, told);
		    });
	for (const FileKind &kind : kFileKinds)
	{
		const bool scenes = kind.path == kSceneFiles;
		if (scenes && !scene.empty())
			continue;
		const Serialise::Check each{
		    [&told](const Serialise::FormatError &fault) { told(fault.what()); },
		    [&files](const std::string &path)
		    { return Vfs::FileSystem::IsValidPath(path) && files.Exists(path); }};
		for (const std::string &path : PathsOf(files, kind.path))
			check(
			    path,
			    [&]
			    {
				    const std::optional<Vfs::PatchedFile> file = files.ReadPatched(path);
				    if (!file)
					    return;
				    const std::vector<Serialise::YamlLayer> layers = Serialise::LayersOf(*file);
				    if (scenes)
					    Scene::Scene::Check(layers, files, told);
				    else
					    Serialise::YamlArchive::ReadLayered(
					        layers, Reflect::Resolve(kind.type), {kind.version}, &each);
			    });
	}
	return read;
}
} // namespace Jettison::App
