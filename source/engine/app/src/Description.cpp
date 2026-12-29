#include "Description.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <map>

#include <jettison/animation/BlendSpace.h>
#include <jettison/animation/ClipFile.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/core/Assert.h>
#include <jettison/core/Text.h>
#include <jettison/core/Version.h>
#include <jettison/geometry/Material.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/scene/Scene.h>
#include <jettison/scene/Sequence.h>
#include <jettison/serialise/Describe.h>
#include <jettison/sim/DefinitionRegistry.h>
#include <jettison/sim/SimWorld.h>
#include <jettison/vfs/FileSystem.h>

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

constexpr std::array kFileKinds{
    FileKind{"a scene", "scene/<name>.yaml", "Scene", Scene::Scene::kFormatVersion},
    FileKind{
        "a group of entities, placed in scenes", "groups/<name>.yaml", "Scene",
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
        "clips on a scene's entities", "animations/<name>.clip.yaml", "Animation.ClipFile",
        Animation::kClipFileVersion}};

constexpr std::string_view kHowItIsWritten = R"(
How a file is written

  YAML, with "version: <number>" beside the file's own fields. A field left out has the default told here
  after "=". A field that is not told here is refused, and so is a number outside its limits.
  vec2, vec3 and vec4 are lists of that many numbers, and quat and dquat of four: x, y, z, w.
  Metres, seconds and kilograms. A scene's angles are in radians, a rotation's about X, Y and Z, but for a
  camera's fov; that, and the angles of a sequence, a control file, a plant and a walker, are in degrees.
  Y is up, and what looks ahead looks along -Z. Colours are linear red, green and blue.
  A virtual path is from the top of the mounts below, with forward slashes. A later mount's file is read
  in place of an earlier one's, and its <name>.patch.yaml is laid over <name>.yaml, changing the fields
  it names.
)";

constexpr std::string_view kHowItIsTried = R"(
How it is tried

  --scene <file>             runs a scene from a file of its own
  --content <directory>      runs other content in place of the game's own
  --offscreen --frame-step 1/60 --screenshot <file.png>
                             draws one frame with no window, once everything has loaded, and ends
  --run "<line>"             gives the console a line before the first frame, any number of times
)";
} // namespace


std::string DescribeRun(const DescribedRun &run)
{
	std::string text = std::format(
	    "{}: the text it reads, told by its own code (Jettison {})\n", run.title,
	    Core::EngineVersion());
	text += kHowItIsWritten;
	text += kHowItIsTried;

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
		    "  {}: {}, of type {}, version {}\n", kind.what, kind.path, kind.type, kind.version);
		add(kind.type);
	}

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

	text += "\nThe console's lines\n\n";
	for (const std::string &command : run.commands)
		text += std::format("  {}\n", command);

	text += "\nEvery type named here, and its fields\n\n";
	return text + Serialise::DescribeTypes(types);
}
} // namespace Jettison::App
