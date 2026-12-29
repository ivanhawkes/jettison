#include "Settings.h"

#include <format>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>

namespace Jettison::Cook
{
namespace
{
constexpr Serialise::FormatVersion kSettingsVersion{1};

constexpr std::string_view kDefaultsName = "the engine's cook defaults";


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<Geometry::LodSettings>("Cook.LodSettings")
		    .Field<&Geometry::LodSettings::maxLevels>("maxLevels", Attribute::Saved)
		    .Field<&Geometry::LodSettings::reduction>("reduction", Attribute::Saved)
		    .Field<&Geometry::LodSettings::maxError>("maxError", Attribute::Saved)
		    .Field<&Geometry::LodSettings::rayTracingError>("rayTracingError", Attribute::Saved);
		RegisterType<Geometry::MeshletSettings>("Cook.MeshletSettings")
		    .Field<&Geometry::MeshletSettings::maxVertices>("maxVertices", Attribute::Saved)
		    .Field<&Geometry::MeshletSettings::maxTriangles>("maxTriangles", Attribute::Saved)
		    .Field<&Geometry::MeshletSettings::leaves>("leaves", Attribute::Saved);
		RegisterType<TextureSettings>("Cook.TextureSettings")
		    .Field<&TextureSettings::quality>("quality", Attribute::Saved)
		    .Field<&TextureSettings::rdo>("rdo", Attribute::Saved)
		    .Field<&TextureSettings::zstdLevel>("zstdLevel", Attribute::Saved)
		    .Field<&TextureSettings::mipmaps>("mipmaps", Attribute::Saved)
		    .Field<&TextureSettings::cutoff>("cutoff", Attribute::Saved);
		RegisterType<FeetSettings>("Cook.FeetSettings")
		    .Field<&FeetSettings::left>("left", Attribute::Saved)
		    .Field<&FeetSettings::right>("right", Attribute::Saved);
		RegisterType<Settings>("Cook.Settings")
		    .Field<&Settings::lod>("lod", Attribute::Saved)
		    .Field<&Settings::meshlets>("meshlets", Attribute::Saved)
		    .Field<&Settings::textures>("textures", Attribute::Saved)
		    .Field<&Settings::uvSets>("uvSets", Attribute::Saved)
		    .Field<&Settings::colorSets>("colorSets", Attribute::Saved)
		    .Field<&Settings::feet>("feet", Attribute::Saved)
		    .Field<&Settings::tree>("tree", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


// What is wrong with a list of roles, or empty.
std::string RolesProblem(const std::vector<std::string> &roles, std::string_view key)
{
	if (roles.size() > Geometry::kMaxVertexSets)
		return std::format(
		    "{} names more than the {} sets a mesh may have", key, Geometry::kMaxVertexSets);
	std::set<std::string_view> seen;
	for (const std::string &role : roles)
	{
		if (role.empty())
			return std::format("{} names a set with no role", key);
		if (!seen.insert(role).second)
			return std::format("{} names the role '{}' twice", key, role);
	}
	return {};
}


// What is wrong with the settings, or empty. Checked here as well as by CookModel, which cannot know
// the layer that set them.
std::string Problem(const Settings &settings)
{
	if (!Geometry::IsValid(settings.lod))
		return "lod needs maxLevels of at least 1, reduction within (0, 1), and maxError and "
		       "rayTracingError of at least 0";
	if (!Geometry::IsValid(settings.meshlets))
		return std::format(
		    "meshlets need maxVertices of 3 to {} and maxTriangles of {} to {}",
		    Geometry::MeshletSettings::kLargestMaxVertices,
		    Geometry::MeshletSettings::kLeastMaxTriangles,
		    Geometry::MeshletSettings::kLargestMaxTriangles);
	const TextureSettings &textures = settings.textures;
	if (textures.quality > TextureSettings::kMaxQuality || textures.zstdLevel < 1 ||
	    textures.zstdLevel > TextureSettings::kMaxZstdLevel ||
	    !(textures.cutoff >= 0.0f && textures.cutoff <= 1.0f))
		return std::format(
		    "textures need a quality of 0 to {}, a zstdLevel of 1 to {} and a cutoff of 0 to 1",
		    TextureSettings::kMaxQuality, TextureSettings::kMaxZstdLevel);
	if (std::string problem = RolesProblem(settings.uvSets, "uvSets"); !problem.empty())
		return problem;
	return RolesProblem(settings.colorSets, "colorSets");
}
} // namespace


SettingsLayer DefaultSettingsLayer()
{
	RegisterTypes();
	return {std::string{kDefaultsName}, Serialise::YamlArchive::Write(Settings{}, kSettingsVersion)};
}


Settings ReadSettings(std::span<const SettingsLayer> layers)
{
	RegisterTypes();
	std::vector<Serialise::YamlLayer> yaml;
	Settings settings;
	for (const SettingsLayer &layer : layers)
	{
		yaml.push_back({layer.name, layer.text});
		try
		{
			settings = Serialise::YamlArchive::ReadLayered<Settings>(yaml, kSettingsVersion);
		}
		catch (const std::exception &error)
		{
			throw std::runtime_error(std::format("Cook settings {}: {}", layer.name, error.what()));
		}
		if (const std::string problem = Problem(settings); !problem.empty())
			throw std::runtime_error(std::format("Cook settings {}: {}", layer.name, problem));
	}
	return settings;
}
} // namespace Jettison::Cook
