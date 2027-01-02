#include "CookTree.h"

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

#include <link.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

#include "Bake.h"
#include "CookLog.h"
#include "FarGround.h"
#include "Garments.h"
#include "GroundMaps.h"
#include "Landform.h"
#include "MaterialValues.h"
#include "MetaHuman.h"
#include "Pictures.h"
#include "Plants.h"
#include "Profile.h"
#include "Roadside.h"
#include "Settings.h"
#include "Terrain.h"
#include "Texture.h"
#include "ThreadBudget.h"
#include <NavigationBake.h>
#include <TextureCodeHash.h>
#include <jettison/ai/Navigation.h>
#include <jettison/animation/ControlFile.h>
#include <jettison/animation/ControlRig.h>
#include <jettison/animation/Rig.h>
#include <jettison/animation/RigLoader.h>
#include <jettison/core/Bytes.h>
#include <jettison/core/File.h>
#include <jettison/core/Hash.h>
#include <jettison/core/Log.h>
#include <jettison/core/Text.h>
#include <jettison/geometry/Cook.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/Material.h>
#include <jettison/geometry/MaterialTextures.h>
#include <jettison/geometry/Meshlets.h>
#include <jettison/geometry/Opacity.h>
#include <jettison/geometry/Terrain.h>
#include <jettison/geometry/TextureMap.h>
#include <jettison/geometry/Tree.h>
#include <jettison/jobs/WorkerPool.h>
#include <jettison/math/Integer.h>
#include <jettison/physics/CollisionFile.h>
#include <jettison/physics/Components.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/serialise/Archive.h>
#include <yaml-cpp/yaml.h>

namespace Jettison::Cook
{
namespace
{
namespace fs = std::filesystem;

using Bytes = std::vector<std::byte>;


constexpr Serialise::FormatVersion kRecordVersion{1};

constexpr std::string_view kSettingsExtension = ".yaml";

constexpr std::string_view kModelOutputExtension = ".glb";

constexpr std::string_view kTextureOutputExtension = ".ktx2";

constexpr std::string_view kMeshletsOutputExtension = ".meshlets";

// The opacity file of a model with a cut-out material, a source of its own in the record, by this path,
// since it is made of what the model and its textures were cooked to.
constexpr std::string_view kOpacityOutputExtension = ".opacity";

// A MetaHuman's outputs after its model's three (MetaHumanRig).
constexpr std::size_t kHeadRigOutput = 3;

constexpr std::size_t kBodyRigOutput = 4;

// A model's collision file is at its path with collision/ for models/ and this extension
// (docs/physics.md, "A model's collision shape"); one outside models/ is under collision/ whole.
constexpr std::string_view kCollisionExtension = ".collision";

constexpr std::string_view kModelsDirectory = "models";

constexpr std::string_view kCollisionDirectory = "collision";

// A glTF under here is a camera a sequence plays (docs/animation.md, "Sequences"), not a model: copied
// as it is, since it may have no mesh, and the cook would lose its lens's animation.
constexpr std::string_view kCinematicsDirectory = "cinematics";

// Its images are the game UI's, which reads them as they are (docs/ui.md, "The game UI").
constexpr std::string_view kUiDirectory = "ui";

// The material library: a glTF material's name binds <name>.material.yaml found under materials/
// (docs/rendering.md, "The material library").
constexpr std::string_view kMaterialsDirectory = "materials";

constexpr std::string_view kMaterialExtension = ".material.yaml";

// A character's control file (docs/character-moves.md), copied once it reads as the game reads it.
constexpr std::string_view kControlExtension = ".control.yaml";

// Where a terrain's weights go, by the map words of the two images a tile's take.
constexpr std::string_view kTexturesDirectory = "textures";
constexpr std::string_view kMaskWord = "mask";

// Where the groups placed on a terrain's clusters are (docs/terrain.md, "The files").
constexpr std::string_view kGroupsDirectory = "groups";
constexpr std::string_view kMaskBWord = "mask-b";

// What the image of a tile's road adds to the tile's name.
constexpr std::string_view kRoadMask = "road-mask";

// What the images of where a tile's plants grow add to it, and the one of its heights.
constexpr std::array<std::string_view, 3> kPlantsWords{"plants", "plants-b", "plants-c"};
constexpr std::string_view kHeightsWord = "heights";

// What a tile's far image adds to the tile's name, and what a cluster's far model, its material and its
// image put before the cluster's.
constexpr std::string_view kFarWord = "far";

// What the textures of what is laid over a tile add to the tile's name.
constexpr std::string_view kOverColorWord = "over-color";
constexpr std::string_view kOverNormalWord = "over-normal";

// How many tiles' maps are laid at once, each on many threads: one of 4096 texels a side takes a
// gigabyte.
constexpr std::size_t kMapsAtOnce = 3;

// What the models of a road's bridges, and the groups of what a cluster's roads have, put before their
// names, and a bridge's copy of its road's strip.
constexpr std::string_view kRoadWord = "road";
constexpr std::string_view kRoadsWord = "roads";
constexpr std::string_view kDeckWord = "deck";

// The same for a tunnel's copies of its materials, and the parameter that has them shaded by the sky
// seen.
constexpr std::string_view kTunnelWord = "tunnel";
constexpr std::string_view kSkyParameter = "skySeen";

// The least ground over a tunnel's room before the cook warns, in metres.
constexpr double kLeastOverTunnel = 0.3;

// What the model and the materials of a landform laid of the ground put before its name.
constexpr std::string_view kLandformWord = "landform";

// The most that stands beside the roads of a cluster: a line each, in a group of a megabyte at most
// (docs/scene.md, "Groups").
constexpr std::size_t kMostBeside = 5'000;

// How near another road's edge nothing stands, in metres.
constexpr double kClearOfRoads = 0.5;

// How far the ground may stand over a bridge's road before the cook warns, in metres.
constexpr double kOverBridge = 0.05;

// What joins a model's name and its material's in the library material the cook writes for the two,
// <model>--<name>.material.yaml: a double hyphen, which the naming rule allows in no source's name
// and neither name holds, so no source and no other model's material has that path.
constexpr std::string_view kFilledMaterialJoin = "--";

// The fields of a material file the cook writes, in place, so the rest of the file stays as it was:
// each texture's path, renamed to its .ktx2, and what it fills from a glTF material
// (MaterialValues). It reads a material file as the renderer does (Geometry::ReadMaterial).
constexpr const char *kTexturesField = "textures";

constexpr const char *kUvField = "uv";

constexpr const char *kPathField = "path";

constexpr const char *kParametersField = "parameters";

constexpr const char *kNameField = "name";

constexpr const char *kValueField = "value";

constexpr const char *kSlotField = "slot";

// The program whose names those are.
constexpr std::string_view kMeshProgram = "mesh";

// The slot of a material's normal map, whose set its model's tangents are made on.
constexpr std::string_view kNormalSlot = "normal";

// A ground material's parameter that begins with the metres a repeat of it covers, and what a road's
// strip is broken away by.
constexpr std::string_view kGroundParameter = "ground";
constexpr std::string_view kCutParameter = "alphaTest";

// What a material lets through of the sun, by which it is a leaf's (mesh.program.yaml).
constexpr std::string_view kThroughParameter = "through";

// The pictures of a tree far off, along a side of the square of them, and the texels along a side of
// one (docs/trees.md, "Pictures").
constexpr std::uint32_t kPicturesAcross = 16;
constexpr std::uint32_t kPictureSide = 256;

// The skin parameter (mesh.program.yaml): its radii and, fourth, its weight.
constexpr std::string_view kSkinParameter = "skin";
constexpr glm::length_t kSkinWeight = 3;

constexpr std::array kImageExtensions{
    std::string_view{".png"}, std::string_view{".jpg"}, std::string_view{".jpeg"},
    std::string_view{".tga"}};

// How bright a light's fitting is each way, as its maker measured it (Profile.h).
constexpr std::string_view kProfileExtension = ".ies";

// Fonts keep their upstream names (docs/coding-standards.md, "Content files").
constexpr std::array kFontExtensions{std::string_view{".ttf"}, std::string_view{".otf"}};

// What names a glTF material extension (KHR_materials_clearcoat, EXT_materials_..., a vendor's).
constexpr std::string_view kMaterialExtensionWord = "_materials_";

// Folded into a key for a referenced file that is not there, which no file's hash stands for.
constexpr std::uint64_t kMissingFile = 0;

struct RecordEntry
{
	std::string key;
	std::vector<std::string> outputs;

	// The outputs' bytes as the cook wrote them, hashed (WrittenHash): one deleted or changed since is
	// cooked again rather than trusted.
	std::string written;
	std::vector<std::string> references;

	// A model's materials' names, each of which binds a library material.
	std::vector<std::string> materials;

	// The images a model's library materials take from its glTF materials, as the source tree has
	// them, cooked loose as a material file's are.
	std::vector<std::string> looseImages;

	// The library materials that cut a model out (Geometry::CutOutOf), as its GLB names them.
	std::vector<std::string> cutOuts;
};

struct Record
{
	// The build ID of the cook that wrote it (CookIdentity), and the hash of its code that makes a
	// picture's KTX 2 (kTextureCode), which alone its loose images hang on.
	std::string cook;
	std::string textureCode;
	std::map<std::string, RecordEntry> sources;
};

enum class Kind
{
	Model,
	Image,
	Profile,
	Material,
	Terrain,
	Copy
};

struct Source
{
	std::string path;
	Kind kind{Kind::Copy};
	std::vector<std::string> outputs;
};

enum class Result
{
	Cooked,
	Skipped,
	Refused
};

// What became of a source on the cook's threads, taken into the report and the record in the sources'
// order, so neither depends on which thread finished first.
struct Outcome
{
	Result result{Result::Refused};
	RecordEntry entry;
	std::string refusal;

	// The files the source references, which are not sources of their own even when it is refused.
	std::vector<std::string> references;
	std::vector<std::string> materials;
	std::vector<std::string> looseImages;
	std::vector<std::string> cutOuts;
};

// What a glTF names outside itself: the files its buffers and images are in, sorted, and its
// materials' names, in its order.
struct ModelNames
{
	std::vector<std::string> references;
	std::vector<std::string> materials;
};

// The library by name: the source paths of each <name>.material.yaml under materials/.
using Library = std::map<std::string, std::vector<std::string>, std::less<>>;


void RegisterTypes()
{
	static const bool registered = []
	{
		using namespace Reflect;
		RegisterType<RecordEntry>("Cook.RecordEntry")
		    .Field<&RecordEntry::key>("key", Attribute::Saved)
		    .Field<&RecordEntry::outputs>("outputs", Attribute::Saved)
		    .Field<&RecordEntry::written>("written", Attribute::Saved)
		    .Field<&RecordEntry::references>("references", Attribute::Saved)
		    .Field<&RecordEntry::materials>("materials", Attribute::Saved)
		    .Field<&RecordEntry::looseImages>("looseImages", Attribute::Saved)
		    .Field<&RecordEntry::cutOuts>("cutOuts", Attribute::Saved);
		RegisterType<Record>("Cook.Record")
		    .Field<&Record::cook>("cook", Attribute::Saved)
		    .Field<&Record::textureCode>("textureCode", Attribute::Saved)
		    .Field<&Record::sources>("sources", Attribute::Saved);
		return true;
	}();
	(void)registered;
}


// Whether a material's parameters make it skin that lets light through: its skin parameter's fourth
// value, the share of the diffuse light that scatters, above 0 (mesh.program.yaml), for whose meshes
// the cook bakes the thickness (J105).
bool LetsLightThrough(const Geometry::MaterialDefinition &material)
{
	const auto skin =
	    std::ranges::find(material.parameters, kSkinParameter, &Geometry::MaterialParameter::name);
	return skin != material.parameters.end() && skin->value[kSkinWeight] > 0.0f;
}


bool HasExtension(std::string_view path, std::span<const std::string_view> extensions)
{
	return std::ranges::any_of(
	    extensions, [&](std::string_view extension) { return path.ends_with(extension); });
}


bool IsKebab(std::string_view word)
{
	const bool characters = std::ranges::all_of(
	    word,
	    [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-'; });
	return characters && !word.empty() && word.front() != '-' && word.back() != '-' &&
	       word.find("--") == std::string_view::npos;
}


// Every directory, and each part of the file's name between dots, is kebab-case, so
// big-ship.gltf.yaml and arm.material.yaml follow it. A font's own name is exempt, as the rule says.
bool FollowsNamingRule(const std::string &relative)
{
	const fs::path path{relative};
	const bool font = HasExtension(relative, kFontExtensions);
	for (const fs::path &part : font ? path.parent_path() : path)
	{
		const std::string text = part.string();
		std::size_t start = 0;
		for (std::size_t dot = text.find('.');; dot = text.find('.', start))
		{
			if (!IsKebab(std::string_view{text}.substr(start, dot - start)))
				return false;
			if (dot == std::string::npos)
				break;
			start = dot + 1;
		}
	}
	return true;
}


// A relative path that stays where it starts: no root and no "..", as the record's outputs do within
// the output.
bool StaysWithin(const fs::path &path)
{
	return !path.empty() && path.is_relative() && !path.has_root_name() &&
	       std::ranges::none_of(path, [](const fs::path &part) { return part == ".."; });
}


// The first symbolic link on relative's way down from root, relative itself included.
std::optional<std::string> LinkWithin(const fs::path &root, const fs::path &relative)
{
	fs::path walked;
	for (const fs::path &part : relative)
	{
		walked /= part;
		std::error_code error;
		if (fs::is_symlink(root / walked, error))
			return walked.generic_string();
	}
	return std::nullopt;
}


// The source-relative path of a file a model at modelPath names by uri, which is beside it or below
// it by the rule geometry's reader holds its buffers to (Core::FileWithin).
std::string ReferencePath(const fs::path &root, const std::string &modelPath, const fastgltf::URI &uri)
{
	const fs::path relative = uri.fspath();
	const fs::path directory = fs::path{modelPath}.parent_path();
	if (!uri.isLocalPath() || !Core::FileWithin(root / directory, relative))
		throw std::runtime_error(
		    std::format(
		        "{}: it references '{}', which is not a file beside it or below it", modelPath,
		        uri.string()));
	const fs::path path = (directory / relative).lexically_normal();
	if (IsHidden(path))
		throw std::runtime_error(
		    std::format(
		        "{}: it references '{}', which is hidden and so no source; move it to a path with no "
		        "leading dot",
		        modelPath, uri.string()));
	return path.generic_string();
}


bool IsMetaHuman(std::string_view path)
{
	return path.ends_with(kMetaHumanExtension);
}


// What a glTF names outside itself (ModelNames).
ModelNames GltfNames(const Bytes &bytes, const fs::path &root, const std::string &path)
{
	auto data = fastgltf::GltfDataBuffer::FromBytes(bytes.data(), bytes.size());
	if (data.error() != fastgltf::Error::None)
		throw std::runtime_error(std::format("{}: it is not a glTF model the cook can read", path));
	fastgltf::Parser parser{Geometry::kGltfExtensions};
	auto parsed = parser.loadGltf(data.get(), {});
	if (parsed.error() != fastgltf::Error::None)
		throw std::runtime_error(
		    std::format(
		        "{}: it is not a glTF model the cook can read ({})", path,
		        fastgltf::getErrorMessage(parsed.error())));
	std::set<std::string> references;
	const auto add = [&](const auto &data)
	{
		if (const auto *pUri = std::get_if<fastgltf::sources::URI>(&data))
			references.insert(ReferencePath(root, path, *pUri->uri));
	};
	for (const auto &buffer : parsed->buffers)
		add(buffer.data);
	for (const auto &image : parsed->images)
		add(image.data);
	ModelNames names{{references.begin(), references.end()}, {}};
	for (const auto &material : parsed->materials)
		names.materials.emplace_back(material.name);
	return names;
}


// The source-relative path of the glTF a MetaHuman takes as its model, beside its source or below it.
std::string MetaHumanModelPath(
    const MetaHumanSource &source, const fs::path &root, const std::string &path)
{
	return ReferencePath(root, path, fastgltf::URI{source.model});
}


// A MetaHuman's references are its DNA and clip files, and its materials the names it binds, in name
// order, as MetaHumanGlb makes them; with a model of its own, that file and what it references, and its
// materials' names.
ModelNames MetaHumanNames(const Bytes &bytes, const fs::path &root, const std::string &path)
{
	const MetaHumanSource source = ReadMetaHumanSource(Core::AsText(bytes), path);
	std::set<std::string> references;
	for (const std::string &dna : {source.body, source.head})
		references.insert(ReferencePath(root, path, fastgltf::URI{dna}));
	for (const std::string &clips : MetaHumanClipFiles(root / path))
		references.insert(ReferencePath(root, path, fastgltf::URI{clips}));
	std::set<std::string> materials;
	for (const auto &[mesh, material] : source.materials)
		materials.insert(material);
	ModelNames names{{}, {materials.begin(), materials.end()}};
	if (!source.model.empty())
	{
		const std::string model = MetaHumanModelPath(source, root, path);
		references.insert(model);
		ModelNames own = GltfNames(Core::ReadFile(root / model), root, model);
		references.insert(own.references.begin(), own.references.end());
		names.materials = std::move(own.materials);
	}
	names.references = {references.begin(), references.end()};
	return names;
}


ModelNames Names(const Bytes &bytes, const fs::path &root, const std::string &path)
{
	return IsMetaHuman(path) ? MetaHumanNames(bytes, root, path) : GltfNames(bytes, root, path);
}


// Each of the model's clips' events and velocity: its extras', with the foot contacts and the velocity
// its stride gives where they give none (docs/characters.md, "Sync markers and clip speed"), so an
// artist's own contacts stand over what is found.
std::vector<Geometry::ClipMarks> ClipMarks(const Geometry::GltfFile &file, const FeetSettings &feet)
{
	const Animation::Rig rig = Animation::ReadGltfRig(file);
	std::vector<Geometry::ClipMarks> clips;
	clips.reserve(rig.clips.size());
	for (std::size_t index = 0; index < rig.clips.size(); ++index)
	{
		Geometry::ClipMarks &marks = clips.emplace_back(file.Marks(index));
		const std::optional<Animation::Stride> stride =
		    Animation::FindStride(rig, rig.clips[index], feet.left, feet.right);
		if (!stride)
			continue;
		const std::vector<Geometry::ClipMark> authored = marks.events;
		for (const Animation::ClipEvent &contact : stride->contacts)
			if (std::ranges::find(authored, contact.name, &Geometry::ClipMark::name) == authored.end())
				marks.events.push_back({contact.name, contact.time});
		if (!marks.velocity)
			marks.velocity = {stride->velocity.x, stride->velocity.y, stride->velocity.z};
	}
	return clips;
}


// The running program's GNU build ID, in hex: the linker's hash of the whole binary, which the cook's
// CMakeLists.txt asks every program linking it for, so a change to the cook's code, the engine's or a
// library's changes it with no version to bump by hand. Not in a source's key, which its outputs
// carry, so a Debug and a Release cook write the same bytes. Throws for a program linked without one.
std::string CookIdentity()
{
	std::string id;
	// The first object dl_iterate_phdr visits is the program itself, so it stops there.
	dl_iterate_phdr(
	    [](dl_phdr_info *pInfo, std::size_t, void *pId)
	    {
		    for (ElfW(Half) index = 0; index < pInfo->dlpi_phnum; ++index)
		    {
			    const ElfW(Phdr) &segment = pInfo->dlpi_phdr[index];
			    if (segment.p_type != PT_NOTE)
				    continue;
			    const std::uintptr_t address = pInfo->dlpi_addr + segment.p_vaddr;
			    // NOLINTNEXTLINE(performance-no-int-to-ptr): a segment's address, the loader's.
			    const auto *pNotes = reinterpret_cast<const unsigned char *>(address);
			    const auto align = [&](std::size_t size)
			    { return Math::AlignUp(size, std::max<std::size_t>(segment.p_align, 1)); };
			    for (std::size_t at = 0; at + sizeof(ElfW(Nhdr)) <= segment.p_memsz;)
			    {
				    ElfW(Nhdr) note;
				    std::memcpy(&note, pNotes + at, sizeof note);
				    const std::size_t name = at + sizeof note;
				    const std::size_t description = name + align(note.n_namesz);
				    if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == sizeof ELF_NOTE_GNU &&
				        std::memcmp(pNotes + name, ELF_NOTE_GNU, sizeof ELF_NOTE_GNU) == 0)
				    {
					    auto &found = *static_cast<std::string *>(pId);
					    for (std::size_t byte = 0; byte < note.n_descsz; ++byte)
						    found += std::format("{:02x}", pNotes[description + byte]);
					    return 1;
				    }
				    at = description + align(note.n_descsz);
			    }
		    }
		    return 1;
	    },
	    &id);
	if (id.empty())
		throw std::runtime_error("The cook was linked with no build ID, which its record names it by");
	return id;
}


// A model's materials bind the library's files by name, so each name's files, none or more than one
// included, and their bytes are in its key: a material file added, removed or edited cooks it again.
std::string CookKey(
    const Bytes &bytes, const fs::path &root, std::span<const std::string> references,
    std::span<const std::string> materials, const Library &library,
    std::span<const SettingsLayer> layers)
{
	std::uint64_t hash = Core::Fnv1a64("jettison_cook");
	hash = Core::HashCombine(hash, Core::Fnv1a64(bytes));
	for (const std::string &reference : references)
	{
		hash = Core::HashCombine(hash, Core::Fnv1a64(reference));

		// The record's list is not parsed again, so a link changed since to lead out of the tree is
		// not read: it hashes as missing, and the model, parsed again, is refused.
		const std::optional<fs::path> within = Core::FileWithin(root, reference);
		const std::optional<Bytes> referenced = within ? Core::TryReadFile(*within) : std::nullopt;
		hash = Core::HashCombine(hash, referenced ? Core::Fnv1a64(*referenced) : kMissingFile);
	}
	for (const std::string &material : materials)
	{
		hash = Core::HashCombine(hash, Core::Fnv1a64(material));
		const auto found = library.find(material);
		if (found == library.end())
			continue;
		for (const std::string &path : found->second)
		{
			const std::optional<Bytes> file = Core::TryReadFile(root / path);
			hash = Core::HashCombine(hash, Core::Fnv1a64(path));
			hash = Core::HashCombine(hash, file ? Core::Fnv1a64(*file) : kMissingFile);
		}
	}
	for (const SettingsLayer &layer : layers)
	{
		hash = Core::HashCombine(hash, Core::Fnv1a64(layer.name));
		hash = Core::HashCombine(hash, Core::Fnv1a64(layer.text));
	}
	return std::format("{:016x}", hash);
}


std::string WithExtension(const std::string &path, std::string_view extension)
{
	return fs::path{path}.replace_extension(extension).generic_string();
}


Bytes EmittedMaterial(const YAML::Node &node)
{
	YAML::Emitter emitter;
	emitter << node;
	const std::string text = std::string{emitter.c_str()} + "\n";
	const std::span<const std::byte> bytes = Core::AsBytes(text);
	return {bytes.begin(), bytes.end()};
}


// A material names its textures as the source tree has them; one naming an image the cook encodes
// names its .ktx2 in the output. A material with none is copied as it is, and one that does not read
// as YAML too, for the material cache to refuse as it loads.
Bytes CookedMaterial(const Bytes &bytes)
{
	YAML::Node node;
	try
	{
		node = YAML::Load(std::string{Core::AsText(bytes)});
	}
	catch (const YAML::Exception &)
	{
		return bytes;
	}
	if (!node.IsMap() || !node[kTexturesField].IsSequence())
		return bytes;
	bool renamed = false;
	for (YAML::Node texture : node[kTexturesField])
	{
		if (!texture.IsMap() || !texture[kPathField].IsScalar())
			continue;
		const std::string path = texture[kPathField].Scalar();
		if (!HasExtension(path, kImageExtensions))
			continue;
		texture[kPathField] = WithExtension(path, kTextureOutputExtension);
		renamed = true;
	}
	if (!renamed)
		return bytes;
	return EmittedMaterial(node);
}


// A texture a library material takes from its glTF material: the slot, the image as the source
// tree has it, and the role of the set it reads (empty for the default).
struct FillTexture
{
	std::string slot;
	std::string path;
	std::string uv;
};

// What a library material file became with its glTF material's values: its bytes, and the textures
// the glTF gave it.
struct FilledMaterial
{
	Bytes bytes;
	std::vector<FillTexture> textures;
};


// A library material file with what its glTF material gives it where the file sets none: each value
// by its name and each texture by its slot, added to the file's own lists, the normal scale only with
// the normal map it goes with, and the clear coat's normal scale at kUnscaled where the file's own
// coat normal map stands. resolve makes a texture's FillTexture, and is asked only for a slot the
// file leaves empty. Nothing comes back for a file that names another program than mesh, whose names
// these are, or that has nothing to fill.
template <typename Resolve>
std::optional<FilledMaterial> FillMaterial(
    const Bytes &bytes, const Geometry::MaterialDefinition &material,
    std::span<const MaterialValue> values, std::span<const Geometry::MaterialTextureUse> textures,
    const Resolve &resolve)
{
	if (material.program != kMeshProgram)
		return std::nullopt;
	YAML::Node node = YAML::Load(std::string{Core::AsText(bytes)});
	FilledMaterial filled;
	for (const Geometry::MaterialTextureUse &use : textures)
	{
		if (std::ranges::find(material.textures, use.slot, &Geometry::MaterialTexture::slot) !=
		    material.textures.end())
			continue;
		FillTexture texture = resolve(use);
		YAML::Node entry;
		entry[kSlotField] = texture.slot;
		entry[kPathField] = texture.path;
		if (!texture.uv.empty())
			entry[kUvField] = texture.uv;
		node[kTexturesField].push_back(entry);
		filled.textures.push_back(std::move(texture));
	}
	bool added = !filled.textures.empty();
	for (const MaterialValue &value : values)
	{
		const std::string name{value.name};
		const auto taken = [&](const FillTexture &texture) { return texture.slot == value.slot; };
		const bool notTheGltfsMap = !value.slot.empty() && std::ranges::none_of(filled.textures, taken);
		if (std::ranges::find(material.parameters, name, &Geometry::MaterialParameter::name) !=
		        material.parameters.end() ||
		    (notTheGltfsMap && !value.slotComponent))
			continue;
		std::array<float, 4> given = value.value;
		if (notTheGltfsMap)
			given[*value.slotComponent] = kUnscaled;
		YAML::Node entry;
		entry[kNameField] = name;
		YAML::Node components;
		components.SetStyle(YAML::EmitterStyle::Flow);
		for (const float component : given)
			components.push_back(component);
		entry[kValueField] = components;
		node[kParametersField].push_back(entry);
		added = true;
	}
	if (!added)
		return std::nullopt;
	filled.bytes = EmittedMaterial(node);
	return filled;
}


// The paths of the images a material names, as the source tree has them; none for a material that
// does not read, which the material cache refuses as it loads.
std::vector<std::string> MaterialImages(const Bytes &bytes, const std::string &path)
{
	std::vector<std::string> images;
	try
	{
		for (const Geometry::MaterialTexture &texture :
		     Geometry::ReadMaterial(Core::AsText(bytes), path).textures)
			if (HasExtension(texture.path, kImageExtensions))
				images.push_back(texture.path);
	}
	catch (const Serialise::FormatError &)
	{
		images.clear();
	}
	return images;
}


std::string CollisionPath(const std::string &modelPath)
{
	const fs::path model{modelPath};
	fs::path under = model;
	if (std::distance(model.begin(), model.end()) > 1 && model.begin()->string() == kModelsDirectory)
		under = model.lexically_relative(kModelsDirectory);
	return (fs::path{kCollisionDirectory} / under)
	    .replace_extension(kCollisionExtension)
	    .generic_string();
}


// By its map word, which sets the colour space of a loose image, so one whose name has none is refused.
ColourSpace LooseColourSpace(const std::string &path)
{
	const std::optional<std::string_view> word = Geometry::MapWord(path);
	if (!word)
		throw std::runtime_error(
		    std::format(
		        "{}: its name ends in no map word (color, normal, orm, emissive, height, mask, mask-b, "
		        "roughness, metallic, each with detail- before it or not), which sets its colour space",
		        path));
	return Geometry::IsColourMap(*word) ? ColourSpace::Srgb : ColourSpace::Linear;
}


// A loose image's key, given CookKey's: with all that EncodeTexture is told and where its output goes,
// as this cook has them, so that the image may be kept from a cook whose other code differs
// (ReadRecord).
std::string ImageKey(const std::string &key, const Source &source, const TextureSettings &settings)
{
	std::uint64_t hash = Core::Fnv1a64(key);
	hash = Core::HashCombine(hash, Core::Fnv1a64(source.outputs.front()));
	hash = Core::HashCombine(hash, static_cast<std::uint64_t>(LooseColourSpace(source.path)));
	hash =
	    Core::HashCombine(hash, Core::Fnv1a64(Serialise::YamlArchive::Write(settings, kRecordVersion)));
	return std::format("{:016x}", hash);
}


// A material extension the library material takes (MaterialValues) is read; any other has
// texture slots the cook knows no colour space for and the engine does not draw (the art standards'
// materials), so a model that uses one is refused.
void RefuseMaterialExtensions(const fastgltf::Asset &asset, const std::string &path)
{
	for (const std::string &extension : asset.extensionsUsed)
		if (extension.find(kMaterialExtensionWord) != std::string::npos &&
		    std::ranges::find(Geometry::kTakenMaterialExtensions, extension) ==
		        Geometry::kTakenMaterialExtensions.end())
			throw std::runtime_error(
			    std::format(
			        "{}: it uses the material extension {}, which the engine does not draw; export it "
			        "with glTF's metallic-roughness alone",
			        path, extension));
}


// Each image's colour space by the material slots that name it: base colour, emission and the
// extensions' colours are colour, the rest data, as is an image no material names.
std::vector<ColourSpace> ImageColourSpaces(const fastgltf::Asset &asset, const std::string &path)
{
	std::vector<std::optional<ColourSpace>> spaces(asset.images.size());
	const auto useTexture = [&](std::size_t textureIndex, ColourSpace space)
	{
		const fastgltf::Texture &texture = asset.textures.at(textureIndex);
		const auto image = texture.imageIndex ? texture.imageIndex : texture.basisuImageIndex;
		if (!image)
			return;
		auto &chosen = spaces.at(*image);
		if (chosen && *chosen != space)
			throw std::runtime_error(
			    std::format(
			        "{}: image {} is used as colour and as data, which need two encodings", path,
			        *image));
		chosen = space;
	};
	const auto use = [&](const auto &info, ColourSpace space)
	{
		if (info.has_value())
			useTexture(info->textureIndex, space);
	};
	for (const fastgltf::Material &material : asset.materials)
	{
		use(material.pbrData.baseColorTexture, ColourSpace::Srgb);
		use(material.emissiveTexture, ColourSpace::Srgb);
		use(material.pbrData.metallicRoughnessTexture, ColourSpace::Linear);
		use(material.occlusionTexture, ColourSpace::Linear);
		for (const Geometry::MaterialTextureUse &texture : Geometry::MaterialTextures(material))
			useTexture(texture.textureIndex, texture.colour ? ColourSpace::Srgb : ColourSpace::Linear);
	}
	std::vector<ColourSpace> chosen;
	chosen.reserve(spaces.size());
	for (const auto &space : spaces)
		chosen.push_back(space.value_or(ColourSpace::Linear));
	return chosen;
}


Bytes ImageBytes(
    const fastgltf::Asset &asset, const fastgltf::Image &image, const fs::path &root,
    const std::string &path)
{
	return std::visit(
	    [&](const auto &data) -> Bytes
	    {
		    using Data = std::decay_t<decltype(data)>;
		    if constexpr (std::is_same_v<Data, fastgltf::sources::URI>)
			    return Core::ReadFile(root / ReferencePath(root, path, *data.uri));
		    else if constexpr (std::is_same_v<Data, fastgltf::sources::BufferView>)
		    {
			    const auto bytes = fastgltf::DefaultBufferDataAdapter{}(asset, data.bufferViewIndex);
			    return {bytes.begin(), bytes.end()};
		    }
		    else if constexpr (std::is_same_v<Data, fastgltf::sources::Array>)
			    return {data.bytes.begin(), data.bytes.end()};
		    else if constexpr (std::is_same_v<Data, fastgltf::sources::Vector>)
			    return data.bytes;
		    else
			    throw std::runtime_error(
			        std::format("{}: image '{}' has no data the cook can read", path, image.name));
	    },
	    image.data);
}


class TreeCook
{
  public:
	TreeCook(fs::path source, fs::path output)
	    : m_source{std::move(source)}, m_output{std::move(output)}
	{
		m_next.cook = CookIdentity();
		m_next.textureCode = kTextureCode;
	}


	CookReport Run()
	{
		CheckTrees(m_source, m_output);
		if (!fs::is_directory(m_source))
			throw std::runtime_error("The cook's source is not a directory: " + m_source.string());
		ReadRecord();
		const std::vector<Source> sources = FindSources();

		// The reflection tables are global and not locked, so every type the threads read or write is
		// registered before they start.
		m_defaults = DefaultSettingsLayer();
		Physics::RegisterTypes();
		Animation::RegisterControlFileTypes();
		Geometry::RegisterMaterialTypes();
		Geometry::RegisterTerrainTypes();

		// A model goes first, since the files it references are not sources of their own, so the rest
		// clash with the models' outputs and each other's once those are known.
		std::vector<const Source *> models;
		const std::set<std::string> claimed = MetaHumanModels(sources);
		for (const Source &source : sources)
			if (source.kind == Kind::Model && !claimed.contains(source.path))
				models.push_back(&source);
		models = WithoutClashes(std::move(models), {});
		std::set<std::string> referenced;
		for (const Source &source : sources)
			if (source.kind == Kind::Terrain)
			{
				const TerrainImages images = ImagesOf(source.path);
				for (const auto &[place, heights] : images.heights)
					referenced.insert(heights);
				for (const auto &[place, paint] : images.paint)
					referenced.insert(paint);
				for (const auto &[place, mask] : images.plants)
					referenced.insert(mask);
				for (const auto &[place, mask] : images.biomes)
					referenced.insert(mask);
				for (const auto &[place, marks] : images.holes)
					referenced.insert(marks);
				for (const auto &[kind, maps] : images.over)
					for (const auto &[place, map] : maps)
						referenced.insert(map);
				referenced.insert(images.strays.begin(), images.strays.end());
			}

		// A library material a model refused this cook binds keeps its last cooked file, so the GLB
		// the record keeps for the model and the material it names stay of one cook.
		std::map<std::string, std::string> held;
		std::set<std::string> looseImages;
		const std::vector<Outcome> outcomes = ProcessAll(models);
		for (std::size_t index = 0; index < models.size(); ++index)
		{
			const Outcome &outcome = outcomes[index];
			referenced.insert(outcome.references.begin(), outcome.references.end());
			looseImages.insert(outcome.looseImages.begin(), outcome.looseImages.end());
			if (outcome.result != Result::Refused)
				continue;

			// Its earlier cook's materials stay, so the images they name do.
			if (const auto earlier = m_previous.sources.find(models[index]->path);
			    earlier != m_previous.sources.end())
				looseImages.insert(
				    earlier->second.looseImages.begin(), earlier->second.looseImages.end());
			for (const std::string &name : outcome.materials)
				if (const auto found = m_library.find(name);
				    found != m_library.end() && found->second.size() == 1)
					held.try_emplace(found->second.front(), models[index]->path);
		}

		// An image a library material names is cooked loose though a model references it too, since
		// the material reads the loose texture and the model only its own copy.
		std::set<std::string> materialImages = std::move(looseImages);
		for (const Source &source : sources)
			if (source.kind == Kind::Material)
				for (std::string &image :
				     MaterialImages(Core::ReadFile(m_source / source.path), source.path))
					materialImages.insert(std::move(image));
		std::vector<const Source *> others;
		for (const Source &source : sources)
		{
			if (source.kind == Kind::Model || source.kind == Kind::Terrain ||
			    (referenced.contains(source.path) && !materialImages.contains(source.path)))
				continue;
			if (const auto found = held.find(source.path);
			    found != held.end() && m_previous.sources.contains(source.path))
			{
				Core::Log(
				    Core::Severity::Warning, kCook,
				    "{}: kept as last cooked, since {}, which binds it, "
				    "was refused",
				    source.path, found->second);
				m_next.sources.insert(*m_previous.sources.find(source.path));
				continue;
			}
			others.push_back(&source);
		}
		ProcessAll(WithoutClashes(std::move(others), models));
		CookOpacities();
		CookPictures();
		for (const Source &source : sources)
			if (source.kind == Kind::Terrain)
				CookTerrain(source);
		CookNavigation();

		DeleteLostOutputs();
		Core::WriteFileDurably(
		    m_output / kRecordName, Serialise::YamlArchive::Write(m_next, kRecordVersion));
		Core::Log(
		    Core::Severity::Info, kCook, "{} cooked, {} unchanged, {} deleted, {} refused",
		    m_report.cooked.size(), m_report.skipped.size(), m_report.deleted.size(),
		    m_report.refusals.size());
		return std::move(m_report);
	}

  private:
	// The glTF files MetaHumans take as their models, which are cooked as theirs and not as models of
	// their own too.
	std::set<std::string> MetaHumanModels(const std::vector<Source> &sources) const
	{
		std::set<std::string> claimed;
		for (const Source &source : sources)
			if (IsMetaHuman(source.path))
				if (std::optional<std::string> model = MetaHumanModel(source.path))
					claimed.insert(std::move(*model));
		return claimed;
	}


	// A source that does not read, or names a model it may not, has none here: it is refused when it
	// is cooked, with its reason.
	std::optional<std::string> MetaHumanModel(const std::string &path) const
	{
		try
		{
			const MetaHumanSource source =
			    ReadMetaHumanSource(Core::AsText(Core::ReadFile(m_source / path)), path);
			return source.model.empty() ? std::nullopt
			                            : std::optional{MetaHumanModelPath(source, m_source, path)};
		}
		catch (const std::exception &)
		{
			return std::nullopt;
		}
	}


	void ReadRecord()
	{
		RegisterTypes();
		const std::optional<Bytes> bytes = Core::TryReadFile(m_output / kRecordName);
		if (!bytes)
			return;
		try
		{
			m_previous = Serialise::YamlArchive::Read<Record>(Core::AsText(*bytes), kRecordVersion);
		}
		catch (const std::exception &error)
		{
			throw std::runtime_error(
			    std::format(
			        "The cook record {} does not read: {}", (m_output / kRecordName).string(),
			        error.what()));
		}

		// Another cook's keys stand for what it wrote, not this one; its outputs stay named, to delete.
		// A loose image's key holds all the code that encodes it is given (ImageKey), so it stands
		// while that code is the same.
		const bool sameTextures = m_previous.textureCode == m_next.textureCode;
		if (m_previous.cook != m_next.cook || !sameTextures)
		{
			Core::Log(
			    Core::Severity::Info, kCook,
			    "the record is another cook's: every source{} is cooked again",
			    sameTextures ? " but the loose images" : "");
			for (auto &[path, entry] : m_previous.sources)
				if (!sameTextures || !HasExtension(path, kImageExtensions))
					entry.key.clear();
		}
	}


	// Every file in the source, sorted, hidden ones left out, refusing a name that breaks the rule.
	std::vector<Source> FindSources()
	{
		std::vector<std::string> files;
		for (auto entry = fs::recursive_directory_iterator{m_source};
		     entry != fs::recursive_directory_iterator{}; ++entry)
		{
			if (IsHidden(entry->path().filename()))
			{
				entry.disable_recursion_pending();
				continue;
			}
			std::string path = entry->path().lexically_relative(m_source).generic_string();

			// The watch cannot see a change to what a link out of the tree leads to, so the record
			// would go stale. A directory's link within it is not walked, its files being sources
			// at their own paths.
			if (entry->is_symlink() && !Core::FileWithin(m_source, path))
			{
				Refuse(
				    path,
				    std::format("{}: it is a symbolic link that leads out of the source tree", path));
				continue;
			}
			if (entry->is_regular_file())
				files.push_back(std::move(path));
		}
		std::ranges::sort(files);
		m_present = {files.begin(), files.end()};
		if (m_present.contains(std::string{kGameSettingsName}))
			m_gameSettings = SettingsLayer{
			    std::string{kGameSettingsName},
			    std::string{Core::AsText(Core::ReadFile(m_source / kGameSettingsName))}};

		std::vector<Source> sources;
		for (const std::string &path : files)
		{
			if (!FollowsNamingRule(path))
			{
				Refuse(
				    path, std::format(
				              "{}: its name breaks the content-file rule (kebab-case: lower-case words "
				              "and digits joined by hyphens)",
				              path));
				continue;
			}
			if (IsSettingsFile(path))
				continue;
			const fs::path relative{path};
			if (relative.begin()->string() == kMaterialsDirectory && path.ends_with(kMaterialExtension))
			{
				const std::string name = relative.filename().string();
				m_library[name.substr(0, name.size() - kMaterialExtension.size())].push_back(path);
			}
			if (path == kRecordName)
			{
				Refuse(path, std::format("{}: it has the cook record's name", path));
				continue;
			}
			Source source{path, Kind::Copy, {path}};
			const bool camera =
			    Geometry::IsGltf(path) && relative.begin()->string() == kCinematicsDirectory;
			if (!camera && (Geometry::IsGltf(path) || IsMetaHuman(path)))
			{
				const std::string model =
				    IsMetaHuman(path) ? path.substr(0, path.size() - kMetaHumanExtension.size()) +
				                            std::string{kModelOutputExtension}
				                      : path;
				source = {
				    path,
				    Kind::Model,
				    {WithExtension(model, kModelOutputExtension), CollisionPath(model),
				     WithExtension(model, kMeshletsOutputExtension)}};
				if (IsMetaHuman(path))
					source.outputs.insert(
					    source.outputs.end(), {WithExtension(model, Animation::kHeadRigExtension),
					                           WithExtension(model, Animation::kBodyRigExtension)});
			}
			else if (HasExtension(path, kImageExtensions) && relative.begin()->string() != kUiDirectory)
				source = {path, Kind::Image, {WithExtension(path, kTextureOutputExtension)}};
			else if (path.ends_with(kProfileExtension))
				source = {path, Kind::Profile, {WithExtension(path, kTextureOutputExtension)}};
			else if (path.ends_with(kMaterialExtension))
				source = {path, Kind::Material, {path}};
			else if (path.ends_with(kTerrainExtension))
				source = {path, Kind::Terrain, {}};
			sources.push_back(std::move(source));
		}
		return sources;
	}


	// The sources, less those refused for writing an output that another of them or one of the models
	// writes. The models have been processed already, so they keep their outputs.
	std::vector<const Source *> WithoutClashes(
	    std::vector<const Source *> sources, std::span<const Source *const> models)
	{
		std::map<std::string, std::vector<const Source *>> writers;
		const auto add = [&](std::span<const Source *const> list)
		{
			for (const Source *pSource : list)
				for (const std::string &output : pSource->outputs)
					writers[output].push_back(pSource);
		};
		add(sources);
		add(models);
		std::set<const Source *> clashing;
		for (const auto &[output, writing] : writers)
			if (writing.size() > 1)
				for (const Source *pSource : writing)
					if (std::ranges::find(models, pSource) == models.end() &&
					    clashing.insert(pSource).second)
						Refuse(
						    pSource->path, std::format(
						                       "{}: it and another source would both write {}",
						                       pSource->path, output));
		std::erase_if(sources, [&](const Source *pSource) { return clashing.contains(pSource); });
		return sources;
	}


	bool IsSettingsFile(const std::string &path) const
	{
		return path == kGameSettingsName ||
		       (path.ends_with(kSettingsExtension) &&
		        m_present.contains(path.substr(0, path.size() - kSettingsExtension.size())));
	}


	std::vector<SettingsLayer> LayersFor(const std::string &path) const
	{
		std::vector<SettingsLayer> layers{m_defaults};
		if (m_gameSettings)
			layers.push_back(*m_gameSettings);
		const std::string own = path + std::string{kSettingsExtension};
		if (m_present.contains(own))
			layers.push_back({own, std::string{Core::AsText(Core::ReadFile(m_source / own))}});
		return layers;
	}


	void Refuse(const std::string &path, const std::string &message)
	{
		Core::Log(Core::Severity::Error, kCook, "{}", message);
		m_report.refusals.push_back(message);
		if (const auto found = m_previous.sources.find(path); found != m_previous.sources.end())
			m_next.sources.insert(*found);
	}


	bool Unchanged(const std::string &path, const std::string &key) const
	{
		const auto found = m_previous.sources.find(path);
		return found != m_previous.sources.end() && found->second.key == key &&
		       std::ranges::all_of(found->second.outputs, StaysWithin) &&
		       found->second.written == WrittenHash(found->second.outputs);
	}


	std::string WrittenHash(std::span<const std::string> outputs) const
	{
		std::uint64_t hash = 0;
		for (const std::string &output : outputs)
		{
			const std::optional<Bytes> bytes = Core::TryReadFile(m_output / output);
			hash = Core::HashCombine(hash, bytes ? Core::Fnv1a64(*bytes) : kMissingFile);
		}
		return std::format("{:016x}", hash);
	}


	// Each source processed on the cook's threads, one a core, which a model's morph targets share
	// with the sources, its outcome taken in the order given.
	std::vector<Outcome> ProcessAll(std::span<const Source *const> sources)
	{
		std::vector<Outcome> outcomes(sources.size());
		ThreadBudget threads{Jobs::WorkerPool::DefaultThreads()};
		threads.ParallelFor(
		    sources.size(),
		    [&](std::size_t index) { outcomes[index] = Process(*sources[index], threads); });
		for (std::size_t index = 0; index < sources.size(); ++index)
			Take(*sources[index], outcomes[index]);
		return outcomes;
	}


	void Take(const Source &source, const Outcome &outcome)
	{
		switch (outcome.result)
		{
			case Result::Cooked:
				Core::Log(Core::Severity::Info, kCook, "cooked {}", source.path);
				m_report.cooked.push_back(source.path);
				m_next.sources[source.path] = outcome.entry;
				break;
			case Result::Skipped:
				m_report.skipped.push_back(source.path);
				m_next.sources[source.path] = outcome.entry;
				break;
			case Result::Refused: Refuse(source.path, outcome.refusal); break;
		}
	}


	// Reads only what no thread writes: the record read, the trees and the settings found.
	Outcome Process(const Source &source, ThreadBudget &threads) const
	{
		Outcome outcome;
		std::vector<std::string> &references = outcome.references;
		std::vector<std::string> &materials = outcome.materials;
		try
		{
			const Bytes bytes = Core::ReadFile(m_source / source.path);
			const std::vector<SettingsLayer> layers =
			    source.kind == Kind::Model || source.kind == Kind::Image ? LayersFor(source.path)
			                                                             : std::vector<SettingsLayer>{};

			// While its bytes are the same a model references the same files, so the record's list
			// stands for them, and an unchanged model is not parsed; but a MetaHuman's clip files are
			// found, not named, so its source, a page of YAML, is always read.
			if (const auto found = m_previous.sources.find(source.path);
			    found != m_previous.sources.end())
			{
				references = found->second.references;
				materials = found->second.materials;
			}
			std::string key = CookKey(bytes, m_source, references, materials, m_library, layers);
			if (source.kind == Kind::Image)
				key = ImageKey(key, source, ReadSettings(layers).textures);
			bool unchanged = !IsMetaHuman(source.path) && Unchanged(source.path, key);
			if (!unchanged && source.kind == Kind::Model)
			{
				ModelNames names = Names(bytes, m_source, source.path);
				references = std::move(names.references);
				materials = std::move(names.materials);
				key = CookKey(bytes, m_source, references, materials, m_library, layers);
				unchanged = Unchanged(source.path, key);
			}
			if (unchanged)
			{
				outcome.result = Result::Skipped;
				outcome.entry = m_previous.sources.at(source.path);
				outcome.looseImages = outcome.entry.looseImages;
				return outcome;
			}

			// A link in the output could lead anywhere, so nothing is written through one.
			for (const std::string &output : source.outputs)
				if (const auto link = LinkWithin(m_output, output))
					throw std::runtime_error(
					    std::format(
					        "{}: its output {} would be written through {}, a symbolic link in the "
					        "output",
					        source.path, output, *link));

			std::vector<std::string> outputs = source.outputs;
			switch (source.kind)
			{
				case Kind::Model:
				{
					ModelOutputs written = CookModel(source, bytes, layers, key, threads);
					outputs.insert(outputs.end(), written.materials.begin(), written.materials.end());
					outcome.looseImages = std::move(written.images);
					outcome.cutOuts = std::move(written.cutOuts);
					break;
				}
				case Kind::Image:
					Core::WriteFileDurably(
					    m_output / source.outputs.front(),
					    EncodeTexture(
					        bytes, source.path, LooseColourSpace(source.path),
					        ReadSettings(layers).textures));
					break;
				case Kind::Profile:
					Core::WriteFileDurably(
					    m_output / source.outputs.front(),
					    StoreHalfFloats(
					        ReadProfile(Core::AsText(bytes), source.path), kProfileSide, source.path));
					break;
				case Kind::Material:
					Core::WriteFileDurably(m_output / source.outputs.front(), CookedMaterial(bytes));
					break;
				case Kind::Terrain: break; // CookTerrain's, piece by piece.
				case Kind::Copy:
					if (source.path.ends_with(kControlExtension))
						Animation::ReadControlFile(Core::AsText(bytes), source.path);
					Core::WriteFileDurably(m_output / source.outputs.front(), bytes);
					break;
			}
			outcome.result = Result::Cooked;
			std::string written = WrittenHash(outputs);
			outcome.entry = RecordEntry{key,       std::move(outputs),  std::move(written), references,
			                            materials, outcome.looseImages, outcome.cutOuts};
			return outcome;
		}
		catch (const std::exception &error)
		{
			outcome.result = Result::Refused;
			outcome.refusal = error.what();
			return outcome;
		}
	}


	// What a model's cook wrote besides its three files: the library materials its glTF materials gave
	// values to, and the images those name; and the materials that cut it out.
	struct ModelOutputs
	{
		std::vector<std::string> materials;
		std::vector<std::string> images;
		std::vector<std::string> cutOuts;
	};


	// The model's collision and meshlet files, and a MetaHuman's rigs, are written before its GLB,
	// which names the cook key the meshlet file repeats, so a reader that finds the GLB finds the
	// others whole (docs/dense-geometry-and-ray-tracing.md, "The pair").
	ModelOutputs CookModel(
	    const Source &source, const Bytes &bytes, std::span<const SettingsLayer> layers,
	    const std::string &key, ThreadBudget &threads) const
	{
		const Settings settings = ReadSettings(layers);
		const fs::path directory = (m_source / source.path).parent_path();
		std::optional<MetaHumanSource> metaHuman;
		if (IsMetaHuman(source.path))
		{
			metaHuman = ReadMetaHumanSource(Core::AsText(bytes), source.path);
			AddClipFiles(*metaHuman, directory, source.path);
		}
		const bool ownModel = metaHuman && !metaHuman->model.empty();
		const Bytes converted =
		    metaHuman && !ownModel ? MetaHumanGlb(*metaHuman, directory, source.path) : Bytes{};
		std::vector<std::pair<std::string, Bytes>> rigs;
		if (metaHuman)
		{
			rigs.emplace_back(
			    source.outputs[kHeadRigOutput],
			    MetaHumanRig(directory / metaHuman->head, metaHuman->head, source.path));
			rigs.emplace_back(
			    source.outputs[kBodyRigOutput],
			    MetaHumanRig(directory / metaHuman->body, metaHuman->body, source.path));
		}

		// A MetaHuman's glTF is read by its GLB's name, which the reader takes by its extension; one
		// it takes of its own is read as a model at its path, whose files are beside it, and its
		// names are checked against the DNAs.
		const std::string modelPath =
		    ownModel ? MetaHumanModelPath(*metaHuman, m_source, source.path) : source.path;
		const Source reading{modelPath, source.kind, source.outputs};
		auto pFile = [&]
		{
			if (ownModel)
				return Geometry::GltfFile::Parse(
				    Core::ReadFile(m_source / modelPath), modelPath,
				    (m_source / modelPath).parent_path());
			if (metaHuman)
				return Geometry::GltfFile::Parse(converted, source.outputs.front(), directory);
			return Geometry::GltfFile::Parse(bytes, source.path, directory);
		}();
		if (ownModel)
			CheckMetaHumanModel(*metaHuman, directory, source.path, *pFile);
		if (settings.tree)
			pFile = Geometry::GltfFile::Parse(
			    Geometry::WriteTree(*pFile), source.outputs.front(), directory);
		for (const std::string &warning : CheckGarments(*pFile))
			Core::Log(Core::Severity::Warning, kCook, "{}", warning);
		const fastgltf::Asset &asset = pFile->Asset();
		RefuseMaterialExtensions(asset, modelPath);
		const std::vector<ColourSpace> spaces = ImageColourSpaces(asset, modelPath);
		std::vector<Bytes> images;
		images.reserve(asset.images.size());
		for (std::size_t index = 0; index < asset.images.size(); ++index)
		{
			const std::string name = std::format("{} image {}", modelPath, index);
			images.push_back(EncodeTexture(
			    ImageBytes(asset, asset.images[index], m_source, modelPath), name, spaces[index],
			    settings.textures));
			CheckModelImage(images.back(), name, spaces[index]);
		}
		std::vector<Geometry::LibraryMaterial> library;
		library.reserve(asset.materials.size());
		ModelOutputs outputs;
		std::vector<std::pair<std::string, Bytes>> filledMaterials;
		for (std::size_t index = 0; index < asset.materials.size(); ++index)
		{
			library.push_back(Bind(modelPath, index, asset.materials[index].name));
			if (std::optional<Filled> filled = Fill(reading, *pFile, index, library.back(), settings))
			{
				library.back().path = filled->path;
				// The skin the glTF gives, Blender's subsurface, makes it let light through too.
				library.back().thickness =
				    LetsLightThrough(Geometry::ReadMaterial(Core::AsText(filled->bytes), filled->path));
				for (const FillTexture &texture : filled->textures)
				{
					library.back().texCoordRoles.push_back(texture.uv);
					if (texture.slot == kNormalSlot)
						library.back().normalRole = texture.uv;
					if (HasExtension(texture.path, kImageExtensions))
						outputs.images.push_back(texture.path);
				}

				// Two materials of one name bind one library file and fill one path: alike, they share
				// it.
				const auto same = std::ranges::find(
				    filledMaterials, filled->path, &std::pair<std::string, Bytes>::first);
				if (same != filledMaterials.end())
				{
					if (same->second != filled->bytes)
						throw std::runtime_error(
						    std::format(
						        "{}: two materials named '{}' give their library material different "
						        "values; name them apart",
						        modelPath, asset.materials[index].name));
					continue;
				}
				outputs.materials.push_back(filled->path);
				filledMaterials.emplace_back(filled->path, std::move(filled->bytes));
			}
		}
		for (const Geometry::LibraryMaterial &material : library)
		{
			const auto filled = std::ranges::find(
			    filledMaterials, material.path, &std::pair<std::string, Bytes>::first);
			const Bytes read = filled != filledMaterials.end()
			                       ? filled->second
			                       : Core::ReadFile(m_source / material.path);
			if (Geometry::CutOutOf(Geometry::ReadMaterial(Core::AsText(read), material.path)) &&
			    std::ranges::find(outputs.cutOuts, material.path) == outputs.cutOuts.end())
				outputs.cutOuts.push_back(material.path);
		}
		const Bytes model = Geometry::CookModel(
		    *pFile, settings.lod, key, images,
		    {settings.uvSets, settings.colorSets, source.path + std::string{kSettingsExtension}},
		    library,
		    asset.animations.empty() ? std::vector<Geometry::ClipMarks>{}
		                             : ClipMarks(*pFile, settings.feet),
		    std::bind_front(&ThreadBudget::ParallelFor, &threads));
		const std::string &meshlets = source.outputs[2];
		const Bytes meshletFile = Geometry::WriteMeshletFile(
		    Geometry::CookMeshlets(
		        *Geometry::GltfFile::Parse(model, source.outputs[0]), settings.meshlets, key),
		    meshlets);

		const std::string &collision = source.outputs[1];
		Core::WriteFileDurably(
		    m_output / collision, Physics::WriteCollisionFile(Bake::CollisionShape(*pFile), collision));
		Core::WriteFileDurably(m_output / meshlets, meshletFile);
		for (const auto &[path, rig] : rigs)
			Core::WriteFileDurably(m_output / path, rig);
		for (const auto &[path, material] : filledMaterials)
			Core::WriteFileDurably(m_output / path, CookedMaterial(material));
		Core::WriteFileDurably(m_output / source.outputs[0], model);
		return outputs;
	}


	// A library material filled from its glTF material: the path it is written to beside the model's
	// GLB, its bytes, and the textures it took, which add their roles to the file's own.
	struct Filled
	{
		std::string path;
		Bytes bytes;
		std::vector<FillTexture> textures;
	};


	// The library material a glTF material is bound to, with what the glTF gives it where its file sets
	// none (FillMaterial); none when it gives nothing, so a material without them is the file as it
	// was.
	std::optional<Filled> Fill(
	    const Source &source, const Geometry::GltfFile &file, std::size_t index,
	    const Geometry::LibraryMaterial &bound, const Settings &settings) const
	{
		const fastgltf::Asset &asset = file.Asset();
		const fastgltf::Material &material = asset.materials[index];
		const std::vector<MaterialValue> values = MaterialValues(material, file.Subsurface(index));
		const std::vector<Geometry::MaterialTextureUse> textures = Geometry::MaterialTextures(material);
		if (values.empty() && textures.empty())
			return std::nullopt;
		const auto resolve = [&](const Geometry::MaterialTextureUse &use)
		{
			const fastgltf::Texture &texture = asset.textures.at(use.textureIndex);
			const auto image = texture.imageIndex ? texture.imageIndex : texture.basisuImageIndex;
			const auto *pUri =
			    image ? std::get_if<fastgltf::sources::URI>(&asset.images.at(*image).data) : nullptr;
			if (pUri == nullptr)
				throw std::runtime_error(
				    std::format(
				        "{}: material '{}' reads its {} texture from an image that is not a file "
				        "beside the model, which its library material cannot name; export the "
				        "images as files",
				        source.path, material.name, use.slot));
			if (use.texCoord >= std::max<std::size_t>(settings.uvSets.size(), 1))
				throw std::runtime_error(
				    std::format(
				        "{}: material '{}' reads texture coordinate set {} for its {} texture, which "
				        "uvSets gives no role",
				        source.path, material.name, use.texCoord, use.slot));
			return FillTexture{
			    std::string{use.slot}, ReferencePath(m_source, source.path, *pUri->uri),
			    use.texCoord < settings.uvSets.size() ? settings.uvSets[use.texCoord] : std::string{}};
		};
		const Bytes bytes = Core::ReadFile(m_source / bound.path);
		std::optional<FilledMaterial> filled = FillMaterial(
		    bytes, Geometry::ReadMaterial(Core::AsText(bytes), bound.path), values, textures, resolve);
		if (!filled)
			return std::nullopt;
		const std::string path = std::format(
		    "{}{}{}{}", WithExtension(source.outputs.front(), ""), kFilledMaterialJoin, material.name,
		    kMaterialExtension);
		return Filled{path, std::move(filled->bytes), std::move(filled->textures)};
	}


	// The library material a model's material binds by its name, and the roles it reads: each texture's
	// uv and its vertexColor. The file is read as the renderer reads it (Geometry::ReadMaterial), so
	// one it would refuse is refused here.
	Geometry::LibraryMaterial Bind(
	    const std::string &model, std::size_t index, std::string_view name) const
	{
		if (name.empty())
			throw std::runtime_error(
			    std::format(
			        "{}: material {} has no name, which would bind it to a library material", model,
			        index));
		const auto found = m_library.find(name);
		if (found == m_library.end())
			throw std::runtime_error(
			    std::format(
			        "{}: material '{}' has no library material: no {}{} under {}/", model, name, name,
			        kMaterialExtension, kMaterialsDirectory));
		if (found->second.size() > 1)
		{
			throw std::runtime_error(
			    std::format(
			        "{}: material '{}' is found more than once in the library: {}", model, name,
			        Core::Join(found->second, ", ")));
		}
		Geometry::LibraryMaterial material{found->second.front(), {}, {}, {}};
		try
		{
			const Geometry::MaterialDefinition definition = Geometry::ReadMaterial(
			    Core::AsText(Core::ReadFile(m_source / material.path)), material.path);
			for (const Geometry::MaterialTexture &texture : definition.textures)
			{
				material.texCoordRoles.push_back(texture.uv);
				if (texture.slot == kNormalSlot)
					material.normalRole = texture.uv;
			}
			material.colorRole = definition.vertexColor;
			material.thickness = LetsLightThrough(definition);
		}
		catch (const std::exception &error)
		{
			throw std::runtime_error(
			    std::format(
			        "{}: material '{}' binds {}, which does not read: {}", model, name, material.path,
			        error.what()));
		}
		return material;
	}


	// The opacity file of each model a material cuts out, once every material and texture is cooked.
	void CookOpacities()
	{
		std::vector<std::pair<std::string, const RecordEntry *>> models;
		for (const auto &[path, entry] : m_next.sources)
			if (!entry.cutOuts.empty())
				models.emplace_back(
				    WithExtension(entry.outputs.front(), kOpacityOutputExtension), &entry);
		ThreadBudget threads{Jobs::WorkerPool::DefaultThreads()};
		std::vector<Outcome> outcomes(models.size());
		threads.ParallelFor(
		    models.size(), [&](std::size_t index)
		    { outcomes[index] = CookOpacity(models[index].first, *models[index].second, threads); });
		for (std::size_t index = 0; index < models.size(); ++index)
			Take({models[index].first, Kind::Model, {models[index].first}}, outcomes[index]);
	}


	// Made of outputs alone, so its key is of their bytes: the GLB's cook, and each of its materials
	// that cuts it out with the texture it does so by. A texture that is not among them, another
	// mount's, has no bake.
	Outcome CookOpacity(const std::string &path, const RecordEntry &model, ThreadBudget &threads) const
	{
		Outcome outcome;
		try
		{
			struct Cut
			{
				Geometry::CutOut cutOut;
				Bytes texture;
			};
			std::map<std::string, Cut> cuts;
			std::uint64_t hash = Core::HashCombine(Core::Fnv1a64(path), Core::Fnv1a64(model.key));
			for (const std::string &material : model.cutOuts)
			{
				const std::optional<Bytes> bytes = Core::TryReadFile(m_output / material);
				const std::optional<Geometry::CutOut> cutOut =
				    bytes ? Geometry::CutOutOf(Geometry::ReadMaterial(Core::AsText(*bytes), material))
				          : std::nullopt;
				if (!cutOut || !StaysWithin(cutOut->texture) ||
				    !cutOut->texture.ends_with(kTextureOutputExtension))
					continue;
				std::optional<Bytes> texture = Core::TryReadFile(m_output / cutOut->texture);
				if (!texture)
					continue;
				hash = Core::HashCombine(hash, Core::Fnv1a64(material));
				hash = Core::HashCombine(hash, Geometry::HashOf(*cutOut));
				hash = Core::HashCombine(hash, Core::Fnv1a64(*texture));
				cuts.emplace(material, Cut{*cutOut, std::move(*texture)});
			}
			outcome.entry.key = std::format("{:016x}", hash);
			outcome.entry.outputs = {path};
			if (Unchanged(path, outcome.entry.key))
			{
				outcome.result = Result::Skipped;
				outcome.entry = m_previous.sources.at(path);
				return outcome;
			}
			if (m_present.contains(path))
				throw std::runtime_error(
				    std::format("{}: it has the name of a file the cook makes for a model", path));
			if (const auto link = LinkWithin(m_output, path))
				throw std::runtime_error(
				    std::format(
				        "{}: it would be written through {}, a symbolic link in the output", path,
				        *link));

			const std::string &glb = model.outputs.front();
			const auto pFile = Geometry::GltfFile::Parse(Core::ReadFile(m_output / glb), glb);
			Geometry::OpacityFile file{pFile->CookKey(), {}};
			std::map<std::string, std::vector<Geometry::AlphaLevel>> levels;
			for (const auto &[material, cut] : cuts)
				if (!levels.contains(cut.cutOut.texture))
					levels.emplace(cut.cutOut.texture, AlphaLevels(cut.texture, cut.cutOut.texture));
			const fastgltf::Asset &asset = pFile->Asset();
			for (std::uint32_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
				for (std::uint32_t index = 0; index < asset.meshes[mesh].primitives.size(); ++index)
				{
					const auto &material = asset.meshes[mesh].primitives[index].materialIndex;
					const auto cut =
					    material ? cuts.find(pFile->LibraryMaterial(*material)) : cuts.end();
					if (cut == cuts.end())
						continue;
					if (std::optional<Geometry::OpacityPart> part = Geometry::BakeOpacity(
					        *pFile, mesh, index, cut->second.cutOut,
					        levels.at(cut->second.cutOut.texture),
					        std::bind_front(&ThreadBudget::ParallelFor, &threads)))
						file.parts.push_back(std::move(*part));
				}
			Core::WriteFileDurably(m_output / path, Geometry::WriteOpacityFile(file));
			outcome.entry.written = WrittenHash(outcome.entry.outputs);
			outcome.result = Result::Cooked;
		}
		catch (const std::exception &error)
		{
			outcome.result = Result::Refused;
			outcome.refusal = error.what();
		}
		return outcome;
	}


	// A terrain's name: its source's path within terrain/, without its extension.
	static std::string TerrainName(const std::string &path)
	{
		if (!path.starts_with(kTerrainSourceDirectory))
			throw std::runtime_error(
			    std::format("{}: a terrain's source is under {}", path, kTerrainSourceDirectory));
		return path.substr(
		    kTerrainSourceDirectory.size(),
		    path.size() - kTerrainSourceDirectory.size() - kTerrainExtension.size());
	}


	// A terrain's images, in the directory of its source's name: each cluster's heights by its place,
	// and its paint by the material's name, which is the directory's it is in, and its place.
	struct TerrainImages
	{
		std::map<GridPlace, std::string> heights;
		std::map<std::pair<std::string, GridPlace>, std::string> paint;

		// By the kind's name, as paint is by the material's.
		std::map<std::pair<std::string, GridPlace>, std::string> plants;

		// By the biome's.
		std::map<std::pair<std::string, GridPlace>, std::string> biomes;

		// By its cluster's place.
		std::map<GridPlace, std::string> holes;

		// The maps laid over it, and what is among them by a name that is none of theirs.
		std::map<MapKind, GroundMaps::Files> over;
		std::vector<std::string> strays;
	};


	TerrainImages ImagesOf(const std::string &path) const
	{
		const std::string directory = path.substr(0, path.size() - kTerrainExtension.size()) + "/";
		TerrainImages images;
		for (auto file = m_present.lower_bound(directory);
		     file != m_present.end() && file->starts_with(directory); ++file)
		{
			std::string_view name = std::string_view{*file}.substr(directory.size());
			if (!name.ends_with(kTerrainImageExtension))
				continue;
			name.remove_suffix(kTerrainImageExtension.size());
			if (name.starts_with(kMapsDirectory) && name.substr(kMapsDirectory.size()).starts_with('/'))
			{
				if (const auto map = MapNamed(name.substr(kMapsDirectory.size() + 1)))
					images.over[map->first].emplace(map->second, *file);
				else
					images.strays.push_back(*file);
				continue;
			}
			const bool plants = name.starts_with(kPlantMasks);
			const bool biomes = name.starts_with(kBiomeMasks);
			if (plants || biomes)
				name.remove_prefix(plants ? kPlantMasks.size() : kBiomeMasks.size());
			const std::size_t slash = name.find('/');
			const std::optional<GridPlace> place =
			    PlaceNamed(slash == std::string_view::npos ? name : name.substr(slash + 1));
			if (!place)
				continue;
			if (slash == std::string_view::npos && (plants || biomes))
				continue;
			if (slash == std::string_view::npos)
				images.heights.emplace(*place, *file);
			else if (!plants && !biomes && name.substr(0, slash) == kHolesDirectory)
				images.holes.emplace(*place, *file);
			else
				(plants   ? images.plants
				 : biomes ? images.biomes
				          : images.paint)
				    .emplace(std::pair{std::string{name.substr(0, slash)}, *place}, *file);
		}
		return images;
	}


	struct OverMaps
	{
		std::shared_ptr<const GroundMaps> color;
		std::shared_ptr<const GroundMaps> normal;
	};


	// When a piece of a terrain is written: first most of them, then those that maps are laid in, a few
	// at a time, and last what is made of the others, or names them to a running game.
	enum class Pass : std::uint8_t
	{
		First,
		Maps,
		Last
	};


	// One thing a terrain is cooked to, or a tree besides its model, a source of its own in the record
	// by its first output, so that a change to the ground cooks again only what is made from the
	// samples it changed.
	struct TerrainPiece
	{
		std::vector<std::string> outputs;
		std::uint64_t key{};

		// Writes them, given the key as the record has it.
		std::function<void(const std::string &key)> write;

		Pass pass{Pass::First};
	};


	// The pictures of each tree (DrawPictures), once every material and texture is cooked. One after
	// another, as each takes every thread there is.
	void CookPictures()
	{
		std::vector<std::pair<std::string, const RecordEntry *>> trees;
		for (const auto &[path, entry] : m_next.sources)
			if (Geometry::IsGltf(path) && m_present.contains(path) &&
			    ReadSettings(LayersFor(path)).tree)
				trees.emplace_back(path, &entry);
		std::vector<Outcome> outcomes;
		std::vector<Source> sources;
		for (const auto &[path, pEntry] : trees)
		{
			const TerrainPiece piece = PicturesPiece(path, *pEntry);
			outcomes.push_back(CookPiece(piece));
			sources.push_back({piece.outputs.front(), Kind::Model, piece.outputs});
		}
		for (std::size_t index = 0; index < sources.size(); ++index)
			Take(sources[index], outcomes[index]);
	}


	// A material's part in its tree's pictures: its colour, with no texture where that is another
	// mount's, and what of its light the picture program takes for all that is like it.
	struct PictureSurface
	{
		PictureMaterial material;
		float roughness{0.0f};
		float through{0.0f};
	};


	PictureSurface PictureSurfaceOf(
	    const std::string &path, std::span<const std::string> colourRoles, std::uint64_t &key) const
	{
		const Bytes bytes = Core::ReadFile(m_output / path);
		key = Core::HashCombine(key, Core::Fnv1a64(bytes));
		const Geometry::MaterialDefinition definition =
		    Geometry::ReadMaterial(Core::AsText(bytes), path);
		const auto value = [&](std::string_view name, const glm::vec4 &none)
		{
			const auto found =
			    std::ranges::find(definition.parameters, name, &Geometry::MaterialParameter::name);
			return found != definition.parameters.end() ? found->value : none;
		};
		const auto levels = [&](std::string_view slot) -> std::vector<TextureLevel>
		{
			const auto found =
			    std::ranges::find(definition.textures, slot, &Geometry::MaterialTexture::slot);
			if (found == definition.textures.end() || !StaysWithin(found->path) ||
			    !found->path.ends_with(kTextureOutputExtension))
				return {};
			const std::optional<Bytes> texture = Core::TryReadFile(m_output / found->path);
			if (!texture)
				return {};
			key = Core::HashCombine(key, Core::Fnv1a64(*texture));
			return ColourLevels(*texture, found->path);
		};
		PictureSurface surface;
		surface.through = value(kThroughParameter, glm::vec4{0.0f}).x;
		surface.material.leaf = surface.through > 0.0f;
		const std::string_view colours = definition.vertexColor.empty()
		                                     ? Geometry::kDefaultColorRole
		                                     : std::string_view{definition.vertexColor};
		surface.material.coloured = std::ranges::find(colourRoles, colours) != colourRoles.end();
		surface.material.tint = glm::vec3{value("baseColor", glm::vec4{1.0f})};
		surface.material.colour = levels("baseColor");
		constexpr std::uint8_t kFull = 255;
		if (surface.material.colour.empty())
			surface.material.colour.push_back({1, 1, {kFull, kFull, kFull, kFull}});

		// The mean of its map is its coarsest level's.
		surface.roughness = value("metallicRoughness", glm::vec4{0.0f, 1.0f, 0.0f, 0.0f}).y;
		if (const std::vector<TextureLevel> orm = levels("orm"); !orm.empty())
			surface.roughness *= static_cast<float>(orm.back().pixels[1]) / float{kFull};
		return surface;
	}


	TerrainPiece PicturesPiece(const std::string &path, const RecordEntry &model) const
	{
		const std::string &glb = model.outputs.front();
		const std::string material = Geometry::TreePicturesPath(glb);
		const std::string name = material.substr(0, material.size() - kMaterialExtension.size());
		const std::string colour = std::format("{}-color{}", name, kTextureOutputExtension);
		const std::string surface = std::format("{}-surface{}", name, kTextureOutputExtension);
		std::uint64_t key = Core::HashCombine(Core::Fnv1a64(material), Core::Fnv1a64(model.key));
		auto pSurfaces = std::make_shared<std::vector<PictureSurface>>();
		const auto pCooked = Geometry::GltfFile::Parse(Core::ReadFile(m_output / glb), glb);
		for (std::size_t index = 0; index < pCooked->Asset().materials.size(); ++index)
			pSurfaces->push_back(
			    PictureSurfaceOf(pCooked->LibraryMaterial(index), pCooked->Sets(0).colors, key));
		return {
		    {material, colour, surface},
		    key,
		    [this, path, glb, material, colour, surface, pSurfaces](const std::string & /*key*/)
		    {
			    const auto pSource = Geometry::GltfFile::Parse(
			        Core::ReadFile(m_source / path), path, (m_source / path).parent_path());
			    std::vector<PictureMaterial> materials;
			    float leafRoughness = 1.0f;
			    float restRoughness = 1.0f;
			    float through = 0.0f;
			    for (const PictureSurface &each : *pSurfaces)
			    {
				    materials.push_back(each.material);
				    (each.material.leaf ? leafRoughness : restRoughness) = each.roughness;
				    through = std::max(through, each.through);
			    }
			    ThreadBudget threads{Jobs::WorkerPool::DefaultThreads()};
			    const Pictures pictures = DrawPictures(
			        *Geometry::GltfFile::Parse(Geometry::WriteTree(*pSource), glb), materials,
			        kPicturesAcross, kPictureSide,
			        std::bind_front(&ThreadBudget::ParallelFor, &threads));
			    const auto all = static_cast<std::uint32_t>(Jobs::WorkerPool::DefaultThreads());
			    Core::WriteFileDurably(
			        m_output / colour, EncodeLevels(pictures.colour, colour, ColourSpace::Srgb, all));
			    Core::WriteFileDurably(
			        m_output / surface,
			        EncodeLevels(pictures.surface, surface, ColourSpace::Linear, all));
			    Core::WriteFileDurably(
			        m_output / material,
			        Core::AsBytes(
			            std::format(
			                "version: 1\nprogram: picture\nparameters:\n"
			                "  - {{name: ball, value: [{}, {}, {}, {}]}}\n"
			                "  - {{name: box, value: [{}, {}, {}, 0]}}\n"
			                "  - {{name: grid, value: [{}, {}, {}, {}]}}\n"
			                "  - {{name: leaf, value: [{}, {}, {}, 0]}}\n"
			                "textures:\n  - {{slot: colour, path: {}}}\n  - {{slot: surface, path: "
			                "{}}}\n",
			                pictures.middle.x, pictures.middle.y, pictures.middle.z, pictures.radius,
			                pictures.half.x, pictures.half.y, pictures.half.z,
			                1.0f / (static_cast<float>(kPicturesAcross) * 2.0f * pictures.radius),
			                kPicturesAcross, kPictureSide, pictures.colour.size(), leafRoughness,
			                restRoughness, through, colour, surface)));
		    }};
	}


	// Each tile's model from its own samples and those round them, its material and the textures of its
	// weights from its paint and what its slopes and heights have there, each cluster's collision from
	// its own, and the index of them (docs/terrain.md, "The files"). shortcut: every image is decoded,
	// and every tile's weights worked out, each time the cook runs, to key each tile; keep the images'
	// own hashes in the record once a world has hundreds.
	void CookTerrain(const Source &source)
	{
		std::vector<TerrainPiece> pieces;
		std::vector<std::string> directories;
		try
		{
			const std::string name = TerrainName(source.path);
			directories = {
			    std::format("{}/{}{}/", kModelsDirectory, kTerrainSourceDirectory, name),
			    std::format("{}/{}{}/", kCollisionDirectory, kTerrainSourceDirectory, name),
			    std::format("{}/{}{}/", kMaterialsDirectory, kTerrainSourceDirectory, name),
			    std::format("{}/{}{}/", kTexturesDirectory, kTerrainSourceDirectory, name),
			    std::format("{}/{}{}/", kGroupsDirectory, kTerrainSourceDirectory, name)};
			ThreadBudget threads{Jobs::WorkerPool::DefaultThreads()};
			std::vector<GroundLayer> layers;
			std::vector<std::string> warnings;
			OverMaps over;
			pieces = TerrainPieces(source.path, name, directories, layers, warnings, over, threads);
			std::vector<Outcome> outcomes(pieces.size());
			ThreadBudget few{kMapsAtOnce - 1};
			for (const Pass pass : {Pass::First, Pass::Maps, Pass::Last})
				(pass == Pass::Maps ? few : threads)
				    .ParallelFor(
				        pieces.size(),
				        [&](std::size_t index)
				        {
					        if (pieces[index].pass == pass)
						        outcomes[index] = CookPiece(pieces[index]);
				        });
			for (std::size_t index = 0; index < pieces.size(); ++index)
				Take(
				    {pieces[index].outputs.front(), Kind::Terrain, pieces[index].outputs},
				    outcomes[index]);
			if (std::ranges::any_of(
			        outcomes, [](const Outcome &outcome) { return outcome.result == Result::Cooked; }))
			{
				WarnOfRelief(source.path, layers);
				for (const auto &pMaps : {over.color, over.normal})
					for (std::string &warning : pMaps->Warnings())
						warnings.push_back(std::move(warning));
				for (const std::string &warning : warnings)
					Core::Log(Core::Severity::Warning, kCook, "{}", warning);
			}
		}
		catch (const std::exception &error)
		{
			// What it was last cooked to is kept, as any refused source's is.
			Refuse(source.path, error.what());
			for (const auto &[path, entry] : m_previous.sources)
				if (!m_present.contains(path) && (std::ranges::any_of(
				                                      directories, [&](const std::string &directory)
				                                      { return path.starts_with(directory); }) ||
				                                  path == TerrainIndexPath(source.path)))
					m_next.sources.try_emplace(path, entry);
		}
	}


	// The meshes walkers go by, made of the collision and the definitions as cooked, so last. A mesh at
	// a time, its tiles over the threads, since a cluster's ground takes some hundreds of megabytes.
	void CookNavigation()
	{
		// Those it has stay until it is known which are asked for, and what the source no longer has
		// asks for none.
		const std::string directory = std::format("{}/", Ai::kNavigationDirectory);
		std::set<std::string> earlier;
		for (const auto &[path, entry] : m_previous.sources)
			if (path.starts_with(directory) && m_next.sources.try_emplace(path, entry).second)
				earlier.insert(path);
		DeleteLostOutputs();
		try
		{
			const std::vector<Bake::NavigationFile> files = Bake::NavigationFiles(m_output);
			for (const std::string &path : earlier)
				m_next.sources.erase(path);
			ThreadBudget threads{Jobs::WorkerPool::DefaultThreads()};
			for (const Bake::NavigationFile &file : files)
				Take(
				    {file.output, Kind::Terrain, {file.output}},
				    CookPiece(
				        {{file.output},
				         file.key,
				         [&](const std::string & /*key*/)
				         {
					         Core::WriteFileDurably(
					             m_output / file.output,
					             file.bake(std::bind_front(&ThreadBudget::ParallelFor, &threads)));
				         }}));
		}
		catch (const std::exception &error)
		{
			Refuse(std::string{Ai::kNavigationDefinitions}, error.what());
		}
	}


	static std::string TerrainIndexPath(const std::string &path)
	{
		return path.starts_with(kTerrainSourceDirectory)
		           ? std::format(
		                 "{}/{}{}", Geometry::kTerrainDirectory, TerrainName(path), kSettingsExtension)
		           : std::string{};
	}


	// The ground's materials are blended by the height in their colour's alpha, so one that says how
	// deep that goes and has none, or has one and does not say, is likely a mistake. A colour that
	// another mount has is not looked at.
	void WarnOfRelief(const std::string &path, std::span<const GroundLayer> layers) const
	{
		for (const GroundLayer &layer : layers)
		{
			const std::optional<Bytes> color = StaysWithin(layer.colorMap)
			                                       ? Core::TryReadFile(m_output / layer.colorMap)
			                                       : std::nullopt;
			if (!color)
				continue;
			const std::vector<Geometry::AlphaLevel> levels = AlphaLevels(*color, layer.colorMap);
			const auto [least, most] = std::ranges::minmax(levels.front().alpha);
			if ((least != most) != (layer.relief > 0.0f))
				Core::Log(
				    Core::Severity::Warning, kCook, "{}: {} has {}", path, layer.colorMap,
				    least == most
				        ? "no relief in its alpha, whose depth its material gives, so what lies "
				          "beside it does not run into it"
				        : "relief in its alpha, whose depth its material does not give");
		}
	}


	// What a tile is laid of: its materials, and which of the terrain's each square is most.
	struct TileGround
	{
		std::vector<std::uint8_t> materials;
		std::vector<std::uint8_t> strongest;

		// Its road's, without the image itself.
		std::optional<StripImage> strip;
		std::uint64_t hash{};

		// Of its samples and those round them.
		std::uint64_t heights{};

		// The kinds of plant it has any of, the channels of their cover and its hash.
		PlantKinds plants{};
		std::size_t channels{0};
		std::uint64_t cover{};

		// The strongest biome of each square, none without biomes.
		std::vector<std::uint8_t> biomes{};

		// Which each of its blocks has any of, as the index has them.
		std::optional<std::string> blocks{};
	};


	// A material far ground is made of, its maps read when a tile first wants it.
	struct FarLayer
	{
		// Its maps', none where another mount has either.
		std::optional<std::uint64_t> hash;
		std::once_flag read;
		FarMaterial material;
	};


	// By the terrain's materials.
	std::shared_ptr<std::vector<FarLayer>> FarLayersOf(std::span<const GroundLayer> layers) const
	{
		auto far = std::make_shared<std::vector<FarLayer>>(layers.size());
		for (std::size_t index = 0; index < layers.size(); ++index)
		{
			const std::optional<Bytes> color = CookedMap(layers[index].colorMap);
			const std::optional<Bytes> orm = CookedMap(layers[index].ormMap);
			if (color && orm)
				(*far)[index].hash = Core::HashCombine(Core::Fnv1a64(*color), Core::Fnv1a64(*orm));
		}
		return far;
	}


	// A map this cook has made, empty for no map, and none for one that another mount has. The output
	// may still have one whose source is gone.
	std::optional<Bytes> CookedMap(const std::string &map) const
	{
		if (map.empty())
			return Bytes{};
		const bool here =
		    StaysWithin(map) && (m_present.contains(map) ||
		                         std::ranges::any_of(
		                             kImageExtensions, [&](std::string_view extension)
		                             { return m_present.contains(WithExtension(map, extension)); }));
		return here ? Core::TryReadFile(m_output / map) : std::nullopt;
	}


	// What the colour of a tile's ground is made from, all of whose materials' maps are here: its key,
	// and the materials by their places in the terrain's list, read when it is first asked for.
	struct TileColour
	{
		std::uint64_t key{0};
		std::function<std::vector<const FarMaterial *>()> made;
	};


	TileColour ColourOf(
	    const TerrainSource &terrain, std::uint64_t measures, const TileGround &ground,
	    const std::vector<GroundLayer> &layers, std::shared_ptr<std::vector<FarLayer>> maps) const
	{
		std::uint64_t key =
		    Core::HashCombine(Core::HashCombine(measures, Core::Fnv1a64(kFarWord)), ground.hash);
		std::vector<GroundLayer> own(layers.size());
		for (const std::uint8_t material : ground.materials)
		{
			const GroundLayer &layer = own[material] = layers[material];
			key = Core::HashCombine(Core::HashCombine(key, material), *(*maps)[material].hash);
			for (const float value :
			     {layer.repeat, layer.relief, layer.baseColor.r, layer.baseColor.g, layer.baseColor.b})
				key = Core::HashCombine(key, std::bit_cast<std::uint32_t>(value));
		}
		return {
		    key, [this, materials = ground.materials, own = std::move(own), maps = std::move(maps),
		          texel = double{terrain.spacing} / kPaintTexels]
		    {
			    std::vector<const FarMaterial *> made(own.size());
			    for (const std::uint8_t material : materials)
			    {
				    FarLayer &layer = (*maps)[material];
				    std::call_once(
				        layer.read,
				        [&]
				        {
					        layer.material = ReadFarMaterial(
					            own[material], CookedMap(own[material].colorMap).value_or(Bytes{}),
					            CookedMap(own[material].ormMap).value_or(Bytes{}), texel);
				        });
				    made[material] = &layer.material;
			    }
			    return made;
		    }};
	}


	static std::vector<glm::vec4> LaidOver(
	    const GroundMaps &over, const GridPlace &tile, std::uint32_t side, ThreadBudget &threads)
	{
		return over.Lay(tile, side, std::bind_front(&ThreadBudget::ParallelFor, &threads));
	}


	static std::uint32_t MapThreads()
	{
		return static_cast<std::uint32_t>(
		    std::max<std::size_t>(Jobs::WorkerPool::DefaultThreads() / kMapsAtOnce, 1));
	}


	// What the maps of a kind laid over a tile have, which are judged by what they are over.
	TerrainPiece OverPiece(
	    const std::string &output, ColourSpace space, const GridPlace &tile,
	    std::function<std::vector<const FarMaterial *>()> made,
	    std::shared_ptr<const TerrainField> field, std::shared_ptr<const TerrainPaint> paint,
	    std::shared_ptr<const GroundMaps> over, ThreadBudget &threads) const
	{
		const GroundMaps::Laid laid = over->On(tile);
		return {
		    {output},
		    laid.key,
		    [this, output, space, tile, side = laid.side, made = std::move(made),
		     field = std::move(field), paint = std::move(paint), over = std::move(over),
		     &threads](const std::string & /*key*/)
		    {
			    std::vector<glm::vec3> means;
			    for (const FarMaterial *pMaterial : made())
				    means.push_back(pMaterial == nullptr ? glm::vec3{0.0f} : pMaterial->mean);
			    over->Judge(tile, field->Patch(tile), paint->Tile(tile), means);
			    Core::WriteFileDurably(
			        m_output / output, EncodeLevels(
			                               LevelsOf(LaidOver(*over, tile, side, threads), side, space),
			                               output, space, MapThreads()));
		    },
		    Pass::Maps};
	}


	// A tile's far image, for a tile all of whose materials' maps are here. It is made again where the
	// ground round it changes, which may hide the sky from it.
	TerrainPiece FarPiece(
	    const std::string &output, const GridPlace &tile, const TerrainSource &terrain,
	    const std::map<GridPlace, TileGround> &grounds, TileColour colour,
	    std::shared_ptr<const TerrainField> field, std::shared_ptr<const TerrainPaint> paint,
	    std::shared_ptr<const GroundMaps> over, ThreadBudget &threads) const
	{
		const TileGround &ground = grounds.at(tile);
		const GroundMaps::Laid laid = over->On(tile);
		std::uint64_t key = laid.side == 0 ? colour.key : Core::HashCombine(colour.key, laid.key);
		for (const std::int32_t row : {-1, 0, 1})
			for (const std::int32_t column : {-1, 0, 1})
			{
				const auto beside = grounds.find({tile.row + row, tile.column + column});
				key = Core::HashCombine(key, beside == grounds.end() ? 0 : beside->second.heights);
			}
		return {
		    {output},
		    key,
		    [this, output, tile, terrain, materials = ground.materials, made = std::move(colour.made),
		     field = std::move(field), paint = std::move(paint), over = std::move(over),
		     isOver = laid.side != 0, &threads](const std::string & /*key*/)
		    {
			    const std::vector<const FarMaterial *> own = made();
			    const TileWeights weights = paint->Tile(tile);
			    std::vector<glm::vec4> laid;
			    if (isOver)
				    laid = LaidOver(*over, tile, weights.side, threads);
			    Core::WriteFileDurably(
			        m_output / output, StoreLevels(
			                               FarImage(
			                                   terrain, tile, weights, materials, own,
			                                   SkySeen(terrain, *field, tile), laid),
			                               output, ColourSpace::Srgb));
		    },
		    laid.side == 0 ? Pass::First : Pass::Maps};
	}


	// What the normal maps laid over a cluster's tiles have, as an image for its far model.
	TerrainPiece ClusterOverPiece(
	    const std::string &output, const std::vector<GridPlace> &tiles, const TerrainSource &terrain,
	    std::shared_ptr<const GroundMaps> over, ThreadBudget &threads) const
	{
		std::uint64_t key = Core::Fnv1a64(kOverNormalWord);
		for (const GridPlace &tile : tiles)
			key = Core::HashCombine(key, over->On(tile).key);
		std::uint32_t side = terrain.squares * kPaintTexels;
		while (side * terrain.tiles > kClusterFarTexels && side % 2 == 0)
			side /= 2;
		return {
		    {output},
		    key,
		    [this, output, tiles, side, across = terrain.tiles, over = std::move(over),
		     &threads](const std::string & /*key*/)
		    {
			    const std::uint32_t whole = side * across;
			    std::vector<glm::vec4> texels(std::size_t{whole} * whole);
			    for (std::size_t index = 0; index < tiles.size(); ++index)
			    {
				    if (over->On(tiles[index]).side == 0)
					    continue;
				    const std::vector<glm::vec4> laid = LaidOver(*over, tiles[index], side, threads);
				    const std::size_t corner =
				        (((index / across) * whole) + (index % across)) * std::size_t{side};
				    for (std::size_t row = 0; row < side; ++row)
					    std::copy_n(
					        laid.begin() + static_cast<std::ptrdiff_t>(row * side), side,
					        texels.begin() + static_cast<std::ptrdiff_t>(corner + (row * whole)));
			    }
			    Core::WriteFileDurably(
			        m_output / output, EncodeLevels(
			                               LevelsOf(std::move(texels), whole, ColourSpace::Linear),
			                               output, ColourSpace::Linear, MapThreads()));
		    },
		    Pass::Maps};
	}


	// A cluster's far image, made of its tiles', row after row, whose keys together are given, and the
	// material that lays it on a model of the whole cluster, its corner of least X and Z at the origin.
	TerrainPiece ClusterFarPiece(
	    const std::string &material, const std::string &image, std::vector<std::string> tiles,
	    std::uint64_t key, const TerrainSource &terrain, const std::optional<TileOver> &over) const
	{
		const std::string text = Geometry::WriteMaterial(TileMaterial(
		    {}, {}, double{terrain.spacing} * terrain.squares * terrain.tiles, image, std::nullopt,
		    std::nullopt, std::nullopt, over));
		return {
		    {material, image},
		    Core::HashCombine(key, Core::Fnv1a64(text)),
		    [this, material, image, text, across = terrain.tiles,
		     tiles = std::move(tiles)](const std::string & /*key*/)
		    {
			    std::vector<std::vector<TextureLevel>> read;
			    read.reserve(tiles.size());
			    for (const std::string &tile : tiles)
				    read.push_back(ColourLevels(Core::ReadFile(m_output / tile), tile));
			    Core::WriteFileDurably(
			        m_output / image,
			        StoreLevels(ClusterFarImage(read, across), image, ColourSpace::Srgb));
			    Core::WriteFileDurably(m_output / material, Core::AsBytes(text));
		    },
		    Pass::Last};
	}


	// The roads of a terrain of that name.
	Roads RoadsOf(const std::string &name, double spacing) const
	{
		const std::string directory = std::format("{}{}/", kRoadsDirectory, name);
		std::vector<RoadSource> roads;
		for (auto file = m_present.lower_bound(directory);
		     file != m_present.end() && file->starts_with(directory); ++file)
			if (file->ends_with(kSettingsExtension) && file->find('/', directory.size()) == file->npos)
				roads.push_back(ReadRoad(Core::AsText(Core::ReadFile(m_source / *file)), *file));
		return {std::move(roads), spacing};
	}


	// A library material's textures, each where the cook puts it.
	static GroundLayer WithCookedMaps(GroundLayer layer)
	{
		for (std::string *pMap : {&layer.colorMap, &layer.normalMap, &layer.ormMap})
			if (HasExtension(*pMap, kImageExtensions))
				*pMap = WithExtension(*pMap, kTextureOutputExtension);
		return layer;
	}


	// The roads' strips, by their materials' names.
	std::map<std::string, GroundLayer> StripsOf(const Roads &roads) const
	{
		std::map<std::string, GroundLayer> strips;
		for (const RoadSource &road : roads.Sources())
			if (!road.strip.empty() && !strips.contains(road.strip))
			{
				const std::string file = Bind(road.path, 0, road.strip).path;
				strips.emplace(
				    road.strip,
				    WithCookedMaps(ReadRoadStrip(
				        Geometry::ReadMaterial(Core::AsText(Core::ReadFile(m_source / file)), file),
				        file)));
			}
		return strips;
	}


	// A model whose parts that have colours are to have the sky each of their corners sees for them
	// (ShadeBySky): where its origin is from its cluster's corner, and the library's materials for its
	// parts, in their order.
	struct ShadedModel
	{
		std::string model;
		std::vector<Geometry::ModelPart> parts;
		glm::dvec3 origin{0.0};
		std::vector<Geometry::LibraryMaterial> library;
	};


	// What a cluster has of its terrain's roads besides its ground, from its corner of least X and Z.
	struct RoadWorks
	{
		// Of its group, a line each.
		std::vector<std::string> entities;

		// What of them is solid: the bridges, and all that stands beside a road as one mesh, since each
		// of thousands of parts would take from what Jolt can number.
		std::vector<Physics::ShapeDefinition> bridges;
		Physics::ShapeDefinition beside;

		// To be made once all that is solid round them is known.
		std::vector<ShadedModel> shaded;
	};


	// A source file a road names, by its directory and name.
	std::string RoadFile(
	    const RoadSource &road, std::string_view directory, const std::string &name) const
	{
		std::string file = std::format("{}{}{}", directory, name, kSettingsExtension);
		if (!m_present.contains(file))
			throw std::runtime_error(
			    std::format("{}: it has '{}', and there is no {}", road.path, name, file));
		return file;
	}


	// A model a road's file names, as it is cooked, and what is solid of it. It has been cooked by now.
	std::pair<std::string, Physics::ShapeDefinition> RoadModel(
	    const std::string &path, const std::string &model, bool solid) const
	{
		if (!m_present.contains(model) || !Geometry::IsGltf(model))
			throw std::runtime_error(std::format("{}: there is no model {}", path, model));
		Physics::ShapeDefinition shape;
		if (solid)
			shape = Physics::ReadCollisionFile(
			    Core::ReadFile(m_output / CollisionPath(model)), CollisionPath(model));
		return {WithExtension(model, kModelOutputExtension), std::move(shape)};
	}


	static std::string RoadEntity(
	    const std::string &id, const std::string &model, const glm::dvec3 &place,
	    const glm::dmat3 &turn)
	{
		const glm::dvec3 angles = AnglesOf(turn);
		return std::format(
		    "  - {{id: {}, parent: {}, transform: {{translation: [{:.4f}, {:.4f}, {:.4f}], rotation: "
		    "[{:.6f}, {:.6f}, {:.6f}]}}, mesh: {{model: {}}}}}\n",
		    id, kRoadsWord, place.x, place.y, place.z, angles.x, angles.y, angles.z, model);
	}


	// Adds the triangles of a model's shape where it stands.
	static void AddSolid(
	    Physics::ShapeDefinition &mesh, const Physics::ShapeDefinition &model, const glm::dvec3 &place,
	    const glm::dmat3 &turn)
	{
		mesh.kind = Physics::ShapeKind::Mesh;
		for (const Physics::ShapeDefinition &part : model.parts)
		{
			const bool hull = part.kind == Physics::ShapeKind::ConvexHull;
			const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
			for (const glm::vec3 &vertex : hull ? part.points : part.vertices)
				mesh.vertices.emplace_back(
				    place + (turn * glm::dvec3{part.offset + (part.turn * vertex)}));
			for (const std::uint32_t index :
			     hull ? Physics::ConvexHullTriangles(part.points) : part.indices)
				mesh.indices.push_back(base + index);
		}
	}


	// The library material of a road or a bridge, with its place in the library and the metres a repeat
	// of it covers, one where it does not say.
	struct DeckMaterial
	{
		Geometry::LibraryMaterial library;
		Geometry::MaterialDefinition definition;
		double repeat{1.0};
	};


	DeckMaterial DeckMaterialOf(const std::string &path, const std::string &name) const
	{
		DeckMaterial material{Bind(path, 0, name), {}};
		material.definition = Geometry::ReadMaterial(
		    Core::AsText(Core::ReadFile(m_source / material.library.path)), material.library.path);
		const auto ground = std::ranges::find(
		    material.definition.parameters, kGroundParameter, &Geometry::MaterialParameter::name);
		if (ground != material.definition.parameters.end() && ground->value.x > 0.0f)
			material.repeat = double{ground->value.x};
		return material;
	}


	// A library material changed for a deck, as a piece of its own by that name.
	void ChangeMaterial(
	    DeckMaterial &material, std::string path, std::vector<TerrainPiece> &pieces) const
	{
		material.library.path = std::move(path);
		const std::string changed = Geometry::WriteMaterial(material.definition);
		const std::span<const std::byte> bytes = Core::AsBytes(changed);
		const Bytes text = CookedMaterial({bytes.begin(), bytes.end()});
		if (std::ranges::none_of(
		        pieces, [&](const TerrainPiece &piece)
		        { return piece.outputs.front() == material.library.path; }))
			pieces.push_back(
			    {{material.library.path},
			     Core::Fnv1a64(text),
			     [this, text, path = material.library.path](const std::string & /*key*/)
			     { Core::WriteFileDurably(m_output / path, text); }});
	}


	// A bridge or a tunnel built along a run of a road: its model, a piece, and its shape, the road on
	// it of what the road is of and the rest of its own material. A tunnel is darker the less of the
	// sky is seen from in it, where its materials are the default program's.
	void BuildDeck(
	    const std::string &model, const RoadSource &road, double repeat, const std::string &surface,
	    const std::string &path, const std::string &material, bool tunnel,
	    const std::function<Deck(const DeckMaterials &)> &shape,
	    std::span<const std::string> directories, std::uint64_t settled, const Settings &settings,
	    const glm::dvec3 &corner, RoadWorks &works, std::vector<TerrainPiece> &pieces) const
	{
		const bool strip = !road.strip.empty();
		const std::string &laid = strip ? road.strip : road.material;
		DeckMaterial top = DeckMaterialOf(road.path, laid);
		const DeckMaterial rest = DeckMaterialOf(path, material);

		// The strip whole, with no ground to show where its edge has broken away.
		if (strip)
			std::erase_if(
			    top.definition.parameters, [](const Geometry::MaterialParameter &parameter)
			    { return parameter.name == kCutParameter; });
		DeckMaterial inside = rest;
		const bool shaded =
		    tunnel && top.definition.program == kMeshProgram && rest.definition.program == kMeshProgram;
		if (shaded)
			for (const auto &[pMaterial, name] :
			     {std::pair{&top, &laid}, std::pair{&inside, &material}})
			{
				pMaterial->definition.parameters.push_back(
				    {std::string{kSkyParameter}, {1.0f, 0.0f, 0.0f, 0.0f}});
				ChangeMaterial(
				    *pMaterial,
				    std::format("{}{}-{}{}", directories[2], kTunnelWord, *name, kMaterialExtension),
				    pieces);
			}
		else if (strip)
			ChangeMaterial(
			    top,
			    std::format("{}{}-{}{}", directories[2], kDeckWord, road.strip, kMaterialExtension),
			    pieces);

		Deck deck = shape({laid, strip ? repeat : top.repeat, strip, material, rest.repeat});
		for (const Geometry::ModelPart &part : deck.parts)
		{
			Physics::ShapeDefinition &solid = works.bridges.emplace_back();
			solid.kind = Physics::ShapeKind::Mesh;
			solid.offset = glm::vec3{deck.origin - corner};
			solid.vertices = part.positions;
			solid.indices = part.triangles;
			solid.surface = &part == &deck.parts.front() ? surface : material;
		}
		works.entities.push_back(RoadEntity(
		    std::format("{}-{}", kDeckWord, works.entities.size()), model, deck.origin - corner,
		    glm::dmat3{1.0}));
		std::vector<Geometry::LibraryMaterial> library{top.library, inside.library};
		if (tunnel)
			library.push_back(rest.library);
		if (shaded)
		{
			// All but the walls at its mouths, which stand in the open.
			for (Geometry::ModelPart &part : std::span{deck.parts}.first(2))
				part.colors.resize(part.positions.size());
			works.shaded.push_back(
			    {model, std::move(deck.parts), deck.origin - corner, std::move(library)});
			return;
		}
		Bytes raw = Geometry::WriteModel(deck.parts, model);
		std::uint64_t key = Core::HashCombine(settled, Core::Fnv1a64(raw));
		for (const DeckMaterial *pMaterial : {&std::as_const(top), &rest})
			key = Core::HashCombine(
			    Core::HashCombine(key, Core::Fnv1a64(pMaterial->library.path)),
			    Core::Fnv1a64(Geometry::WriteMaterial(pMaterial->definition)));
		pieces.push_back(
		    {{model, WithExtension(model, kMeshletsOutputExtension)},
		     key,
		     [this, raw = std::move(raw), model, settings, library](const std::string &written)
		     { CookGround(raw, model, settings, library, written, false); }});
	}


	// The bridges and the tunnels of the roads, and what stands beside them, by the cluster each is on:
	// a bridge's middle's. shortcut: none of them is seen beyond the distance its cluster's group is,
	// give a bridge a part in the far model when one is to be a landmark.
	std::map<GridPlace, RoadWorks> BuildRoads(
	    const TerrainSource &terrain, const TerrainField &field, const Roads &roads,
	    std::span<const std::string> directories, std::uint64_t settled, const Settings &settings,
	    std::vector<TerrainPiece> &pieces, std::vector<std::string> &warnings) const
	{
		std::map<GridPlace, RoadWorks> works;
		const double size = double{terrain.spacing} * terrain.squares * terrain.tiles;
		const auto cornerOf = [&](const GridPlace &cluster)
		{ return glm::dvec3{cluster.column * size, 0.0, cluster.row * size}; };
		for (std::size_t index = 0; index < roads.Sources().size(); ++index)
		{
			const RoadSource &road = roads.Sources()[index];
			std::set<std::string> bridges;
			std::set<std::string> tunnels;
			std::set<std::pair<std::string, bool>> rows;
			for (const RoadNode &node : road.nodes)
			{
				if (!node.bridge.empty())
					bridges.insert(node.bridge);
				if (!node.tunnel.empty())
					tunnels.insert(node.tunnel);
				for (const std::string &name : node.left)
					rows.emplace(name, false);
				for (const std::string &name : node.right)
					rows.emplace(name, true);
			}

			const auto surface =
			    std::ranges::find(terrain.materials, road.material, &TerrainMaterial::material);
			const std::string &laid = surface->surface.empty() ? road.material : surface->surface;
			const auto modelOf = [&](const RoadRun &run)
			{
				return std::format(
				    "{}{}-{}-{}{}", directories[0], kRoadWord, fs::path{road.path}.stem().string(),
				    run.node + 1, kModelOutputExtension);
			};
			for (const std::string &name : bridges)
			{
				const std::string file = RoadFile(road, kBridgesDirectory, name);
				const BridgeSource bridge =
				    ReadBridge(Core::AsText(Core::ReadFile(m_source / file)), file);
				for (const RoadRun &run :
				     RunsOf(road, [&](const RoadNode &node) { return node.bridge == name; }))
				{
					const std::vector<RoadStation> way = roads.Along(index, run);
					const std::string where =
					    std::format("{}: the bridge from node {}", road.path, run.node + 1);
					const GridPlace cluster = field.ClusterAt(way[way.size() / 2].place);
					if (!field.Has(cluster))
						throw std::runtime_error(
						    std::format("{} is past the edge of the ground", where));
					WarnOfGroundOver(where, way, field, warnings);
					RoadWorks &here = works[cluster];
					if (bridge.model.empty())
					{
						BuildDeck(
						    modelOf(run), road, roads.RepeatOf(index), laid, file, bridge.material,
						    false, [&](const DeckMaterials &materials)
						    { return DeckOf(way, bridge, materials); }, directories, settled, settings,
						    cornerOf(cluster), here, pieces);
						continue;
					}
					Standing stands = Across(way);
					stands.place -= cornerOf(cluster);
					SetDown(file, bridge.model, name, stands, laid, here);
				}
			}
			for (const std::string &name : tunnels)
			{
				const std::string file = RoadFile(road, kTunnelsDirectory, name);
				const TunnelSource tunnel =
				    ReadTunnel(Core::AsText(Core::ReadFile(m_source / file)), file);
				for (const RoadRun &run :
				     RunsOf(road, [&](const RoadNode &node) { return node.tunnel == name; }))
				{
					const std::vector<RoadStation> way = roads.Along(index, run);
					const std::string where =
					    std::format("{}: the tunnel from node {}", road.path, run.node + 1);
					const GridPlace cluster = field.ClusterAt(way[way.size() / 2].place);
					if (!field.Has(cluster))
						throw std::runtime_error(
						    std::format("{} is past the edge of the ground", where));
					WarnOfThinGround(where, way, tunnel, terrain.spacing, field, warnings);
					BuildDeck(
					    modelOf(run), road, roads.RepeatOf(index), laid, file, tunnel.material, true,
					    [&](const DeckMaterials &materials)
					    {
						    return LiningOf(
						        way, tunnel, materials, terrain.spacing,
						        [&](const glm::dvec2 &place) { return field.Height(place); });
					    },
					    directories, settled, settings, cornerOf(cluster), works[cluster], pieces);
				}
			}

			for (const auto &[name, right] : rows)
			{
				const std::string file = RoadFile(road, kRoadsideDirectory, name);
				const RowSource row = ReadRow(Core::AsText(Core::ReadFile(m_source / file)), file);
				const auto [model, solid] = RoadModel(file, row.model, row.solid);
				const auto stands = [&](const RoadNode &node)
				{
					// A bridge has sides of its own, and a tunnel.
					const std::vector<std::string> &names = right ? node.right : node.left;
					return node.bridge.empty() && node.tunnel.empty() &&
					       std::ranges::find(names, name) != names.end();
				};
				for (const RoadRun &run : RunsOf(road, stands))
					for (const Standing &standing : RowOf(
					         roads.Along(index, run), row, right,
					         [&](const glm::dvec2 &place) { return field.Height(place); }))
					{
						const glm::dvec2 plan{standing.place.x, standing.place.z};
						const double clear = kClearOfRoads + (row.joined ? row.every / 2.0 : 0.0);
						if (std::ranges::any_of(
						        roads.At(plan),
						        [&](const RoadPlace &other)
						        {
							        return other.road != index &&
							               other.distance - (other.width / 2.0) < clear;
						        }))
							continue;
						const GridPlace cluster = field.ClusterAt(plan);
						RoadWorks &here = works[cluster];
						const glm::dvec3 place = standing.place - cornerOf(cluster);
						if (here.entities.size() == kMostBeside)
							throw std::runtime_error(
							    std::format(
							        "{}: over {} things stand beside the roads of the cluster {}",
							        road.path, kMostBeside, NameOf(cluster)));
						here.entities.push_back(RoadEntity(
						    std::format("{}-{}", name, here.entities.size()), model, place,
						    standing.turn));
						AddSolid(here.beside, solid, place, standing.turn);
					}
			}
		}
		return works;
	}


	// Sets a model down on a cluster, from its corner, with what is solid of it, of that surface or of
	// its own where that is empty.
	void SetDown(
	    const std::string &path, const std::string &model, const std::string &name,
	    const Standing &stands, const std::string &surface, RoadWorks &works) const
	{
		auto [cooked, solid] = RoadModel(path, model, true);
		for (Physics::ShapeDefinition &part : solid.parts)
		{
			// A hull by its skin, as all else here is: Jolt has a compound's origin in the middle of
			// what of it has a mass, which would round the ground it stands on otherwise than before.
			if (part.kind == Physics::ShapeKind::ConvexHull)
			{
				part.indices = Physics::ConvexHullTriangles(part.points);
				part.vertices = std::exchange(part.points, {});
				part.kind = Physics::ShapeKind::Mesh;
			}
			part.offset = glm::vec3{stands.place + (stands.turn * glm::dvec3{part.offset})};
			part.turn = glm::quat{glm::quat_cast(stands.turn)} * part.turn;
			if (!surface.empty())
				part.surface = surface;
			works.bridges.push_back(std::move(part));
		}
		works.entities.push_back(RoadEntity(
		    std::format("{}-{}", name, works.entities.size()), cooked, stands.place, stands.turn));
	}


	// The material of a landform's parts laid of the ground, of one of the terrain's materials or, for
	// an empty name, of what its tile has: the tile's own layers and weights, and the terrain's rules
	// by slope over them, those after the one it is laid of. shortcut: past its tile's edge it has the
	// edge's weights, divide its triangles among the tiles when one has to run over several.
	Geometry::LibraryMaterial GroundOfLandform(
	    const std::string &name, const std::string &of, const TerrainSource &terrain,
	    std::span<const GroundLayer> layers, const GridPlace &tile, const TileGround &ground,
	    std::span<const std::string> directories, const std::optional<TileOver> &over,
	    std::vector<TerrainPiece> &pieces) const
	{
		std::vector<std::uint8_t> laid = ground.materials;
		std::size_t after = 0;
		LandformGround landform{.weighed = laid.size(), .rules = {}};
		if (!of.empty())
		{
			const auto found = std::ranges::find(terrain.materials, of, &TerrainMaterial::material);
			if (found == terrain.materials.end())
				throw std::runtime_error(
				    std::format("{}: it is laid of '{}', which the terrain does not have", name, of));
			after = static_cast<std::size_t>(found - terrain.materials.begin()) + 1;
			laid = {static_cast<std::uint8_t>(after - 1)};
			landform.weighed = 0;
		}
		for (std::size_t index = after; index < terrain.materials.size(); ++index)
			if (const std::optional<glm::vec2> &slope = terrain.materials[index].slope)
			{
				const auto found = std::ranges::find(laid, static_cast<std::uint8_t>(index));
				const auto layer = static_cast<float>(found - laid.begin());
				if (found == laid.end())
					laid.push_back(static_cast<std::uint8_t>(index));
				landform.rules.emplace_back(slope->x, slope->y, layer);
			}
		if (laid.size() > kMostTileMaterials || landform.rules.size() > kMostLandformRules)
			throw std::runtime_error(
			    std::format(
			        "{}: it would be laid of {} materials, {} of them by slope, and there is room for "
			        "{} "
			        "and {}",
			        name, laid.size(), landform.rules.size(), kMostTileMaterials, kMostLandformRules));
		std::vector<GroundLayer> own;
		own.reserve(laid.size());
		for (const std::uint8_t material : laid)
			own.push_back(layers[material]);
		std::vector<std::string> weights;
		for (const std::string_view word : {kMaskWord, kMaskBWord})
			if (landform.weighed > (word == kMaskWord ? 1 : kWeightChannels))
				weights.push_back(
				    std::format(
				        "{}{}-{}{}", directories[3], NameOf(tile), word, kTextureOutputExtension));
		std::optional<TileOver> tinted = over;
		if (tinted && tinted->color.empty())
			tinted.reset();
		else if (tinted)
			tinted->normal.clear();
		const std::string path = std::format(
		    "{}{}-{}{}{}{}", directories[2], kLandformWord, name, of.empty() ? "" : "-", of,
		    kMaterialExtension);
		const std::string text = Geometry::WriteMaterial(TileMaterial(
		    own, weights, double{terrain.spacing} * terrain.squares, {}, std::nullopt, std::nullopt,
		    landform, tinted));
		if (std::ranges::none_of(
		        pieces, [&](const TerrainPiece &piece) { return piece.outputs.front() == path; }))
			pieces.push_back(
			    {{path},
			     Core::Fnv1a64(text),
			     [this, text, path](const std::string & /*key*/)
			     { Core::WriteFileDurably(m_output / path, Core::AsBytes(text)); },
			     over ? Pass::Last : Pass::First});
		return {path, {}, {}, {}};
	}


	// A model shaded by the sky, among what is solid of its cluster.
	TerrainPiece ShadedPiece(
	    ShadedModel shaded, std::shared_ptr<const Physics::ShapeDefinition> pCluster,
	    std::uint64_t solid, std::uint64_t settled, const Settings &settings) const
	{
		std::uint64_t key = Core::HashCombine(
		    Core::HashCombine(settled, solid),
		    Core::Fnv1a64(Geometry::WriteModel(shaded.parts, shaded.model)));
		for (const double value : {shaded.origin.x, shaded.origin.y, shaded.origin.z})
			key = Core::HashCombine(key, std::bit_cast<std::uint64_t>(value));
		for (const Geometry::LibraryMaterial &material : shaded.library)
			key = Core::HashCombine(key, Core::Fnv1a64(material.path));
		std::vector<std::string> outputs{
		    shaded.model, WithExtension(shaded.model, kMeshletsOutputExtension)};
		return {
		    std::move(outputs), key,
		    [this, shaded = std::move(shaded), pCluster = std::move(pCluster),
		     settings](const std::string &written)
		    {
			    std::vector<Geometry::ModelPart> parts = shaded.parts;
			    ShadeBySky(parts, *pCluster, shaded.origin);
			    CookGround(
			        Geometry::WriteModel(parts, shaded.model), shaded.model, settings, shaded.library,
			        written, false);
		    }};
	}


	// What is set into a terrain's ground, by the cluster its origin is on.
	void SetLandforms(
	    const std::string &terrainName, const TerrainSource &terrain, const TerrainField &field,
	    std::span<const GroundLayer> layers, const std::map<GridPlace, TileGround> &grounds,
	    std::span<const std::string> directories,
	    const std::function<std::optional<TileOver>(const GridPlace &)> &over,
	    std::map<GridPlace, RoadWorks> &works, std::vector<TerrainPiece> &pieces) const
	{
		const double side = double{terrain.spacing} * terrain.squares;
		const double size = side * terrain.tiles;
		const std::string directory = std::format("{}{}/", kLandformsDirectory, terrainName);
		for (auto file = m_present.lower_bound(directory);
		     file != m_present.end() && file->starts_with(directory); ++file)
		{
			if (!file->ends_with(kSettingsExtension))
				continue;
			const LandformSource landform =
			    ReadLandform(Core::AsText(Core::ReadFile(m_source / *file)), *file);
			const GridPlace cluster = field.ClusterAt({landform.place.x, landform.place.z});
			if (!field.Has(cluster))
				throw std::runtime_error(std::format("{}: it is past the edge of the ground", *file));
			const std::string name = fs::path{*file}.stem().string();
			const glm::dvec3 corner{cluster.column * size, 0.0, cluster.row * size};
			const Standing stands{
			    landform.place - corner,
			    glm::mat3_cast(glm::angleAxis(glm::radians(landform.turn), glm::dvec3{0.0, 1.0, 0.0}))};
			RoadWorks &here = works[cluster];
			SetDown(*file, landform.model, name, stands, landform.surface, here);

			// One with a material of the ground's is made again, in its tile's axes and of its
			// materials.
			const glm::dvec2 plan = glm::floor(glm::dvec2{landform.place.x, landform.place.z} / side);
			const GridPlace tile{static_cast<std::int32_t>(plan.y), static_cast<std::int32_t>(plan.x)};
			const glm::dvec3 tileCorner{plan.x * side, 0.0, plan.y * side};
			ShadedModel laid{
			    .model = std::format(
			        "{}{}-{}{}", directories[0], kLandformWord, name, kModelOutputExtension),
			    .parts = LandformParts(
			        *Geometry::GltfFile::Parse(
			            Core::ReadFile(m_source / landform.model), landform.model),
			        stands.turn, landform.place - tileCorner),
			    .origin = tileCorner - corner,
			    .library = {}};
			std::vector<Geometry::ModelPart> &parts = laid.parts;
			if (std::ranges::none_of(
			        parts, [](const Geometry::ModelPart &part)
			        { return GroundNamed(part.material).has_value(); }))
				continue;
			for (std::size_t part = 0; part < parts.size(); ++part)
			{
				const std::optional<std::string> of = GroundNamed(parts[part].material);
				if (of)
					parts[part].colors.resize(parts[part].positions.size());
				laid.library.push_back(
				    of ? GroundOfLandform(
				             name, *of, terrain, layers, tile, grounds.at(tile), directories,
				             over(tile), pieces)
				       : Bind(landform.model, part, parts[part].material));
			}
			here.entities.back() = RoadEntity(
			    std::format("{}-{}", name, here.entities.size() - 1), laid.model, laid.origin,
			    glm::dmat3{1.0});
			here.shaded.push_back(std::move(laid));
		}
	}


	// What falls into a hole that nothing solid is over or in falls for ever, and is likelier forgotten
	// than meant. shortcut: a model is as broad as its box here, so one beside a hole may hide it from
	// this; cast down through the shapes if that is ever missed.
	static void WarnOfOpenHoles(
	    const std::string &terrain, const TerrainSource &source, const TerrainField &field,
	    const std::map<GridPlace, std::string> &holes, const std::map<GridPlace, RoadWorks> &works,
	    std::vector<std::string> &warnings)
	{
		const double size = double{source.spacing} * source.squares * source.tiles;
		std::vector<std::pair<glm::dvec2, glm::dvec2>> boxes;
		for (const auto &[cluster, built] : holes.empty() ? std::map<GridPlace, RoadWorks>{} : works)
			for (const Physics::ShapeDefinition &part : built.bridges)
			{
				glm::dvec2 least{std::numeric_limits<double>::infinity()};
				glm::dvec2 most = -least;
				for (const std::vector<glm::vec3> &points : {part.points, part.vertices})
					for (const glm::vec3 &point : points)
					{
						const glm::vec3 placed = part.offset + (part.turn * point);
						least = glm::min(least, glm::dvec2{placed.x, placed.z});
						most = glm::max(most, glm::dvec2{placed.x, placed.z});
					}
				const glm::dvec2 corner{cluster.column * size, cluster.row * size};
				boxes.emplace_back(corner + least, corner + most);
			}
		const std::int64_t side = (std::int64_t{source.squares} * source.tiles) + 1;
		for (const auto &[cluster, file] : holes)
			for (const std::uint32_t hole : field.Holes(cluster))
			{
				const glm::dvec2 place =
				    (glm::dvec2{cluster.column, cluster.row} * size) +
				    (glm::dvec2{hole % side, hole / side} * double{source.spacing});
				if (std::ranges::any_of(
				        boxes,
				        [&](const auto &box)
				        {
					        return glm::all(glm::lessThanEqual(box.first, place)) &&
					               glm::all(glm::lessThanEqual(place, box.second));
				        }))
					continue;
				warnings.push_back(
				    std::format(
				        "{}: the hole at x {:.0f} and z {:.0f} of {} has nothing solid in it, and what "
				        "goes in falls for ever",
				        file, place.x, place.y, terrain));
				break;
			}
	}


	// The ground is left alone under a bridge, and may stand in its road.
	static void WarnOfGroundOver(
	    const std::string &where, std::span<const RoadStation> way, const TerrainField &field,
	    std::vector<std::string> &warnings)
	{
		for (const RoadStation &station : way)
			for (const double across : {-0.5, 0.0, 0.5})
			{
				const double aside = across * station.width;
				const glm::dvec2 place =
				    station.place + (glm::dvec2{-station.heading.y, station.heading.x} * aside);
				const std::optional<double> ground = field.Height(place);
				const double over = ground.value_or(station.height) - station.height +
				                    (std::tan(glm::radians(station.bank)) * aside);
				if (over > kOverBridge)
				{
					warnings.push_back(
					    std::format(
					        "{} has the ground {:.1f} m over its road, at x {:.0f} and z {:.0f}", where,
					        over, place.x, place.y));
					return;
				}
			}
	}


	// The ground over a tunnel is left alone, and may not cover it.
	static void WarnOfThinGround(
	    const std::string &where, std::span<const RoadStation> way, const TunnelSource &tunnel,
	    double spacing, const TerrainField &field, std::vector<std::string> &warnings)
	{
		const double crown = std::ranges::max(tunnel.outline, {}, &BridgeCorner::up).up;
		for (const RoadStation &station : way)
		{
			const std::optional<double> ground = field.Height(station.place);
			if (station.onBridge <= MouthDepth(spacing) || !ground ||
			    *ground >= station.height + crown + kLeastOverTunnel)
				continue;
			warnings.push_back(
			    std::format(
			        "{} comes out of the ground, which is {:.1f} m over its road, at x {:.0f} and z "
			        "{:.0f}",
			        where, *ground - station.height, station.place.x, station.place.y));
			return;
		}
	}


	// The terrain's materials from the library.
	std::vector<GroundLayer> LayersOf(const std::string &path, const TerrainSource &terrain) const
	{
		std::vector<GroundLayer> layers;
		for (std::size_t index = 0; index < terrain.materials.size(); ++index)
		{
			const std::string file = Bind(path, index, terrain.materials[index].material).path;
			layers.push_back(WithCookedMaps(ReadGroundLayer(
			    Geometry::ReadMaterial(Core::AsText(Core::ReadFile(m_source / file)), file), file,
			    double{terrain.spacing} * terrain.squares)));
		}
		return layers;
	}


	// The images of paint, or of where plants grow or biomes are, of so many texels a square, by the
	// place of what each is of among the names the terrain has.
	std::map<TerrainPaint::Place, std::vector<std::uint8_t>> ReadPaints(
	    const std::string &path, const TerrainSource &terrain, std::span<const std::string> names,
	    const std::map<std::pair<std::string, GridPlace>, std::string> &paints,
	    const std::map<GridPlace, std::string> &heights, ThreadBudget &threads,
	    std::uint32_t texels = kPaintTexels) const
	{
		std::vector<std::pair<TerrainPaint::Place, std::string>> files;
		for (const auto &[key, file] : paints)
		{
			const auto &[of, place] = key;
			const auto found = std::ranges::find(names, of);
			if (found == names.end())
				throw std::runtime_error(
				    std::format("{}: it is paint of '{}', which {} does not have", file, of, path));
			if (!heights.contains(place))
				throw std::runtime_error(
				    std::format("{}: it is paint of a cluster that has no heights", file));
			files.push_back({{static_cast<std::size_t>(found - names.begin()), place}, file});
		}
		std::vector<std::vector<std::uint8_t>> read(files.size());
		threads.ParallelFor(
		    files.size(),
		    [&](std::size_t index)
		    {
			    read[index] = ReadPaint(
			        Core::ReadFile(m_source / files[index].second), files[index].second,
			        std::uint64_t{terrain.squares} * terrain.tiles * texels);
		    });
		std::map<TerrainPaint::Place, std::vector<std::uint8_t>> paint;
		for (std::size_t index = 0; index < files.size(); ++index)
			paint.emplace(files[index].first, std::move(read[index]));
		return paint;
	}


	// The clusters' holes, none for a terrain without.
	std::map<GridPlace, std::vector<std::uint8_t>> ReadHoles(
	    const TerrainSource &terrain, const TerrainImages &images) const
	{
		std::map<GridPlace, std::vector<std::uint8_t>> marks;
		for (const auto &[place, file] : images.holes)
		{
			if (!images.heights.contains(place))
				throw std::runtime_error(
				    std::format("{}: it is holes in a cluster that has no heights", file));
			marks.emplace(
			    place, ReadPaint(
			               Core::ReadFile(m_source / file), file,
			               std::uint64_t{terrain.squares} * terrain.tiles));
		}
		return marks;
	}


	static std::optional<StripImage> StripOf(
	    const TerrainSource &terrain, const Roads &roads, const GridPlace &tile)
	{
		return roads.Strip(
		    glm::dvec2{tile.column, tile.row} * (double{terrain.spacing} * terrain.squares),
		    terrain.squares);
	}


	// A terrain's biomes, with what grows in each.
	std::vector<Biome> BiomesOf(const std::string &path, const TerrainSource &terrain) const
	{
		std::vector<Biome> biomes;
		for (const LaidBiome &laid : terrain.biomes)
		{
			const std::string file =
			    std::format("{}{}{}", kBiomesDirectory, laid.biome, kSettingsExtension);
			if (!m_present.contains(file))
				throw std::runtime_error(
				    std::format("{}: it has a biome '{}', and there is no {}", path, laid.biome, file));
			biomes.push_back(ReadBiome(Core::AsText(Core::ReadFile(m_source / file)), file));
			biomes.back().name = laid.biome;
		}
		return biomes;
	}


	// A terrain's kinds of plant, its own and then its biomes', with their models as they are cooked.
	std::vector<Geometry::TerrainPlant> PlantsOf(
	    const std::string &path, const TerrainSource &terrain, std::span<const Biome> biomes) const
	{
		std::vector<std::string> names = terrain.plants;
		for (const Biome &biome : biomes)
			for (const BiomePlant &grown : biome.grows)
				if (std::ranges::find(names, grown.plant) == names.end())
					names.push_back(grown.plant);
		if (names.size() > Geometry::kMostPlantsByBiome)
			throw std::runtime_error(
			    std::format(
			        "{}: its biomes have {} kinds of plant together, and {} is the most", path,
			        names.size(), Geometry::kMostPlantsByBiome));
		std::vector<Geometry::TerrainPlant> plants;
		for (const std::string &name : names)
		{
			const std::string file = std::format("{}{}{}", kPlantsDirectory, name, kSettingsExtension);
			if (!m_present.contains(file))
				throw std::runtime_error(
				    std::format("{}: it has '{}' growing, and there is no {}", path, name, file));
			Geometry::TerrainPlant &plant =
			    plants.emplace_back(ReadPlant(Core::AsText(Core::ReadFile(m_source / file)), file));
			plant.name = name;
			for (std::string &model : plant.models)
				model = RoadModel(file, model, false).first;
		}
		return plants;
	}


	// A cluster's map of its biomes, as the index has it.
	static std::string BiomeText(
	    const Geometry::TerrainIndex &index, const GridPlace &cluster,
	    const std::map<GridPlace, TileGround> &grounds)
	{
		const std::uint32_t across = index.squares * index.tiles;
		const std::uint32_t side = Geometry::BiomeSideOf(index);

		// The square in the middle of one of the map's.
		const auto middle = [&](std::uint32_t at)
		{
			return std::min((at * Geometry::kBiomeSquares) + (Geometry::kBiomeSquares / 2), across - 1);
		};
		std::string text;
		text.reserve(std::size_t{side} * side);
		for (std::uint32_t down = 0; down < side; ++down)
			for (std::uint32_t along = 0; along < side; ++along)
			{
				const std::uint32_t row = middle(down);
				const std::uint32_t column = middle(along);
				const auto tiles = static_cast<std::int32_t>(index.tiles);
				const TileGround &ground = grounds.at(
				    {(cluster.row * tiles) + static_cast<std::int32_t>(row / index.squares),
				     (cluster.column * tiles) + static_cast<std::int32_t>(column / index.squares)});
				text += std::format(
				    "{:x}", ground.biomes
				                [(std::size_t{row % index.squares} * index.squares) +
				                 (column % index.squares)]);
			}
		return text;
	}


	static TileGround GroundOf(
	    const std::string &path, const TerrainSource &terrain, const TerrainField &field,
	    const TerrainPaint &paint, const Roads &roads, const PlantCover &plants, const GridPlace &tile)
	{
		const TileWeights weights = paint.Tile(tile);
		TileGround ground{
		    MaterialsOf(weights), StrongestOf(weights), StripOf(terrain, roads, tile),
		    Core::Fnv1a64(std::as_bytes(std::span{weights.weights})),
		    WithHoles(SamplesHash(field.Tile(tile)), field.TileHoles(tile))};
		if (ground.strip)
		{
			ground.hash = Core::HashCombine(
			    ground.hash, Core::Fnv1a64(std::as_bytes(std::span{ground.strip->texels})));
			ground.strip->texels = {};
		}
		if (!plants.Plants().empty() || !plants.Biomes().empty())
		{
			TileCover cover = plants.Tile(tile, weights);
			ground.plants = cover.kinds;
			ground.channels = cover.channels.materials;
			ground.cover = Core::Fnv1a64(std::as_bytes(std::span{cover.channels.weights}));
			ground.biomes = std::move(cover.biomes);
			if (!cover.blocks.empty())
				ground.blocks.emplace();
			for (const std::uint16_t block : cover.blocks)
				*ground.blocks += std::format("{:04x}", block);
		}
		if (ground.materials.size() > kMostTileMaterials)
		{
			std::vector<std::string> names;
			names.reserve(ground.materials.size());
			for (const std::uint8_t material : ground.materials)
				names.push_back(terrain.materials[material].material);
			throw std::runtime_error(
			    std::format(
			        "{}: a tile has {} materials at most, those that reach over its edges among them, "
			        "and "
			        "{} has {}: {}",
			        path, kMostTileMaterials, NameOf(tile), names.size(), Core::Join(names, ", ")));
		}
		return ground;
	}


	std::vector<TerrainPiece> TerrainPieces(
	    const std::string &path, const std::string &name, std::span<const std::string> directories,
	    std::vector<GroundLayer> &layers, std::vector<std::string> &warnings, OverMaps &over,
	    ThreadBudget &threads) const
	{
		const std::string &models = directories[0];
		const std::string &collisions = directories[1];
		const std::string &materials = directories[2];
		const TerrainSource terrain =
		    ReadTerrainSource(Core::AsText(Core::ReadFile(m_source / path)), path);
		const std::vector<SettingsLayer> given = LayersFor(path);
		const Settings settings = ReadSettings(given);
		layers = LayersOf(path, terrain);
		const TerrainImages images = ImagesOf(path);
		if (!images.strays.empty())
			throw std::runtime_error(
			    std::format(
			        "{}: a map laid over the ground is named whole, clusters/r0-c0 or tiles/r0-c0, and "
			        "then -color or -normal",
			        images.strays.front()));
		const std::map<GridPlace, std::string> &files = images.heights;
		if (files.empty())
			throw std::runtime_error(
			    std::format(
			        "{}: it has no heights: no {}{}/r0-c0{}", path, kTerrainSourceDirectory, name,
			        kTerrainImageExtension));
		std::vector<std::pair<GridPlace, std::vector<std::uint16_t>>> read(files.size());
		threads.ParallelFor(
		    files.size(),
		    [&](std::size_t index)
		    {
			    const auto &[place, file] =
			        *std::next(files.begin(), static_cast<std::ptrdiff_t>(index));
			    read[index] = {
			        place, ReadHeights(
			                   Core::ReadFile(m_source / file), file,
			                   (std::uint64_t{terrain.squares} * terrain.tiles) + 1)};
		    });
		const auto field = std::make_shared<TerrainField>(
		    terrain,
		    std::map<GridPlace, std::vector<std::uint16_t>>{
		        std::make_move_iterator(read.begin()), std::make_move_iterator(read.end())},
		    std::format("{}{}/", kTerrainSourceDirectory, name));

		const auto roads = std::make_shared<const Roads>(RoadsOf(name, double{terrain.spacing}));
		const std::map<std::string, GroundLayer> strips = StripsOf(*roads);
		warnings = roads->Warnings();
		field->Meet(*roads);
		field->Open(ReadHoles(terrain, images));

		std::vector<std::string> names;
		names.reserve(terrain.materials.size());
		for (const TerrainMaterial &material : terrain.materials)
			names.push_back(material.material);
		const auto paint = std::make_shared<const TerrainPaint>(
		    terrain, *field, *roads, ReadPaints(path, terrain, names, images.paint, files, threads));
		const std::vector<Biome> biomes = BiomesOf(path, terrain);
		std::vector<Geometry::TerrainPlant> kinds = PlantsOf(path, terrain, biomes);
		const auto namesOf = [](const auto &all, auto name)
		{
			std::vector<std::string> names;
			std::ranges::transform(all, std::back_inserter(names), name);
			return names;
		};
		auto masks = ReadPaints(
		    path, terrain, namesOf(kinds, &Geometry::TerrainPlant::name), images.plants, files,
		    threads);

		// With its biomes off their paint is not its concern.
		auto where = terrain.growByBiome ? ReadPaints(
		                                       path, terrain, namesOf(biomes, &Biome::name),
		                                       images.biomes, files, threads, kBiomeTexels)
		                                 : std::map<TerrainPaint::Place, std::vector<std::uint8_t>>{};
		const auto plants = std::make_shared<const PlantCover>(
		    terrain, std::move(kinds), biomes, *field, *roads, std::move(masks), std::move(where));
		std::ranges::move(plants->Warnings(path), std::back_inserter(warnings));
		const auto across = static_cast<std::int32_t>(terrain.tiles);
		std::vector<GridPlace> tiles;
		for (const auto &[place, file] : files)
			for (std::int32_t row = 0; row < across; ++row)
				for (std::int32_t column = 0; column < across; ++column)
					tiles.push_back({(place.row * across) + row, (place.column * across) + column});
		std::vector<TileGround> laid(tiles.size());
		threads.ParallelFor(
		    tiles.size(), [&](std::size_t index)
		    { laid[index] = GroundOf(path, terrain, *field, *paint, *roads, *plants, tiles[index]); });
		std::map<GridPlace, TileGround> grounds;
		for (std::size_t index = 0; index < tiles.size(); ++index)
			grounds.emplace(tiles[index], std::move(laid[index]));

		const auto mapsOf = [&](MapKind kind)
		{
			const auto given = images.over.find(kind);
			return std::make_shared<const GroundMaps>(
			    kind, terrain, tiles, *roads,
			    given == images.over.end() ? GroundMaps::Files{} : given->second,
			    [this](const std::string &file) { return Core::ReadFile(m_source / file); },
			    std::bind_front(&ThreadBudget::ParallelFor, &threads));
		};
		over = {mapsOf(MapKind::Color), mapsOf(MapKind::Normal)};

		// What each of the materials is to a foot, by its place among what the ground's squares are of.
		std::vector<std::string> surfaces;
		std::vector<std::uint8_t> surfaceOf;
		for (const TerrainMaterial &material : terrain.materials)
		{
			const std::string &surface =
			    material.surface.empty() ? material.material : material.surface;
			const auto found = std::ranges::find(surfaces, surface);
			surfaceOf.push_back(static_cast<std::uint8_t>(found - surfaces.begin()));
			if (found == surfaces.end())
				surfaces.push_back(surface);
		}

		// What every piece is made with: a tile also with its settings.
		std::uint64_t measures = Core::Fnv1a64("terrain");
		for (const float value : {terrain.lowest, terrain.highest, terrain.spacing})
			measures = Core::HashCombine(measures, std::bit_cast<std::uint32_t>(value));
		std::uint64_t settled = measures;
		for (const SettingsLayer &layer : given)
			settled = Core::HashCombine(settled, Core::Fnv1a64(layer.text));
		const std::uint64_t drawn =
		    Core::HashCombine(settled, std::bit_cast<std::uint32_t>(terrain.error));

		const std::shared_ptr<std::vector<FarLayer>> maps = FarLayersOf(layers);
		const auto seenFar = [&](const GridPlace &tile)
		{
			return std::ranges::all_of(
			    grounds.at(tile).materials,
			    [&](std::uint8_t material) { return (*maps)[material].hash.has_value(); });
		};

		const auto overOf = [&](const GridPlace &tile) -> std::optional<TileOver>
		{
			const auto texture = [&](const GroundMaps &maps, std::string_view word)
			{
				return maps.On(tile).side == 0 ? std::string{}
				                               : std::format(
				                                     "{}{}-{}{}", directories[3], NameOf(tile), word,
				                                     kTextureOutputExtension);
			};
			TileOver given{
			    texture(*over.color, kOverColorWord), texture(*over.normal, kOverNormalWord)};
			if ((given.color.empty() && given.normal.empty()) || !seenFar(tile))
				return std::nullopt;
			return given;
		};

		std::vector<TerrainPiece> pieces;
		std::map<GridPlace, RoadWorks> works =
		    BuildRoads(terrain, *field, *roads, directories, settled, settings, pieces, warnings);
		SetLandforms(name, terrain, *field, layers, grounds, directories, overOf, works, pieces);
		WarnOfOpenHoles(path, terrain, *field, images.holes, works, warnings);
		Geometry::TerrainIndex index;
		index.spacing = terrain.spacing;
		index.squares = terrain.squares;
		index.tiles = terrain.tiles;
		index.plants = plants->Plants();
		index.water = terrain.water;
		if (!plants->Biomes().empty())
			index.biomes = plants->Biomes();
		index.start = {
		    std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
		for (const auto &[place, file] : files)
		{
			Geometry::TerrainCluster &cluster = index.clusters.emplace_back();
			cluster.row = place.row;
			cluster.column = place.column;
			cluster.collision = collisions + NameOf(place) + std::string{kCollisionExtension};
			const glm::dvec3 corner = Geometry::PlaceOf(index, cluster);
			index.start = glm::min(index.start, glm::dvec2{corner.x, corner.z});
			Physics::HeightField heights = field->Cluster(place);
			const auto [lowest, highest] = std::ranges::minmax(heights.heights);
			cluster.lowest = Physics::HeightOf(heights, lowest);
			cluster.highest = Physics::HeightOf(heights, highest);
			cluster.relief = Geometry::ReliefText(heights.heights, heights.samples);
			if (const std::string group = std::format(
			        "{}/{}{}/{}{}", kGroupsDirectory, kTerrainSourceDirectory, name, NameOf(place),
			        kSettingsExtension);
			    m_present.contains(group))
				cluster.groups.push_back(group);
			RoadWorks &built = works[place];
			if (!built.entities.empty())
			{
				const std::string group = std::format(
				    "{}{}-{}{}", directories[4], kRoadsWord, NameOf(place), kSettingsExtension);
				cluster.groups.push_back(group);
				const std::string text = std::format(
				    "version: 3\nentities:\n  - {{id: {}}}\n{}", kRoadsWord,
				    Core::Join(built.entities, ""));
				pieces.push_back(
				    {{group},
				     Core::Fnv1a64(text),
				     [this, text, group](const std::string & /*key*/)
				     { Core::WriteFileDurably(m_output / group, Core::AsBytes(text)); }});
			}
			if (!built.beside.indices.empty())
				built.bridges.push_back(std::move(built.beside));
			if (index.biomes)
				cluster.biomes = BiomeText(index, place, grounds);
			heights.surfaces = surfaces;
			for (std::int32_t row = 0; row < across * static_cast<std::int32_t>(terrain.squares); ++row)
				for (std::int32_t column = 0; column < across; ++column)
				{
					const auto squares = static_cast<std::int32_t>(terrain.squares);
					const TileGround &ground = grounds.at(
					    {(place.row * across) + (row / squares), (place.column * across) + column});
					for (std::int32_t square = 0; square < squares; ++square)
						heights.squares.push_back(
						    surfaceOf[ground.strongest[static_cast<std::size_t>(
						        ((row % squares) * squares) + square)]]);
				}
			Physics::ShapeDefinition shape;
			shape.kind = Physics::ShapeKind::Compound;
			shape.parts = std::move(built.bridges);
			const float side = static_cast<float>(heights.samples - 1) * heights.spacing;
			cluster.least = {0.0f, cluster.lowest, 0.0f};
			cluster.greatest = {side, cluster.highest, side};
			for (const Physics::ShapeDefinition &part : shape.parts)
				for (const glm::vec3 &vertex :
				     part.kind == Physics::ShapeKind::ConvexHull ? part.points : part.vertices)
				{
					const glm::vec3 point = part.offset + (part.turn * vertex);
					cluster.least = glm::min(cluster.least, point);
					cluster.greatest = glm::max(cluster.greatest, point);
				}
			std::uint64_t solid = WithHoles(
			    Core::HashCombine(measures, Core::Fnv1a64(std::as_bytes(std::span{heights.heights}))),
			    field->Holes(place));
			if (!shape.parts.empty())
				solid = Core::HashCombine(
				    solid, Core::Fnv1a64(Physics::WriteCollisionFile(shape, cluster.collision)));
			std::uint64_t collided =
			    Core::HashCombine(solid, Core::Fnv1a64(std::as_bytes(std::span{heights.squares})));
			for (const std::string &surface : surfaces)
				collided = Core::HashCombine(collided, Core::Fnv1a64(surface));

			// The ground first.
			Physics::ShapeDefinition &ground = *shape.parts.emplace(shape.parts.begin());
			ground.kind = Physics::ShapeKind::HeightField;
			ground.heightField = std::move(heights);
			const auto pShape = std::make_shared<const Physics::ShapeDefinition>(std::move(shape));
			for (ShadedModel &shaded : built.shaded)
				pieces.push_back(ShadedPiece(std::move(shaded), pShape, solid, settled, settings));
			pieces.push_back(
			    {{cluster.collision},
			     collided,
			     [this, pShape, output = cluster.collision](const std::string & /*key*/)
			     {
				     // As Jolt builds it, which is most of what a cluster costs to take in.
				     Core::WriteFileDurably(
				         m_output / output,
				         Physics::WriteCollisionFile(Physics::BuiltParts(output, *pShape), output));
			     }});
			const std::string farName = std::format("{}-{}", kFarWord, NameOf(place));
			const std::string farMaterial =
			    std::format("{}{}{}", materials, farName, kMaterialExtension);
			pieces.push_back(FarModelPiece(
			    field, place, std::format("{}{}{}", models, farName, kModelOutputExtension),
			    farMaterial, settled, settings));
			cluster.far = pieces.back().outputs.front();
			std::vector<std::string> fars;
			std::vector<GridPlace> within;
			bool leans = false;
			std::uint64_t farKeys = 0;
			for (std::int32_t row = 0; row < across; ++row)
				for (std::int32_t column = 0; column < across; ++column)
				{
					const GridPlace tile{(place.row * across) + row, (place.column * across) + column};
					std::string far;
					const std::optional<TileOver> laidOver = overOf(tile);
					within.push_back(tile);
					leans = leans || (laidOver && !laidOver->normal.empty());
					for (const auto &[pMaps, space, texture] :
					     {std::tuple{over.color, ColourSpace::Srgb, &TileOver::color},
					      std::tuple{over.normal, ColourSpace::Linear, &TileOver::normal}})
						if (pMaps->On(tile).side != 0 && laidOver)
							pieces.push_back(OverPiece(
							    (*laidOver).*texture, space, tile,
							    ColourOf(terrain, measures, grounds.at(tile), layers, maps).made, field,
							    paint, pMaps, threads));
						else if (pMaps->On(tile).side != 0)
							warnings.push_back(
							    std::format(
							        "{}: a map over {} is not laid: the colour of one of its materials "
							        "is "
							        "in another mount",
							        path, NameOf(tile)));
					if (seenFar(tile))
					{
						far = std::format(
						    "{}{}-{}{}", directories[3], NameOf(tile), kFarWord,
						    kTextureOutputExtension);
						pieces.push_back(FarPiece(
						    far, tile, terrain, grounds,
						    ColourOf(terrain, measures, grounds.at(tile), layers, maps), field, paint,
						    over.color, threads));
						farKeys = Core::HashCombine(farKeys, pieces.back().key);
						fars.push_back(far);
					}
					const std::string model =
					    std::format("{}{}{}", models, NameOf(tile), kModelOutputExtension);
					cluster.tiles.push_back({tile.row, tile.column, model, grounds.at(tile).blocks});
					const std::string material =
					    std::format("{}{}{}", materials, NameOf(tile), kMaterialExtension);
					pieces.push_back(
					    {{model, WithExtension(model, kMeshletsOutputExtension)},
					     Core::HashCombine(drawn, grounds.at(tile).heights),
					     [this, field, tile, model, settings, material](const std::string &key)
					     {
						     CookGround(
						         Geometry::TerrainTileModel(field->Patch(tile), model), model, settings,
						         {Geometry::LibraryMaterial{material, {}, {}, {}}}, key);
					     }});
					pieces.push_back(PaintPiece(
					    material, std::format("{}{}/{}", kTerrainSourceDirectory, name, NameOf(tile)),
					    grounds.at(tile), layers, strips, double{terrain.spacing} * terrain.squares,
					    far, laidOver, [field, roads, paint, tile] { return paint->Tile(tile); },
					    [terrain, roads, tile] { return *StripOf(terrain, *roads, tile); }, terrain,
					    plants->Plants(), !plants->Biomes().empty(), [field, roads, paint, plants, tile]
					    { return plants->Tile(tile, paint->Tile(tile)).channels; },
					    [field, tile, squares = terrain.squares]
					    { return HeightImage(*field, tile, squares); }));
				}
			if (fars.size() == within.size())
			{
				std::optional<TileOver> farOver;
				if (leans)
				{
					farOver = TileOver{
					    {},
					    std::format(
					        "{}{}-{}{}", directories[3], farName, kOverNormalWord,
					        kTextureOutputExtension)};
					pieces.push_back(
					    ClusterOverPiece(farOver->normal, within, terrain, over.normal, threads));
				}
				pieces.push_back(ClusterFarPiece(
				    farMaterial,
				    std::format("{}{}{}", directories[3], farName, kTextureOutputExtension),
				    std::move(fars), farKeys, terrain, farOver));
			}
			else
				pieces.push_back(PlainFarPiece(farMaterial));
		}
		const std::string text = Serialise::YamlArchive::Write(index, {Geometry::kTerrainIndexVersion});
		const std::string output = TerrainIndexPath(path);
		pieces.push_back(
		    {{output},
		     Core::Fnv1a64(text),
		     [this, text, output](const std::string & /*key*/)
		     { Core::WriteFileDurably(m_output / output, Core::AsBytes(text)); }});
		return pieces;
	}


	// A cluster's far model, from all its samples and those its edge is raised by, which are read again
	// when it is written: a world's, all held at once, would be half a gigabyte.
	TerrainPiece FarModelPiece(
	    const std::shared_ptr<TerrainField> &pField, const GridPlace &cluster, const std::string &model,
	    const std::string &material, std::uint64_t settled, const Settings &settings) const
	{
		const Geometry::TerrainPatch patch = pField->FarPatch(cluster);
		return {
		    {model, WithExtension(model, kMeshletsOutputExtension)},
		    WithHoles(
		        Core::Fnv1a64(std::as_bytes(std::span{patch.heights}), settled),
		        pField->Holes(cluster)),
		    [this, pField, cluster, model, settings, material](const std::string &key)
		    {
			    CookGround(
			        Geometry::TerrainFarModel(pField->FarPatch(cluster), model), model, settings,
			        {Geometry::LibraryMaterial{material, {}, {}, {}}}, key);
		    }};
	}


	// The material of a far model whose cluster has no far image, for want of a material's maps in this
	// mount: one plain colour, which its tiles do not match.
	TerrainPiece PlainFarPiece(const std::string &material) const
	{
		const std::string text =
		    "version: 1\nprogram: mesh\nparameters:\n  - {name: baseColor, value: [0.12, 0.14, 0.05, "
		    "1]}\n  - {name: metallicRoughness, value: [0, 0.95, 0, 0]}\n";
		return {
		    {material},
		    Core::Fnv1a64(text),
		    [this, material, text](const std::string & /*key*/)
		    { Core::WriteFileDurably(m_output / material, Core::AsBytes(text)); }};
	}


	// A tile's material and the textures of its weights, which are worked out again when they are
	// written: a world's, all held at once, would be half a gigabyte.
	TerrainPiece PaintPiece(
	    const std::string &material, const std::string &tile, const TileGround &ground,
	    std::span<const GroundLayer> layers, const std::map<std::string, GroundLayer> &strips,
	    double side, const std::string &far, const std::optional<TileOver> &over,
	    std::function<TileWeights()> weights, std::function<StripImage()> strip,
	    const TerrainSource &terrain, std::span<const Geometry::TerrainPlant> plants, bool byBiome,
	    std::function<TileWeights()> cover, std::function<TextureLevel()> heights) const
	{
		std::vector<GroundLayer> own;
		own.reserve(ground.materials.size());
		for (const std::uint8_t layer : ground.materials)
			own.push_back(layers[layer]);

		// One material needs no weights.
		std::vector<std::string> textures;
		if (own.size() > 1)
			textures.push_back(
			    std::format(
			        "{}/{}-{}{}", kTexturesDirectory, tile, kMaskWord, kTextureOutputExtension));
		if (own.size() > kWeightChannels)
			textures.push_back(
			    std::format(
			        "{}/{}-{}{}", kTexturesDirectory, tile, kMaskBWord, kTextureOutputExtension));
		std::optional<TileStrip> laid;
		if (ground.strip)
			laid = {
			    strips.at(ground.strip->strip), ground.strip->repeat,
			    std::format(
			        "{}/{}-{}{}", kTexturesDirectory, tile, kRoadMask, kTextureOutputExtension)};
		std::optional<TilePlants> grown;
		if (ground.plants.any())
		{
			const auto image = [&](std::string_view word)
			{
				return std::format(
				    "{}/{}-{}{}", kTexturesDirectory, tile, word, kTextureOutputExtension);
			};
			grown = {
			    .kinds = ground.plants,
			    .cover = {},
			    .heights = image(kHeightsWord),
			    .range = {terrain.lowest, terrain.highest}};
			for (std::size_t channel = 0; channel < ground.channels; channel += kWeightChannels)
				grown->cover.push_back(image(kPlantsWords[channel / kWeightChannels]));
			for (std::size_t kind = 0; kind < plants.size(); ++kind)
			{
				if (!byBiome && kind < grown->shades.size())
					grown->shades[kind] = plants[kind].shade;
				if (ground.plants.test(kind))
					grown->distance = std::max(grown->distance, plants[kind].distance);
			}

			// A biome's are worked out already, all of them together.
			if (byBiome)
				grown->shades[kShadeChannel] = 1.0f;
		}
		const std::string text = Geometry::WriteMaterial(
		    TileMaterial(own, textures, side, far, laid, grown, std::nullopt, over));
		std::vector<std::string> outputs{material};
		outputs.insert(outputs.end(), textures.begin(), textures.end());
		if (laid)
			outputs.push_back(laid->image);
		std::uint64_t key = Core::HashCombine(Core::Fnv1a64(text), ground.hash);
		if (grown)
		{
			outputs.insert(outputs.end(), grown->cover.begin(), grown->cover.end());
			outputs.push_back(grown->heights);
			key = Core::HashCombine(Core::HashCombine(key, ground.cover), ground.heights);
		}
		return {
		    outputs, key,
		    [this, material, textures, text, materials = ground.materials,
		     road = laid ? laid->image : std::string{}, weights = std::move(weights),
		     strip = std::move(strip), grown, byBiome, cover = std::move(cover),
		     heights = std::move(heights)](const std::string & /*key*/)
		    {
			    if (grown)
			    {
				    const TileWeights grows = cover();
				    std::vector<std::uint8_t> kinds(grows.materials);
				    std::iota(kinds.begin(), kinds.end(), std::uint8_t{0});
				    const std::vector<std::vector<TextureLevel>> images =
				        WeightImages(grows, kinds, byBiome);
				    for (std::size_t image = 0; image < images.size(); ++image)
					    Core::WriteFileDurably(
					        m_output / grown->cover[image],
					        StoreLevels(images[image], grown->cover[image]));
				    Core::WriteFileDurably(
				        m_output / grown->heights, StoreLevels(std::array{heights()}, grown->heights));
			    }
			    if (!road.empty())
			    {
				    const StripImage image = strip();
				    Core::WriteFileDurably(
				        m_output / road, StoreHalfFloats(image.texels, image.side, road));
			    }
			    if (!textures.empty())
			    {
				    const std::vector<std::vector<TextureLevel>> images =
				        WeightImages(weights(), materials);
				    for (std::size_t image = 0; image < textures.size(); ++image)
					    Core::WriteFileDurably(
					        m_output / textures[image], StoreLevels(images[image], textures[image]));
			    }

			    // After what it names, which a running game reads as soon as it sees it.
			    Core::WriteFileDurably(m_output / material, Core::AsBytes(text));
		    },
		    over ? Pass::Last : Pass::First};
	}


	// A key with a tile's or a cluster's holes, itself where there are none.
	static std::uint64_t WithHoles(std::uint64_t key, std::span<const std::uint32_t> holes)
	{
		return holes.empty() ? key : Core::HashCombine(key, Core::Fnv1a64(std::as_bytes(holes)));
	}


	static std::uint64_t SamplesHash(std::span<const std::optional<std::uint16_t>> samples)
	{
		// Past any sample's value: where the world ends.
		constexpr std::uint32_t kNone = 0x10000;
		std::vector<std::uint32_t> values;
		values.reserve(samples.size());
		for (const std::optional<std::uint16_t> &sample : samples)
			values.push_back(sample ? *sample : kNone);
		return Core::Fnv1a64(std::as_bytes(std::span{values}));
	}


	// A tile's or a far model's meshlet file before its GLB, as a model's are written, or a bridge's.
	void CookGround(
	    Bytes ground, const std::string &output, const Settings &settings,
	    const std::vector<Geometry::LibraryMaterial> &library, const std::string &key,
	    bool isGround = true) const
	{
		const auto pFile = Geometry::GltfFile::Parse(std::move(ground), output);
		const Bytes model = Geometry::CookModel(*pFile, settings.lod, key, {}, {}, library);
		const std::string meshlets = WithExtension(output, kMeshletsOutputExtension);
		Core::WriteFileDurably(
		    m_output / meshlets,
		    Geometry::WriteMeshletFile(
		        Geometry::CookMeshlets(
		            *Geometry::GltfFile::Parse(model, output), settings.meshlets, key, isGround),
		        meshlets));
		Core::WriteFileDurably(m_output / output, model);
	}


	Outcome CookPiece(const TerrainPiece &piece) const
	{
		Outcome outcome;
		const std::string &path = piece.outputs.front();
		try
		{
			outcome.entry.key = std::format("{:016x}", piece.key);
			outcome.entry.outputs = piece.outputs;
			if (Unchanged(path, outcome.entry.key))
			{
				outcome.result = Result::Skipped;
				outcome.entry = m_previous.sources.at(path);
				return outcome;
			}
			for (const std::string &output : piece.outputs)
			{
				if (m_present.contains(output))
					throw std::runtime_error(
					    std::format("{}: the cook makes a file of that name", output));
				if (const auto link = LinkWithin(m_output, output))
					throw std::runtime_error(
					    std::format(
					        "{}: it would be written through {}, a symbolic link in the output", output,
					        *link));
			}
			piece.write(outcome.entry.key);
			outcome.entry.written = WrittenHash(outcome.entry.outputs);
			outcome.result = Result::Cooked;
		}
		catch (const std::exception &error)
		{
			outcome.result = Result::Refused;
			outcome.refusal = error.what();
		}
		return outcome;
	}


	// Only outputs the last record names, and only within the output. One below a symbolic link there
	// is not deleted but reported, its record entry kept so the next run tries again.
	void DeleteLostOutputs()
	{
		std::set<std::string> kept;
		for (const auto &[path, entry] : m_next.sources)
			kept.insert(entry.outputs.begin(), entry.outputs.end());
		for (const auto &[path, entry] : m_previous.sources)
			for (const std::string &output : entry.outputs)
			{
				if (kept.contains(output) || !StaysWithin(output))
					continue;
				if (const auto link = LinkWithin(m_output, fs::path{output}.parent_path()))
				{
					const std::string message = std::format(
					    "{}: not deleted, since {} in the output is a symbolic link", output, *link);
					Core::Log(Core::Severity::Error, kCook, "{}", message);
					m_report.refusals.push_back(message);
					m_next.sources.try_emplace(path, entry);
					continue;
				}
				if (fs::remove(m_output / output))
				{
					Core::Log(
					    Core::Severity::Info, kCook, "deleted {}, which {} no longer makes", output,
					    path);
					m_report.deleted.push_back(output);
				}
			}
	}

	fs::path m_source;
	fs::path m_output;
	Record m_previous;
	Record m_next;
	std::set<std::string> m_present;
	Library m_library;
	std::optional<SettingsLayer> m_gameSettings;
	SettingsLayer m_defaults;
	CookReport m_report;
};
} // namespace


bool IsHidden(const std::filesystem::path &relative)
{
	return std::ranges::any_of(
	    relative, [](const fs::path &part) { return part != "." && part.string().starts_with('.'); });
}


void CheckTrees(const std::filesystem::path &source, const std::filesystem::path &output)
{
	// Without a trailing separator, which leaves an empty last part that no path is within.
	const auto canonical = [](const fs::path &path)
	{
		fs::path resolved = fs::weakly_canonical(path);
		return resolved.has_filename() ? resolved : resolved.parent_path();
	};
	const fs::path from = canonical(source);
	const fs::path to = canonical(output);
	if (Core::IsWithin(to, from) || Core::IsWithin(from, to))
		throw std::runtime_error(
		    std::format(
		        "The cook's output {} and source {} overlap: the output is the source, lies inside it "
		        "or holds it",
		        to.string(), from.string()));
}


CookReport CookTree(const std::filesystem::path &source, const std::filesystem::path &output)
{
	return TreeCook{source, output}.Run();
}
} // namespace Jettison::Cook
