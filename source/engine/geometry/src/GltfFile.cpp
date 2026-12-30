#include <jettison/core/Bytes.h>
#include <jettison/core/Text.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/MaterialTextures.h>
#include <jettison/math/Integer.h>

#include <jettison/core/File.h>
#include <jettison/core/Hash.h>
#include <jettison/core/Log.h>

#include "Extras.h"
#include "GeometryLog.h"

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <meshoptimizer.h>
#include <simdjson.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>

namespace Jettison::Geometry
{
namespace
{
// EXT_meshopt_compression's limits on an attribute view's stride, which meshoptimizer asserts rather
// than checks.
constexpr std::size_t kAttributeStrideAlignment = 4;

constexpr std::size_t kMaxAttributeStride = 256;

constexpr std::size_t kTriangleCorners = 3;

// How far two nodes of a level group may differ in any element of their local matrices: a rounding
// of the exporter's, far below what a level's own mesh is placed to.
constexpr float kLevelTransformTolerance = 1e-5f;

// The extension by which a clip moves what is not a node's transform or weights, which fastgltf reads
// nothing of (TakePointers).
constexpr std::string_view kPointerExtension = "KHR_animation_pointer";

// A .glb file's layout (glTF 2.0, "Binary glTF Layout"): its first bytes, its header, and the header of
// each chunk, whose first field is the chunk's length.
constexpr std::string_view kGlbMagic = "glTF";

constexpr std::size_t kGlbHeaderBytes = 12;

constexpr std::size_t kGlbChunkHeaderBytes = 8;

// How far from 1 a pose driver's rotation may be in length: one typed to three decimals passes, an
// angle or a matrix's row does not.
constexpr float kUnitTolerance = 0.01f;

// The most one compressed view decodes to, one attribute or one level's indices of one primitive, so
// a file cannot make the reader allocate more for it: 22 million float positions, or 22 million
// triangles' 32-bit indices, about 540 times the largest view the test content cooks to (496,200
// bytes, the large asteroid's 81,920 triangles, measured 2026-11-28).
constexpr std::size_t kMaxDecodedViewBytes = 256 * Core::kMebibyte;

// The most a file's fallback buffers decode to together, each to its furthest view's end, so neither
// a view's offset nor many buffers can make the reader allocate more: four views at their limit, 470
// times the large asteroid's buffer (2,275,520 bytes). A 2 KB file of four fallbacks at this size once
// made the reader allocate 4 GiB.
constexpr std::size_t kMaxDecodedFileBytes = 4 * kMaxDecodedViewBytes;

// The most a .gltf's buffer files are read for together, as much as its fallbacks may decode to, so a
// .gltf's buffers cost a reader no more than a .glb's. Sixteen buffers naming one 64 MiB file once
// read it sixteen times, whole, for 2 GiB.
constexpr std::size_t kMaxBufferFileBytes = kMaxDecodedFileBytes;

// The read limits are a decoded view's worth: float positions, or 32-bit indices.
static_assert(kMaxReadVertices == kMaxDecodedViewBytes / sizeof(std::array<float, 3>));

static_assert(kMaxReadIndices == kMaxDecodedViewBytes / sizeof(std::uint32_t));

// The most keys a file's clips give the rig reader together, each channel's sampler's times and
// values counted, since it reads them for each channel: as many of its four-float values as a
// decoded view at its limit holds. A 16 MB file of one sampler of a million keys named by 128
// channels once made it take 2.5 GiB (anim.py); arm.glb's clip has 318.
constexpr std::size_t kMaxReadKeys = kMaxDecodedViewBytes / sizeof(std::array<float, 4>);

// meshoptimizer 1.3's vertex codec (vertexcodec.cpp), whose decoder refuses a version past 1
// (kDecodeVertexVersion, lines 126 and 1836): version 1 reads a control byte for each 4 bytes of a
// vertex (decodeVertexBlock, 719 and 728) in every block of at most 256 vertices (kVertexBlockMaxSize,
// 129), and a control byte can say its bytes are all zero (743), so a byte of a stream decodes to
// 1,024 at the most; version 0's decodes to 64, a header byte for every 64 of a block's (648).
constexpr std::size_t kMeshoptVertexBlock = 256;

constexpr std::size_t kMeshoptBytesPerControl = 4;

constexpr std::size_t kMostDecodedPerAttributeByte = kMeshoptVertexBlock * kMeshoptBytesPerControl;

// The bytes meshoptimizer 1.3's index decoders need beside a byte for each triangle, or each index, of
// a stream, their first checks (indexcodec.cpp, lines 392 and 652): a triangle stream's header and 16
// bytes of its table, a sequence's header and 4 bytes of tail.
constexpr std::size_t kTriangleStreamFixedBytes = 1 + 16;

constexpr std::size_t kSequenceStreamFixedBytes = 1 + 4;


// The extras as parsed; fastgltf's callback cannot throw through the parser, so a malformed one is
// noted and refused once it returns.
struct ParsedSets
{
	std::optional<std::vector<TexCoordSet>> texCoords;
	std::optional<std::vector<std::string>> colors;
};

struct ParsedExtras
{
	std::vector<std::pair<std::size_t, std::vector<MeshLevel>>> levels;
	std::vector<std::pair<std::size_t, std::uint32_t>> rayTracingLevels;
	std::vector<std::pair<std::size_t, ParsedSets>> sets;
	std::vector<NodeLevelGroup> levelGroups;
	std::vector<std::pair<std::size_t, std::string>> materials;
	std::vector<std::pair<std::size_t, std::vector<std::string>>> targetNames;
	std::vector<std::pair<std::size_t, std::vector<WrinkleRegion>>> wrinkleRegions;
	std::vector<std::pair<std::size_t, std::vector<PoseDriver>>> poseDrivers;
	std::vector<std::pair<std::size_t, GarmentMark>> garments;
	std::vector<std::pair<std::size_t, RodMark>> rods;
	std::vector<std::pair<std::size_t, MaterialSubsurface>> subsurfaces;
	std::vector<std::pair<std::size_t, ClipMarks>> clipMarks;
	std::string cookKey;
	bool cooked{false};
	bool malformed{false};
	std::optional<std::size_t> malformedPoseDrivers;
	// The mesh, and what is wrong with its garment.
	std::optional<std::pair<std::size_t, std::string>> malformedGarment;
	std::optional<std::size_t> malformedRod;
	std::optional<std::size_t> malformedClip;
	std::optional<std::size_t> malformedSubsurface;
};


bool ReadNumber(simdjson::dom::element element, double &value)
{
	if (element.get(value) == simdjson::SUCCESS)
		return true;
	std::int64_t integer{};
	if (element.get(integer) != simdjson::SUCCESS)
		return false;
	value = static_cast<double>(integer);
	return true;
}


// A cooked file's level groups: each a name, its nodes and its errors, the errors each a number a float
// holds, the first 0 and none less than the one before. How many nodes, and which, Parse checks.
bool ReadLevelGroups(simdjson::dom::element element, std::vector<NodeLevelGroup> &groups)
{
	simdjson::dom::array array;
	if (element.get(array) != simdjson::SUCCESS)
		return false;
	for (const simdjson::dom::element entry : array)
	{
		simdjson::dom::object object;
		std::string_view name;
		simdjson::dom::array nodes;
		simdjson::dom::array errors;
		if (entry.get(object) != simdjson::SUCCESS ||
		    object[kGroupNameName].get(name) != simdjson::SUCCESS ||
		    object[kGroupNodesName].get(nodes) != simdjson::SUCCESS ||
		    object[kGroupErrorsName].get(errors) != simdjson::SUCCESS)
			return false;
		NodeLevelGroup group{std::string{name}, {}, {}};
		for (const simdjson::dom::element node : nodes)
		{
			std::uint64_t index{};
			if (node.get(index) != simdjson::SUCCESS ||
			    index > std::numeric_limits<std::uint32_t>::max())
				return false;
			group.nodes.push_back(static_cast<std::uint32_t>(index));
		}
		for (const simdjson::dom::element value : errors)
		{
			double error{};

			// Compared as floats, which the cook wrote them as: a decimal read as a double may lie
			// below the float it was written from, so an equal error would read as one that falls.
			if (!ReadNumber(value, error) || error > std::numeric_limits<float>::max() ||
			    (group.errors.empty() ? error != 0.0 : static_cast<float>(error) < group.errors.back()))
				return false;
			group.errors.push_back(static_cast<float>(error));
		}
		groups.push_back(std::move(group));
	}
	return true;
}


// Two finite numbers a float holds.
bool ReadPair(simdjson::dom::element element, std::array<float, 2> &pair)
{
	simdjson::dom::array array;
	if (element.get(array) != simdjson::SUCCESS || array.size() != pair.size())
		return false;
	std::size_t index = 0;
	for (const simdjson::dom::element value : array)
	{
		double read{};
		if (!ReadNumber(value, read) || !std::isfinite(read) ||
		    std::abs(read) > std::numeric_limits<float>::max())
			return false;
		pair[index++] = static_cast<float>(read);
	}
	return true;
}


// A mesh's sets, which a file whose extras lack them has none of: at most kMaxVertexSets of each kind,
// each role a string, a texture coordinate set's offset and scale pairs of floats.
bool ReadSets(simdjson::dom::object ours, ParsedSets &sets)
{
	simdjson::dom::element element;
	if (ours[kTexCoordSetsName].get(element) == simdjson::SUCCESS)
	{
		simdjson::dom::array array;
		if (element.get(array) != simdjson::SUCCESS || array.size() > kMaxVertexSets)
			return false;
		auto &read = sets.texCoords.emplace();
		for (const simdjson::dom::element set : array)
		{
			TexCoordSet texCoords;
			std::string_view role;
			simdjson::dom::element offset;
			simdjson::dom::element scale;
			if (set[kRoleName].get(role) != simdjson::SUCCESS ||
			    set[kOffsetName].get(offset) != simdjson::SUCCESS ||
			    set[kScaleName].get(scale) != simdjson::SUCCESS ||
			    !ReadPair(offset, texCoords.offset) || !ReadPair(scale, texCoords.scale))
				return false;
			texCoords.role = role;
			read.push_back(std::move(texCoords));
		}
	}
	if (ours[kColorSetsName].get(element) == simdjson::SUCCESS)
	{
		simdjson::dom::array array;
		if (element.get(array) != simdjson::SUCCESS || array.size() > kMaxVertexSets)
			return false;
		auto &read = sets.colors.emplace();
		for (const simdjson::dom::element set : array)
		{
			std::string_view role;
			if (set.get(role) != simdjson::SUCCESS)
				return false;
			read.emplace_back(role);
		}
	}
	return true;
}


// A mesh's wrinkle regions as their form has them (Extras.h): at most kMaxWrinkleRegions, each a name
// and its drivers' gains, floats; what they name is checked once the mesh's targets are known.
bool ReadWrinkleRegions(simdjson::dom::element element, std::vector<WrinkleRegion> &regions)
{
	simdjson::dom::array array;
	if (element.get(array) != simdjson::SUCCESS || array.size() > kMaxWrinkleRegions)
		return false;
	for (const simdjson::dom::element entry : array)
	{
		WrinkleRegion &region = regions.emplace_back();
		std::string_view name;
		simdjson::dom::object drivers;
		if (entry[kRegionName].get(name) != simdjson::SUCCESS ||
		    entry[kDriversName].get(drivers) != simdjson::SUCCESS)
			return false;
		region.name = name;
		for (const auto field : drivers)
		{
			double gain{};
			if (!ReadNumber(field.value, gain) || !std::isfinite(gain) ||
			    std::abs(gain) > std::numeric_limits<float>::max())
				return false;
			region.drivers.push_back({std::string{field.key}, static_cast<float>(gain)});
		}
	}
	return true;
}


// A number a float holds, not negative.
bool ReadMagnitude(simdjson::dom::element element, float &value)
{
	double read{};
	if (!ReadNumber(element, read) || !std::isfinite(read) || read < 0.0 ||
	    read > std::numeric_limits<float>::max())
		return false;
	value = static_cast<float>(read);
	return true;
}


// A material's subsurface (Extras.h), each field Blender's default where it is left out; false for
// one malformed, and none read where the extras name no field of it.
bool ReadSubsurface(simdjson::dom::object extras, std::optional<MaterialSubsurface> &subsurface)
{
	simdjson::dom::element weight;
	simdjson::dom::element radius;
	simdjson::dom::element scale;
	const bool hasWeight = extras[kSubsurfaceWeightName].get(weight) == simdjson::SUCCESS;
	const bool hasRadius = extras[kSubsurfaceRadiusName].get(radius) == simdjson::SUCCESS;
	const bool hasScale = extras[kSubsurfaceScaleName].get(scale) == simdjson::SUCCESS;
	if (!hasWeight && !hasRadius && !hasScale)
		return true;
	MaterialSubsurface &read = subsurface.emplace();
	if (hasWeight && (!ReadMagnitude(weight, read.weight) || read.weight > 1.0f))
		return false;
	if (hasScale && !ReadMagnitude(scale, read.scale))
		return false;
	if (hasRadius)
	{
		simdjson::dom::array array;
		if (radius.get(array) != simdjson::SUCCESS || array.size() != read.radius.size())
			return false;
		std::size_t channel = 0;
		for (const simdjson::dom::element value : array)
			if (!ReadMagnitude(value, read.radius[channel++]))
				return false;
	}

	// The skin's radius is the radius times the scale (the cook tool's MaterialValues), which must be a
	// float too.
	return std::ranges::all_of(
	    read.radius, [&](float channel) { return std::isfinite(channel * read.scale); });
}


// A number a float holds.
bool ReadFloat(simdjson::dom::element element, float &value)
{
	double read{};
	if (!ReadNumber(element, read) || !std::isfinite(read) ||
	    std::abs(read) > std::numeric_limits<float>::max())
		return false;
	value = static_cast<float>(read);
	return true;
}


// A mesh's pose drivers as their form has them (Extras.h): each a joint, a measure and from 2 to
// kMaxDriverPoses poses, each a unit rotation and its shapes' weights, floats; what they name is
// checked once the mesh's targets are known (ResolvePoseDrivers).
bool ReadPoseDrivers(simdjson::dom::element element, std::vector<PoseDriver> &drivers)
{
	simdjson::dom::array array;
	if (element.get(array) != simdjson::SUCCESS)
		return false;
	for (const simdjson::dom::element entry : array)
	{
		PoseDriver &driver = drivers.emplace_back();
		std::string_view joint;
		simdjson::dom::array poses;
		if (entry[kJointName].get(joint) != simdjson::SUCCESS ||
		    entry[kPosesName].get(poses) != simdjson::SUCCESS || poses.size() < 2 ||
		    poses.size() > kMaxDriverPoses)
			return false;
		driver.joint = joint;
		simdjson::dom::element given;
		if (entry[kMeasureName].get(given) == simdjson::SUCCESS)
		{
			std::string_view measure;
			if (given.get(measure) != simdjson::SUCCESS ||
			    (measure != kSwingMeasure && measure != kTwistMeasure))
				return false;
			driver.measure = measure == kSwingMeasure ? PoseMeasure::Swing : PoseMeasure::Twist;
		}
		for (const simdjson::dom::element source : poses)
		{
			DriverPose &pose = driver.poses.emplace_back();
			simdjson::dom::array rotation;
			simdjson::dom::object shapes;
			if (source[kRotationName].get(rotation) != simdjson::SUCCESS ||
			    source[kShapesName].get(shapes) != simdjson::SUCCESS)
				return false;
			std::array<float, 4> read{};
			if (rotation.size() != read.size())
				return false;
			std::size_t component = 0;
			for (const simdjson::dom::element value : rotation)
				if (!ReadFloat(value, read[component++]))
					return false;
			const auto &[x, y, z, w] = read;
			pose.rotation = glm::quat{w, x, y, z};
			if (!(std::abs(glm::length(pose.rotation) - 1.0f) <= kUnitTolerance))
				return false;
			for (const auto field : shapes)
			{
				DriverShape &shape = pose.shapes.emplace_back();
				shape.shape = field.key;
				if (!ReadFloat(field.value, shape.weight))
					return false;
			}
		}
	}
	return true;
}


// What a mesh's extras say of it as a garment (Extras.h). Returns what is wrong with it, empty for
// nothing.
std::string ReadGarmentMark(simdjson::dom::element element, GarmentMark &mark)
{
	simdjson::dom::object fields;
	if (element.get(fields) != simdjson::SUCCESS)
		return "is not a map of what it is";
	for (const auto field : fields)
	{
		if (field.key == kFollowsName)
		{
			std::string_view follows;
			if (field.value.get(follows) != simdjson::SUCCESS || follows.empty())
				return "follows what is not a mesh's name";
			if (fields.size() != 1)
				return std::format(
				    "follows '{}', whose cloth it is of, and gives more of its own", follows);
			mark.follows = follows;
			return {};
		}
		if (field.key == kLayerName)
			return "is a layer of an outfit, which is not built yet (J204c)";
		if (field.key == kClothName)
		{
			std::string_view cloth;
			if (field.value.get(cloth) != simdjson::SUCCESS)
				return "has a cloth that is not a name";
			mark.cloth = cloth;
		}
		else if (field.key == kReachName)
		{
			if (!ReadFloat(field.value, mark.reach) || !(mark.reach > 0.0f))
				return "has a reach that is not a distance above 0, in metres";
		}
		else
			return std::format("has '{}', which is nothing a garment has", field.key);
	}
	if (mark.cloth.empty())
		return "names no cloth";
	if (!(mark.reach > 0.0f))
		return "has no reach, how far what hangs free may go, in metres";
	return {};
}


// What a node's extras say of it as a rod (Extras.h); false for a malformed one.
bool ReadRodMark(simdjson::dom::element element, RodMark &mark)
{
	simdjson::dom::object fields;
	if (element.get(fields) != simdjson::SUCCESS)
		return false;
	for (const auto field : fields)
		if (field.key == kRoundName ? !ReadFloat(field.value, mark.round)
		    : field.key == kTaperName
		        ? !ReadFloat(field.value, mark.taper)
		        : field.key != kOverName || field.value.get(mark.over) != simdjson::SUCCESS)
			return false;
	return mark.round >= 0.0f && mark.round <= 1.0f && mark.taper > -1.0f && mark.taper < 1.0f;
}


// A clip's events and velocity (Extras.h); false for either malformed.
bool ReadClipMarks(simdjson::dom::object extras, ClipMarks &marks)
{
	simdjson::dom::element element;
	if (extras[kEventsName].get(element) == simdjson::SUCCESS)
	{
		simdjson::dom::object events;
		if (element.get(events) != simdjson::SUCCESS)
			return false;
		for (const auto field : events)
		{
			if (field.key.empty())
				return false;
			const auto add = [&](simdjson::dom::element time)
			{
				ClipMark &mark = marks.events.emplace_back();
				mark.name = field.key;
				return ReadMagnitude(time, mark.time);
			};
			simdjson::dom::array times;
			if (field.value.get(times) != simdjson::SUCCESS)
			{
				if (!add(field.value))
					return false;
				continue;
			}
			for (const simdjson::dom::element time : times)
				if (!add(time))
					return false;
		}
		std::ranges::sort(
		    marks.events, [](const ClipMark &a, const ClipMark &b)
		    { return std::tie(a.time, a.name) < std::tie(b.time, b.name); });
	}
	if (extras[kVelocityName].get(element) != simdjson::SUCCESS)
		return true;
	simdjson::dom::array velocity;
	auto &read = marks.velocity.emplace();
	if (element.get(velocity) != simdjson::SUCCESS || velocity.size() != read.size())
		return false;
	std::size_t axis = 0;
	for (const simdjson::dom::element value : velocity)
		if (!ReadFloat(value, read[axis++]))
			return false;
	return true;
}


void ReadExtras(
    simdjson::dom::object *pExtras, std::size_t index, fastgltf::Category category, void *pUser)
{
	auto &parsed = *static_cast<ParsedExtras *>(pUser);
	if (category == fastgltf::Category::Animations)
	{
		ClipMarks marks;
		if (!ReadClipMarks(*pExtras, marks))
			parsed.malformedClip = index;
		else if (!marks.events.empty() || marks.velocity)
			parsed.clipMarks.emplace_back(index, std::move(marks));
		return;
	}
	simdjson::dom::element names;
	if (category == fastgltf::Category::Meshes &&
	    (*pExtras)[kTargetNamesName].get(names) == simdjson::SUCCESS)
	{
		simdjson::dom::array array;
		if (names.get(array) != simdjson::SUCCESS)
		{
			parsed.malformed = true;
			return;
		}
		std::vector<std::string> read;
		for (const simdjson::dom::element name : array)
		{
			std::string_view text;
			if (name.get(text) != simdjson::SUCCESS)
			{
				parsed.malformed = true;
				return;
			}
			read.emplace_back(text);
		}
		parsed.targetNames.emplace_back(index, std::move(read));
	}
	simdjson::dom::element regions;
	if (category == fastgltf::Category::Meshes &&
	    (*pExtras)[kWrinkleRegionsName].get(regions) == simdjson::SUCCESS)
	{
		std::vector<WrinkleRegion> read;
		if (!ReadWrinkleRegions(regions, read))
		{
			parsed.malformed = true;
			return;
		}
		parsed.wrinkleRegions.emplace_back(index, std::move(read));
	}
	simdjson::dom::element drivers;
	if (category == fastgltf::Category::Meshes &&
	    (*pExtras)[kPoseDriversName].get(drivers) == simdjson::SUCCESS)
	{
		std::vector<PoseDriver> read;
		if (!ReadPoseDrivers(drivers, read))
		{
			parsed.malformedPoseDrivers = index;
			return;
		}
		parsed.poseDrivers.emplace_back(index, std::move(read));
	}
	simdjson::dom::element garment;
	if (category == fastgltf::Category::Meshes &&
	    (*pExtras)[kGarmentName].get(garment) == simdjson::SUCCESS)
	{
		GarmentMark mark;
		if (std::string problem = ReadGarmentMark(garment, mark); !problem.empty())
		{
			parsed.malformedGarment.emplace(index, std::move(problem));
			return;
		}
		parsed.garments.emplace_back(index, std::move(mark));
	}
	if (simdjson::dom::element rod;
	    category == fastgltf::Category::Nodes && (*pExtras)[kRodName].get(rod) == simdjson::SUCCESS)
	{
		if (RodMark mark; ReadRodMark(rod, mark))
			parsed.rods.emplace_back(index, mark);
		else
			parsed.malformedRod = index;
		return;
	}
	if (category == fastgltf::Category::Materials)
	{
		std::optional<MaterialSubsurface> subsurface;
		if (!ReadSubsurface(*pExtras, subsurface))
		{
			parsed.malformedSubsurface = index;
			return;
		}
		if (subsurface)
			parsed.subsurfaces.emplace_back(index, *subsurface);
	}
	simdjson::dom::object ours;
	if ((*pExtras)[kExtrasObject].get(ours) != simdjson::SUCCESS)
		return;
	if (category == fastgltf::Category::Scenes)
	{
		std::string_view key;
		simdjson::dom::element groups;
		if (ours[kCookKeyName].get(key) != simdjson::SUCCESS ||
		    (ours[kLevelGroupsName].get(groups) == simdjson::SUCCESS &&
		     !ReadLevelGroups(groups, parsed.levelGroups)))
			parsed.malformed = true;
		else
		{
			parsed.cookKey = key;
			parsed.cooked = true;
		}
		return;
	}
	if (category == fastgltf::Category::Materials)
	{
		std::string_view path;
		if (ours[kMaterialName].get(path) == simdjson::SUCCESS && !path.empty())
			parsed.materials.emplace_back(index, path);
		else
			parsed.malformed = true;
		return;
	}
	if (category != fastgltf::Category::Meshes)
		return;
	simdjson::dom::array levels;
	if (ours[kLevelsName].get(levels) != simdjson::SUCCESS || levels.size() == 0)
	{
		parsed.malformed = true;
		return;
	}
	std::vector<MeshLevel> read;
	std::uint32_t first = 0;
	for (const simdjson::dom::element level : levels)
	{
		std::uint64_t count{};
		simdjson::dom::element errorElement;
		double error{};

		// The finest level's error is 0 and none is less than the finer level's, so none is negative,
		// as the cook writes them; each is a float.
		if (level[kPrimitivesName].get(count) != simdjson::SUCCESS ||
		    level[kErrorName].get(errorElement) != simdjson::SUCCESS ||
		    !ReadNumber(errorElement, error) || count == 0 ||
		    count > std::numeric_limits<std::uint32_t>::max() ||
		    error > std::numeric_limits<float>::max() ||
		    (read.empty() ? error != 0.0 : static_cast<float>(error) < read.back().error))
		{
			parsed.malformed = true;
			return;
		}


		// As far as its error where it was not measured.
		double stray = error;
		if (simdjson::dom::element element;
		    level[kStrayName].get(element) != simdjson::NO_SUCH_FIELD &&
		    (!ReadNumber(element, stray) || stray < 0.0 || stray > std::numeric_limits<float>::max()))
		{
			parsed.malformed = true;
			return;
		}
		read.push_back(
		    {first, static_cast<std::uint32_t>(count), static_cast<float>(error),
		     static_cast<float>(stray)});
		first += static_cast<std::uint32_t>(count);
	}
	if (simdjson::dom::element element;
	    ours[kRayTracingLevelName].get(element) != simdjson::NO_SUCH_FIELD)
	{
		std::uint64_t level{};
		if (element.get(level) != simdjson::SUCCESS || level >= read.size())
		{
			parsed.malformed = true;
			return;
		}
		parsed.rayTracingLevels.emplace_back(index, static_cast<std::uint32_t>(level));
	}
	parsed.levels.emplace_back(index, std::move(read));
	ParsedSets sets;
	if (!ReadSets(ours, sets))
	{
		parsed.malformed = true;
		return;
	}
	parsed.sets.emplace_back(index, std::move(sets));
}


// Each material's factors within the ranges glTF's schemas give them, the core's and those of the
// extensions a library material takes (kTakenMaterialExtensions), so a shader is given none it is not
// made for: a negative attenuation colour once made pow's base negative. A normal map's scale and the
// anisotropy's rotation may be any finite number, the attenuation distance any above 0, its default
// infinity, and the IOR 0 or from 1.
void CheckMaterials(const fastgltf::Asset &asset, const std::string &name)
{
	constexpr float kAny = std::numeric_limits<float>::max();
	constexpr float kLeastIor = 1.0f;
	for (std::size_t index = 0; index < asset.materials.size(); ++index)
	{
		const fastgltf::Material &material = asset.materials[index];
		const auto refuse = [&](std::string_view field, float value)
		{
			throw std::runtime_error(
			    std::format(
			        "glTF material {} ('{}') has {} {}, outside what glTF allows: {}", index,
			        material.name, field, value, name));
		};

		const auto check = [&](std::string_view field, float value, float low, float high)
		{
			if (std::isnan(value) || value < low || value > high)
				refuse(field, value);
		};
		const auto checkEach = [&](std::string_view field, const auto &values, float low, float high)
		{
			for (std::size_t component = 0; component < values.size(); ++component)
				check(field, values[component], low, high);
		};
		const auto &pbr = material.pbrData;
		checkEach("baseColorFactor", pbr.baseColorFactor, 0.0f, 1.0f);
		check("metallicFactor", pbr.metallicFactor, 0.0f, 1.0f);
		check("roughnessFactor", pbr.roughnessFactor, 0.0f, 1.0f);
		checkEach("emissiveFactor", material.emissiveFactor, 0.0f, 1.0f);
		if (material.normalTexture)
			check(
			    "a normal map's scale", static_cast<float>(material.normalTexture->scale), -kAny, kAny);
		check("emissiveStrength", material.emissiveStrength, 0.0f, kAny);
		check("alphaCutoff", material.alphaCutoff, 0.0f, kAny);
		if (material.ior != 0.0f)
			check("ior", material.ior, kLeastIor, kAny);
		if (const auto &specular = material.specular)
		{
			check("specularFactor", specular->specularFactor, 0.0f, 1.0f);
			checkEach("specularColorFactor", specular->specularColorFactor, 0.0f, kAny);
		}
		if (const auto &coat = material.clearcoat)
		{
			check("clearcoatFactor", coat->clearcoatFactor, 0.0f, 1.0f);
			check("clearcoatRoughnessFactor", coat->clearcoatRoughnessFactor, 0.0f, 1.0f);
			if (coat->clearcoatNormalTexture)
				check(
				    "a clear coat normal map's scale",
				    static_cast<float>(coat->clearcoatNormalTexture->scale), -kAny, kAny);
		}
		if (const auto &sheen = material.sheen)
		{
			checkEach("sheenColorFactor", sheen->sheenColorFactor, 0.0f, 1.0f);
			check("sheenRoughnessFactor", sheen->sheenRoughnessFactor, 0.0f, 1.0f);
		}
		if (const auto &anisotropy = material.anisotropy)
		{
			check("anisotropyStrength", anisotropy->anisotropyStrength, 0.0f, 1.0f);
			check("anisotropyRotation", anisotropy->anisotropyRotation, -kAny, kAny);
		}
		if (const auto &transmission = material.transmission)
			check("transmissionFactor", transmission->transmissionFactor, 0.0f, 1.0f);
		if (const auto &volume = material.volume)
		{
			check("thicknessFactor", volume->thicknessFactor, 0.0f, kAny);
			checkEach("attenuationColor", volume->attenuationColor, 0.0f, 1.0f);
			if (!(volume->attenuationDistance > 0.0f))
				refuse("attenuationDistance", volume->attenuationDistance);
		}
		if (const auto &diffuse = material.diffuseTransmission)
		{
			check("diffuseTransmissionFactor", diffuse->diffuseTransmissionFactor, 0.0f, 1.0f);
			checkEach(
			    "diffuseTransmissionColorFactor", diffuse->diffuseTransmissionColorFactor, 0.0f, 1.0f);
		}
	}
}


std::span<const std::byte> BufferBytes(const fastgltf::Asset &asset, std::size_t bufferIndex)
{
	return std::visit(
	    [](const auto &source) -> std::span<const std::byte>
	    {
		    using Source = std::decay_t<decltype(source)>;
		    if constexpr (std::is_same_v<Source, fastgltf::sources::Array>)
			    return {source.bytes.data(), source.bytes.size_bytes()};
		    else if constexpr (std::is_same_v<Source, fastgltf::sources::Vector>)
			    return {source.bytes.data(), source.bytes.size()};
		    else if constexpr (std::is_same_v<Source, fastgltf::sources::ByteView>)
			    return source.bytes;
		    else
			    return {};
	    },
	    asset.buffers.at(bufferIndex).data);
}


// The first length bytes of a buffer's file, which must hold that many.
std::vector<std::byte> ReadBufferFile(
    const std::filesystem::path &path, std::size_t length, std::string_view uri,
    const std::string &name)
{
	std::error_code error;
	const std::uintmax_t size = std::filesystem::file_size(path, error);
	std::ifstream stream{path, std::ios::binary};
	std::vector<std::byte> bytes;
	if (!error && size >= length)
	{
		bytes.resize(length);
		stream.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(length));
	}
	if (error || size < length || !stream)
		throw std::runtime_error(
		    std::format(
		        "glTF model's buffer '{}' cannot be read, or is shorter than the buffer: {}", uri,
		        name));
	return bytes;
}


// Read here rather than by fastgltf's LoadExternalBuffers, which would follow a URI anywhere. Each
// buffer's file must lie within directory, so a model's URI cannot read what is outside it, and a file
// several buffers name is read once, as far as the longest of them.
void ReadBufferFiles(
    fastgltf::Asset &asset, const std::filesystem::path &directory, const std::string &name)
{
	struct File
	{
		std::string uri;
		std::size_t length{};
		std::size_t buffers{};
		std::vector<std::byte> bytes;
	};

	std::map<std::filesystem::path, File> files;
	std::vector<std::filesystem::path> paths(asset.buffers.size());
	std::size_t declared = 0;
	for (std::size_t index = 0; index < asset.buffers.size(); ++index)
	{
		const fastgltf::Buffer &buffer = asset.buffers[index];
		const auto *pSource = std::get_if<fastgltf::sources::URI>(&buffer.data);
		if (!pSource)
			continue;
		if (directory.empty())
			throw std::runtime_error(
			    "glTF model keeps a buffer in another file, which a resource cannot read: " + name +
			    " (make it a .glb, or embed the buffer)");
		const auto &uri = *pSource->uri;
		const std::optional<std::filesystem::path> path =
		    uri.isLocalPath() ? Core::FileWithin(directory, uri.fspath()) : std::nullopt;
		if (!path)
			throw std::runtime_error(
			    std::format(
			        "glTF model's buffer '{}' is outside its directory: {}", uri.string(), name));
		if (buffer.byteLength > kMaxBufferFileBytes - declared)
			throw std::runtime_error(
			    std::format(
			        "glTF model's buffer files are declared longer than {} bytes together: {}",
			        kMaxBufferFileBytes, name));
		declared += buffer.byteLength;
		paths[index] = *path;
		File &file = files[*path];
		if (file.buffers++ == 0 || buffer.byteLength > file.length)
		{
			file.uri = uri.string();
			file.length = buffer.byteLength;
		}
	}
	for (auto &[path, file] : files)
		file.bytes = ReadBufferFile(path, file.length, file.uri, name);
	for (std::size_t index = 0; index < asset.buffers.size(); ++index)
	{
		if (paths[index].empty())
			continue;
		File &file = files.at(paths[index]);
		const std::size_t length = asset.buffers[index].byteLength;

		// The last buffer to name a file takes its bytes, so a file named once is not copied.
		const std::span<const std::byte> prefix = std::span{file.bytes}.first(length);
		std::vector<std::byte> bytes = --file.buffers == 0
		                                   ? std::move(file.bytes)
		                                   : std::vector<std::byte>{prefix.begin(), prefix.end()};
		bytes.resize(length);
		asset.buffers[index].data = fastgltf::sources::Vector{std::move(bytes)};
	}
}


bool ValidCompression(const fastgltf::CompressedBufferView &compressed)
{
	switch (compressed.mode)
	{
		case fastgltf::MeshoptCompressionMode::Attributes:
			return compressed.byteStride != 0 &&
			       compressed.byteStride % kAttributeStrideAlignment == 0 &&
			       compressed.byteStride <= kMaxAttributeStride;
		case fastgltf::MeshoptCompressionMode::Triangles:
			if (compressed.count % kTriangleCorners != 0)
				return false;
			[[fallthrough]];
		case fastgltf::MeshoptCompressionMode::Indices:
			return compressed.byteStride == sizeof(std::uint16_t) ||
			       compressed.byteStride == sizeof(std::uint32_t);
	}
	return false;
}


// The fewest bytes a valid stream holds for what the view claims it decodes to, which is within
// kMaxDecodedViewBytes, so none of this wraps.
std::size_t LeastCompressedBytes(const fastgltf::CompressedBufferView &compressed)
{
	switch (compressed.mode)
	{
		case fastgltf::MeshoptCompressionMode::Attributes:
		{
			const std::size_t decoded = compressed.count * compressed.byteStride;
			return Math::DivideUp(decoded, kMostDecodedPerAttributeByte);
		}
		case fastgltf::MeshoptCompressionMode::Triangles:
			return kTriangleStreamFixedBytes + (compressed.count / kTriangleCorners);
		case fastgltf::MeshoptCompressionMode::Indices:
			return kSequenceStreamFixedBytes + compressed.count;
	}
	return 0;
}


bool InRange(std::size_t offset, std::size_t length, std::size_t size)
{
	return offset <= size && length <= size - offset;
}


// Each compressed view decoded into its fallback buffer, which then holds the bytes the file's
// accessors read, as an uncompressed file's buffer does. A fallback is made only as long as its views
// reach, whatever length it declares, and only once every view and the total have been checked, so a
// file refused before decoding costs no allocation.
void DecodeCompressedViews(fastgltf::Asset &asset, const std::string &name)
{
	const auto isFallback = [&](std::size_t index)
	{
		return index < asset.buffers.size() &&
		       std::holds_alternative<fastgltf::sources::Fallback>(asset.buffers[index].data);
	};
	const auto tooLarge = [&]
	{
		return std::runtime_error(
		    std::format(
		        "A glTF file's fallback buffers decode to more than {} bytes: {}", kMaxDecodedFileBytes,
		        name));
	};
	std::vector<std::size_t> extents(asset.buffers.size());
	std::vector<std::tuple<std::size_t, std::size_t, std::size_t>> streams;
	for (const auto &view : asset.bufferViews)
	{
		if (!view.meshoptCompression)
			continue;
		const fastgltf::CompressedBufferView &compressed = *view.meshoptCompression;
		if (!isFallback(view.bufferIndex))
			throw std::runtime_error(
			    "A compressed glTF view decodes into a buffer that is not its fallback: " + name);
		if (!ValidCompression(compressed))
			throw std::runtime_error(
			    "A compressed glTF view's stride or count breaks EXT_meshopt_compression: " + name);

		// meshoptimizer writes an index view's indices as numbers of its stride, so they are aligned
		// to it, as glTF aligns any accessor's data to its components; a vertex view to the 4 bytes
		// an attribute's stride is a multiple of. The gltf fuzz target found a view at an odd offset
		// (a misaligned store in meshopt_decodeIndexBuffer, 2026-11-28).
		const std::size_t alignment = compressed.mode == fastgltf::MeshoptCompressionMode::Attributes
		                                  ? kAttributeStrideAlignment
		                                  : compressed.byteStride;
		if (view.byteOffset % alignment != 0)
			throw std::runtime_error(
			    "A compressed glTF view's offset is not a multiple of its numbers' alignment: " + name);
		if (compressed.count > kMaxDecodedViewBytes / compressed.byteStride)
			throw std::runtime_error(
			    std::format(
			        "A compressed glTF view decodes to more than {} bytes: {}", kMaxDecodedViewBytes,
			        name));
		if (compressed.byteLength < LeastCompressedBytes(compressed))
			throw std::runtime_error(
			    std::format(
			        "A compressed glTF view of {} bytes claims more than meshoptimizer's codec decodes "
			        "them to: {}",
			        compressed.byteLength, name));
		if (compressed.count * compressed.byteStride != view.byteLength ||
		    !InRange(view.byteOffset, view.byteLength, asset.buffers[view.bufferIndex].byteLength) ||
		    !InRange(
		        compressed.byteOffset, compressed.byteLength,
		        BufferBytes(asset, compressed.bufferIndex).size()))
			throw std::runtime_error("A compressed glTF view is out of its buffers' range: " + name);
		if (compressed.filter != fastgltf::MeshoptCompressionFilter::None)
			throw std::runtime_error(
			    "A compressed glTF view uses a filter, which the cook never writes: " + name);

		// Each extent held to the total too, so their sum cannot wrap.
		auto &extent = extents[view.bufferIndex];
		extent = std::max(extent, view.byteOffset + view.byteLength);
		if (extent > kMaxDecodedFileBytes)
			throw tooLarge();
		streams.emplace_back(compressed.bufferIndex, compressed.byteOffset, compressed.byteLength);
	}
	if (std::accumulate(extents.begin(), extents.end(), std::size_t{0}) > kMaxDecodedFileBytes)
		throw tooLarge();

	// Each view's stream bytes bound what it decodes to (LeastCompressedBytes) only if no other view
	// names them: four views of one stream once decoded 1 GiB from 256 KiB of it.
	std::ranges::sort(streams);
	for (std::size_t index = 1; index < streams.size(); ++index)
	{
		const auto [buffer, offset, length] = streams[index - 1];
		if (std::get<0>(streams[index]) == buffer && std::get<1>(streams[index]) < offset + length)
			throw std::runtime_error(
			    "Compressed glTF views name the same bytes of a stream, which the cook never writes: " +
			    name);
	}

	std::vector<std::vector<std::byte>> decoded(asset.buffers.size());
	for (std::size_t index = 0; index < asset.buffers.size(); ++index)
		decoded[index].resize(extents[index]);
	for (auto &view : asset.bufferViews)
	{
		if (!view.meshoptCompression)
			continue;
		const fastgltf::CompressedBufferView &compressed = *view.meshoptCompression;
		const auto source = BufferBytes(asset, compressed.bufferIndex);
		const auto *pSource =
		    reinterpret_cast<const unsigned char *>(source.data() + compressed.byteOffset);
		void *pTarget = decoded[view.bufferIndex].data() + view.byteOffset;
		int result = -1;
		switch (compressed.mode)
		{
			case fastgltf::MeshoptCompressionMode::Attributes:
				result = meshopt_decodeVertexBuffer(
				    pTarget, compressed.count, compressed.byteStride, pSource, compressed.byteLength);
				break;
			case fastgltf::MeshoptCompressionMode::Triangles:
				result = meshopt_decodeIndexBuffer(
				    pTarget, compressed.count, compressed.byteStride, pSource, compressed.byteLength);
				break;
			case fastgltf::MeshoptCompressionMode::Indices:
				result = meshopt_decodeIndexSequence(
				    pTarget, compressed.count, compressed.byteStride, pSource, compressed.byteLength);
				break;
		}
		if (result != 0)
			throw std::runtime_error(
			    std::format("A compressed glTF view does not decode ({}): {}", result, name));
		view.meshoptCompression = {};
	}

	for (std::size_t index = 0; index < asset.buffers.size(); ++index)
		if (isFallback(index))
		{
			asset.buffers[index].byteLength = extents[index];
			asset.buffers[index].data = fastgltf::sources::Vector{std::move(decoded[index])};
		}
}


// Every index the file holds names something it has, so a reader can follow one unchecked; only
// what the parser fills is checked, the indices of the extensions in kGltfExtensions with the core's.
void CheckIndices(const fastgltf::Asset &asset, const std::string &name)
{
	const auto check = [&](std::string_view holder, std::size_t at, std::size_t index,
	                       std::size_t count, std::string_view target)
	{
		if (index >= count)
			throw std::runtime_error(
			    std::format(
			        "glTF model's {} {} names {} {}, which the model lacks: {}", holder, at, target,
			        index, name));
	};
	const std::size_t accessors = asset.accessors.size();
	const std::size_t buffers = asset.buffers.size();
	const std::size_t views = asset.bufferViews.size();
	const std::size_t nodes = asset.nodes.size();
	for (std::size_t at = 0; at < views; ++at)
	{
		const fastgltf::BufferView &view = asset.bufferViews[at];
		check("buffer view", at, view.bufferIndex, buffers, "buffer");
		if (view.meshoptCompression)
			check("buffer view", at, view.meshoptCompression->bufferIndex, buffers, "buffer");
	}

	for (std::size_t at = 0; at < accessors; ++at)
	{
		const fastgltf::Accessor &accessor = asset.accessors[at];
		if (accessor.sparse)
		{
			check("accessor", at, accessor.sparse->indicesBufferView, views, "buffer view");
			check("accessor", at, accessor.sparse->valuesBufferView, views, "buffer view");
		}
		if (accessor.bufferViewIndex)
			check("accessor", at, *accessor.bufferViewIndex, views, "buffer view");
	}
	for (std::size_t at = 0; at < asset.images.size(); ++at)
		if (const auto *pView = std::get_if<fastgltf::sources::BufferView>(&asset.images[at].data))
			check("image", at, pView->bufferViewIndex, views, "buffer view");
	for (std::size_t at = 0; at < asset.textures.size(); ++at)
	{
		const fastgltf::Texture &texture = asset.textures[at];
		if (texture.samplerIndex)
			check("texture", at, *texture.samplerIndex, asset.samplers.size(), "sampler");
		if (texture.imageIndex)
			check("texture", at, *texture.imageIndex, asset.images.size(), "image");
		if (texture.basisuImageIndex)
			check("texture", at, *texture.basisuImageIndex, asset.images.size(), "image");
	}
	for (std::size_t at = 0; at < asset.materials.size(); ++at)
	{
		const fastgltf::Material &material = asset.materials[at];
		const auto slot = [&](const auto &texture)
		{
			if (texture)
				check("material", at, texture->textureIndex, asset.textures.size(), "texture");
		};
		slot(material.pbrData.baseColorTexture);
		slot(material.pbrData.metallicRoughnessTexture);
		slot(material.occlusionTexture);
		slot(material.emissiveTexture);

		// The normal map's and the extensions' (KHR_materials_*), whose fields the parser fills.
		for (const MaterialTextureUse &use : MaterialTextures(material))
			check("material", at, use.textureIndex, asset.textures.size(), "texture");
	}
	for (std::size_t at = 0; at < asset.meshes.size(); ++at)
		for (const fastgltf::Primitive &primitive : asset.meshes[at].primitives)
		{
			for (const fastgltf::Attribute &attribute : primitive.attributes)
				check("mesh", at, attribute.accessorIndex, accessors, "accessor");
			for (const auto &target : primitive.targets)
				for (const fastgltf::Attribute &attribute : target)
					check("mesh", at, attribute.accessorIndex, accessors, "accessor");
			if (primitive.indicesAccessor)
				check("mesh", at, *primitive.indicesAccessor, accessors, "accessor");
			if (primitive.materialIndex)
				check("mesh", at, *primitive.materialIndex, asset.materials.size(), "material");
		}

	// An accessor with no view is all zeros: a sparse one's base, as Blender writes a shape key's, or a
	// morph target's whole, as Blender writes a shape key with no deltas and the cook a wrinkle
	// region's (CookModel). Any other is of no use to a reader, which would still make its elements.
	std::vector<bool> morph(accessors, false);
	for (const fastgltf::Mesh &mesh : asset.meshes)
		for (const fastgltf::Primitive &primitive : mesh.primitives)
			for (const auto &target : primitive.targets)
				for (const fastgltf::Attribute &attribute : target)
					morph[attribute.accessorIndex] = true;
	for (std::size_t at = 0; at < accessors; ++at)
		if (!asset.accessors[at].bufferViewIndex && !asset.accessors[at].sparse && !morph[at])
			throw std::runtime_error(
			    std::format("glTF model's accessor {} has no buffer view: {}", at, name));
	for (std::size_t at = 0; at < nodes; ++at)
	{
		const fastgltf::Node &node = asset.nodes[at];
		if (node.meshIndex)
			check("node", at, *node.meshIndex, asset.meshes.size(), "mesh");
		if (node.skinIndex)
			check("node", at, *node.skinIndex, asset.skins.size(), "skin");
		if (node.cameraIndex)
			check("node", at, *node.cameraIndex, asset.cameras.size(), "camera");
		for (const std::size_t child : node.children)
			check("node", at, child, nodes, "node");
		for (const fastgltf::Attribute &attribute : node.instancingAttributes)
			check("node", at, attribute.accessorIndex, accessors, "accessor");
	}
	for (std::size_t at = 0; at < asset.skins.size(); ++at)
	{
		const fastgltf::Skin &skin = asset.skins[at];
		for (const std::size_t joint : skin.joints)
			check("skin", at, joint, nodes, "node");
		if (skin.skeleton)
			check("skin", at, *skin.skeleton, nodes, "node");
		if (skin.inverseBindMatrices)
			check("skin", at, *skin.inverseBindMatrices, accessors, "accessor");
	}
	for (std::size_t at = 0; at < asset.scenes.size(); ++at)
		for (const std::size_t node : asset.scenes[at].nodeIndices)
			check("scene", at, node, nodes, "node");
	if (asset.defaultScene && *asset.defaultScene >= asset.scenes.size())
		throw std::runtime_error(
		    std::format(
		        "glTF model's default scene is scene {}, which the model lacks: {}",
		        *asset.defaultScene, name));
	for (std::size_t at = 0; at < asset.animations.size(); ++at)
	{
		const fastgltf::Animation &animation = asset.animations[at];
		for (const fastgltf::AnimationSampler &sampler : animation.samplers)
		{
			check("animation", at, sampler.inputAccessor, accessors, "accessor");
			check("animation", at, sampler.outputAccessor, accessors, "accessor");
		}
		for (const fastgltf::AnimationChannel &channel : animation.channels)
		{
			check("animation", at, channel.samplerIndex, animation.samplers.size(), "sampler");
			if (channel.nodeIndex)
				check("animation", at, *channel.nodeIndex, nodes, "node");

			// fastgltf keeps a path it does not know as a number of none of its own, which no
			// accessor's use is checked for, and the rig reader read as a scale (the gltf fuzz
			// target's "rota&ion", where fastgltf asserted on a rotation read as a vec3, 2026-11-28).
			using enum fastgltf::AnimationPath;
			if (channel.path != Translation && channel.path != Rotation && channel.path != Scale &&
			    channel.path != Weights)
				throw std::runtime_error(
				    std::format(
				        "glTF model's animation {} has a channel of a path glTF does not define: {}",
				        at, name));
		}
	}
}


// The perspective camera of the file's whose field of view a pointer names,
// /cameras/<n>/perspective/yfov; nothing for any other.
std::optional<std::size_t> ZoomedCamera(const fastgltf::Asset &asset, std::string_view pointer)
{
	constexpr std::string_view kBefore = "/cameras/";
	constexpr std::string_view kAfter = "/perspective/yfov";
	if (!pointer.starts_with(kBefore) || !pointer.ends_with(kAfter) ||
	    pointer.size() < kBefore.size() + kAfter.size())
		return std::nullopt;
	pointer.remove_prefix(kBefore.size());
	pointer.remove_suffix(kAfter.size());
	const std::optional<std::size_t> camera = Core::ParseNumber<std::size_t>(pointer);
	if (!camera || *camera >= asset.cameras.size() ||
	    !std::holds_alternative<fastgltf::Camera::Perspective>(asset.cameras[*camera].camera))
		return std::nullopt;
	return camera;
}


// The clips' KHR_animation_pointer channels, read from the file's JSON, since fastgltf keeps only that
// a channel names no node: one that zooms a camera is given the path whose values are numbers too, and
// returned with its clip's place; one that moves anything else is left out, as no reader takes it.
std::vector<std::pair<std::size_t, ZoomChannel>> TakePointers(
    std::span<const std::byte> bytes, fastgltf::Asset &asset)
{
	std::vector<std::pair<std::size_t, ZoomChannel>> zooms;
	if (std::ranges::find(asset.extensionsUsed, kPointerExtension) == asset.extensionsUsed.end())
		return zooms;

	// A .glb's JSON is its first chunk; fastgltf has read both, so the chunk lies within the bytes.
	std::string_view json = Core::AsText(bytes);
	if (json.starts_with(kGlbMagic))
	{
		std::uint32_t length{};
		std::memcpy(&length, json.data() + kGlbHeaderBytes, sizeof(length));
		json = json.substr(kGlbHeaderBytes + kGlbChunkHeaderBytes, length);
	}
	simdjson::dom::parser parser;
	simdjson::dom::array animations;
	if (parser.parse(json.data(), json.size())["animations"].get(animations) != simdjson::SUCCESS)
		return zooms;
	std::size_t clip = 0;
	for (const simdjson::dom::element animation : animations)
	{
		auto &channels = asset.animations.at(clip).channels;
		std::size_t at = 0;
		for (const simdjson::dom::element source : animation["channels"].get_array())
		{
			const simdjson::dom::element target = source["target"];
			std::string_view path;
			if (target["path"].get(path) != simdjson::SUCCESS || path != "pointer")
			{
				++at;
				continue;
			}
			std::string_view pointer;
			const std::optional<std::size_t> camera =
			    target["extensions"][kPointerExtension]["pointer"].get(pointer) == simdjson::SUCCESS
			        ? ZoomedCamera(asset, pointer)
			        : std::nullopt;
			if (!camera)
			{
				channels.erase(channels.begin() + static_cast<std::ptrdiff_t>(at));
				continue;
			}
			channels.at(at).path = fastgltf::AnimationPath::Weights;
			channels.at(at).nodeIndex.reset();
			zooms.emplace_back(clip, ZoomChannel{at++, *camera});
		}
		++clip;
	}
	return zooms;
}


// glTF's nodes are trees: a node with two parents, or that is its own ancestor, would send a reader
// walking the hierarchy round for ever.
void CheckHierarchy(const fastgltf::Asset &asset, const std::string &name)
{
	std::vector<bool> parented(asset.nodes.size());
	for (const fastgltf::Node &node : asset.nodes)
		for (const std::size_t child : node.children)
		{
			if (parented[child])
				throw std::runtime_error(
				    std::format("glTF model's node {} has two parents: {}", child, name));
			parented[child] = true;
		}

	// With a parent at most, a node no root reaches is in a cycle, or below one.
	std::vector<std::size_t> reached;
	for (std::size_t node = 0; node < asset.nodes.size(); ++node)
		if (!parented[node])
			reached.push_back(node);
	for (std::size_t next = 0; next < reached.size(); ++next)
		std::ranges::copy(asset.nodes[reached[next]].children, std::back_inserter(reached));
	if (reached.size() != asset.nodes.size())
		throw std::runtime_error("glTF model has a node that is its own ancestor: " + name);
}


// What a file's primitives and clips give its readers to make, held to kMaxReadVertices,
// kMaxReadIndices and kMaxReadKeys by their counts alone, before any bytes are read for them.
void CheckReads(const fastgltf::Asset &asset, const std::string &name)
{
	std::vector<std::size_t> reads(asset.meshes.size());
	for (const fastgltf::Node &node : asset.nodes)
		if (node.meshIndex)
			++reads[*node.meshIndex];
	std::size_t vertices = 0;
	std::size_t indices = 0;
	const auto add = [&](std::size_t &total, std::size_t count, std::size_t times, std::size_t most,
	                     std::string_view holder, std::string_view what)
	{
		if (count > (most - total) / times)
			throw std::runtime_error(
			    std::format(
			        "glTF model's {} give its readers more than {} {} together: {}", holder, most, what,
			        name));
		total += count * times;
	};
	for (std::size_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
	{
		const auto &primitives = asset.meshes[mesh].primitives;
		const std::vector<std::size_t> sharing = FirstSharing(asset.meshes[mesh]);
		std::size_t meshVertices = 0;
		std::size_t meshIndices = 0;
		for (std::size_t at = 0; at < primitives.size(); ++at)
		{
			const fastgltf::Primitive &primitive = primitives[at];
			const auto position = primitive.findAttribute("POSITION");
			const std::size_t count = position == primitive.attributes.end()
			                              ? 0
			                              : asset.accessors[position->accessorIndex].count;
			if (sharing[at] == at)
			{
				add(meshVertices, count, 1, kMaxReadVertices, "primitives", "vertices");

				// A morph target's attributes count as many as they hold: the renderer reads a target
				// for the vertices it moves (ModelGltf.cpp), so a sparse one with no view below it
				// costs its values and one with neither nothing; the cook, which reads a source's
				// whole, holds the source to its own count (CookModel).
				for (const auto &target : primitive.targets)
					for (const fastgltf::Attribute &attribute : target)
					{
						const fastgltf::Accessor &accessor = asset.accessors[attribute.accessorIndex];
						const std::size_t held = accessor.bufferViewIndex ? accessor.count
						                         : accessor.sparse        ? accessor.sparse->count
						                                                  : 0;
						add(meshVertices, held, 1, kMaxReadVertices, "primitives", "vertices");
					}
			}
			add(meshIndices,
			    primitive.indicesAccessor ? asset.accessors[*primitive.indicesAccessor].count : count,
			    1, kMaxReadIndices, "primitives", "indices");
		}
		const std::size_t times = std::max(reads[mesh], std::size_t{1});
		add(vertices, meshVertices, times, kMaxReadVertices, "primitives", "vertices");
		add(indices, meshIndices, times, kMaxReadIndices, "primitives", "indices");
	}

	std::size_t keys = 0;
	for (const fastgltf::Animation &animation : asset.animations)
		for (const fastgltf::AnimationChannel &channel : animation.channels)
		{
			const fastgltf::AnimationSampler &sampler = animation.samplers[channel.samplerIndex];
			for (const std::size_t accessor : {sampler.inputAccessor, sampler.outputAccessor})
				add(keys, asset.accessors[accessor].count, 1, kMaxReadKeys, "clips", "keys");
		}
}


// A sparse accessor's indices and values within their views, and its indices rising within its count,
// as glTF requires: fastgltf's accessor tools read as many of each as it claims, and match each index
// in turn against the element they are at, so one out of order would be skipped.
void CheckSparse(
    const fastgltf::Asset &asset, const fastgltf::Accessor &accessor, std::size_t index,
    const std::string &name)
{
	const fastgltf::SparseAccessor &sparse = *accessor.sparse;
	const auto refuse = [&](std::string_view what)
	{
		return std::runtime_error(
		    std::format("glTF model's sparse accessor {} {}: {}", index, what, name));
	};
	using enum fastgltf::ComponentType;
	const fastgltf::ComponentType indexType = sparse.indexComponentType;
	if (indexType != UnsignedByte && indexType != UnsignedShort && indexType != UnsignedInt)
		throw refuse("has indices of a type glTF does not allow");
	if (sparse.count == 0 || sparse.count > accessor.count)
		throw refuse("has no indices, or more than its count");
	const std::size_t indexSize = fastgltf::getComponentByteSize(indexType);
	const std::size_t valueSize = fastgltf::getElementByteSize(accessor.type, accessor.componentType);
	const auto within = [&](std::size_t view, std::size_t offset, std::size_t size)
	{
		const std::size_t length = asset.bufferViews[view].byteLength;
		return offset <= length && sparse.count <= (length - offset) / size;
	};
	if (valueSize == 0)
		throw refuse("is of a type glTF does not define");
	if (!within(sparse.indicesBufferView, sparse.indicesByteOffset, indexSize) ||
	    !within(sparse.valuesBufferView, sparse.valuesByteOffset, valueSize))
		throw refuse("has indices or values outside their views");
	const std::span<const std::byte> view =
	    BufferBytes(asset, asset.bufferViews[sparse.indicesBufferView].bufferIndex)
	        .subspan(asset.bufferViews[sparse.indicesBufferView].byteOffset + sparse.indicesByteOffset);
	std::optional<std::uint32_t> previous;
	for (std::size_t at = 0; at < sparse.count; ++at)
	{
		std::uint32_t read = 0;
		std::memcpy(&read, view.data() + (at * indexSize), indexSize);
		if (read >= accessor.count || (previous && read <= *previous))
			throw refuse("has indices that do not rise within its count");
		previous = read;
	}
}


// fastgltf's accessor tools and buffer adapter read wherever a view or accessor points, so every view
// is held within its buffer and every accessor within its view, before a reader iterates them.
void CheckBounds(const fastgltf::Asset &asset, const std::string &name)
{
	for (std::size_t index = 0; index < asset.bufferViews.size(); ++index)
	{
		const fastgltf::BufferView &view = asset.bufferViews[index];
		if (!InRange(view.byteOffset, view.byteLength, BufferBytes(asset, view.bufferIndex).size()))
			throw std::runtime_error(
			    std::format("glTF model's buffer view {} lies outside its buffer: {}", index, name));
	}

	std::vector<bool> morph(asset.accessors.size(), false);
	for (const fastgltf::Mesh &mesh : asset.meshes)
		for (const fastgltf::Primitive &primitive : mesh.primitives)
			for (const auto &target : primitive.targets)
				for (const fastgltf::Attribute &attribute : target)
					morph[attribute.accessorIndex] = true;
	for (std::size_t index = 0; index < asset.accessors.size(); ++index)
	{
		const fastgltf::Accessor &accessor = asset.accessors[index];
		if (accessor.sparse)
		{
			if (!morph[index])
				throw std::runtime_error(
				    std::format(
				        "glTF model's accessor {} is sparse and not a morph target's, which is not "
				        "read: {}",
				        index, name));
			CheckSparse(asset, accessor, index, name);
		}
		if (fastgltf::validateAccessorBounds(asset, accessor) != fastgltf::Error::None)
			throw std::runtime_error(
			    std::format(
			        "glTF model's accessor {} lies outside its view or buffer: {}", index, name));
	}
}


// A mesh's wrinkle regions against its targets' names: each region named once, or unnamed with no
// drivers, a mask's channel no region uses; each driver a target that is not a region's own channel,
// named once in its region; and each wrinkle.<region> target a region the mesh has.
void CheckWrinkleRegions(
    const std::vector<WrinkleRegion> &regions, const std::vector<std::string> &targets,
    std::size_t mesh, const std::string &name)
{
	const auto refuse = [&](const std::string &what)
	{
		throw std::runtime_error(
		    std::format("glTF model's mesh {} has a wrinkle region {}: {}", mesh, what, name));
	};
	const auto isRegion = [&](std::string_view region)
	{
		return !region.empty() &&
		       std::ranges::find(regions, region, &WrinkleRegion::name) != regions.end();
	};
	for (std::size_t index = 0; index < regions.size(); ++index)
	{
		const WrinkleRegion &region = regions[index];
		if (region.name.empty() && !region.drivers.empty())
			refuse("with no name and drivers");
		for (std::size_t earlier = 0; earlier < index && !region.name.empty(); ++earlier)
			if (regions[earlier].name == region.name)
				refuse(std::format("named twice, '{}'", region.name));
		for (std::size_t driver = 0; driver < region.drivers.size(); ++driver)
		{
			const std::string &shape = region.drivers[driver].shape;
			if (std::ranges::find(targets, shape) == targets.end() ||
			    shape.starts_with(kWrinkleShapePrefix))
				refuse(
				    std::format(
				        "'{}' driven by '{}', which is not a shape of its", region.name, shape));
			for (std::size_t earlier = 0; earlier < driver; ++earlier)
				if (region.drivers[earlier].shape == shape)
					refuse(std::format("'{}' driven twice by '{}'", region.name, shape));
		}
	}
	for (const std::string &target : targets)
		if (target.starts_with(kWrinkleShapePrefix) &&
		    !isRegion(std::string_view{target}.substr(kWrinkleShapePrefix.size())))
			refuse(std::format("channel '{}' for a region it lacks", target));
}


// Each mesh's pose drivers against the file's nodes and the mesh's targets: each joint one node's name
// alone; each shape a target that is not a control rig's control, which nothing would read, driven by
// one driver, and weighed once in a pose; and some shape driven. Each is given the node and the targets
// it names, and its poses solved.
void ResolvePoseDrivers(
    const fastgltf::Asset &asset, const std::vector<std::vector<std::string>> &targetNames,
    const std::string &name, std::vector<std::vector<PoseDriver>> &meshes)
{
	if (std::ranges::all_of(meshes, &std::vector<PoseDriver>::empty))
		return;
	std::map<std::string_view, std::vector<std::size_t>> nodes;
	for (std::size_t node = 0; node < asset.nodes.size(); ++node)
		nodes[asset.nodes[node].name].push_back(node);
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		std::map<std::string_view, std::size_t> targets;
		for (std::size_t target = 0; target < targetNames[mesh].size(); ++target)
			targets.emplace(targetNames[mesh][target], target);
		std::set<std::size_t> driven;
		for (PoseDriver &driver : meshes[mesh])
		{
			const auto refuse = [&](const std::string &what)
			{
				throw std::runtime_error(
				    std::format(
				        "glTF model's mesh {} has a pose driver on joint '{}', {}: {}", mesh,
				        driver.joint, what, name));
			};
			const auto node = nodes.find(driver.joint);
			if (node == nodes.end())
				refuse("which no node is named");
			if (node->second.size() != 1)
				refuse(std::format("which {} nodes are named", node->second.size()));
			driver.node = node->second.front();
			std::set<std::size_t> weighed;
			std::vector<glm::quat> rotations;
			for (DriverPose &pose : driver.poses)
			{
				rotations.push_back(pose.rotation);
				std::set<std::size_t> posed;
				for (DriverShape &shape : pose.shapes)
				{
					const auto target = targets.find(shape.shape);
					if (target == targets.end() || shape.shape.starts_with(kControlShapePrefix))
						refuse(std::format("driving '{}', which is not a shape of its", shape.shape));
					shape.target = target->second;
					if (driven.contains(shape.target))
						refuse(std::format("driving '{}', which another drives", shape.shape));
					if (!posed.insert(shape.target).second)
						refuse(std::format("weighing '{}' twice in a pose", shape.shape));
				}
				weighed.merge(posed);
			}
			if (weighed.empty())
				refuse("driving no shape");
			driver.targets.assign(weighed.begin(), weighed.end());
			driven.merge(weighed);
			try
			{
				driver.solver = PoseSolver{driver.measure, rotations};
			}
			catch (const std::runtime_error &error)
			{
				refuse(error.what());
			}
		}
	}
}


// A mesh's finest level as the file has it, for its garment (MakeGarment). Throws saying what it lacks,
// and no file.
GarmentSource ReadGarmentSource(
    const fastgltf::Asset &asset, const fastgltf::Mesh &mesh, std::uint32_t primitives,
    std::size_t skinJoints)
{
	GarmentSource source;
	bool patterned = false;
	for (std::uint32_t index = 0; index < primitives; ++index)
	{
		const fastgltf::Primitive &primitive = mesh.primitives[index];
		if (primitive.type != fastgltf::PrimitiveType::Triangles)
			throw std::runtime_error("is not of triangles");
		const auto find = [&](std::string_view name) -> const fastgltf::Accessor *
		{
			const auto found = primitive.findAttribute(name);
			return found != primitive.attributes.end() ? &asset.accessors[found->accessorIndex]
			                                           : nullptr;
		};
		const auto need = [&](std::string_view name) -> const fastgltf::Accessor &
		{
			const fastgltf::Accessor *pFound = find(name);
			if (pFound == nullptr)
				throw std::runtime_error(std::format("has no {}", name));
			return *pFound;
		};
		const std::size_t base = source.vertices.size();
		const fastgltf::Accessor &positions = need("POSITION");
		source.vertices.resize(base + positions.count);
		fastgltf::iterateAccessorWithIndex<glm::vec3>(
		    asset, positions, [&](glm::vec3 value, std::size_t vertex)
		    { source.vertices[base + vertex].position = value; });
		fastgltf::iterateAccessorWithIndex<float>(
		    asset, need(kFreeAttribute),
		    [&](float value, std::size_t vertex) { source.vertices[base + vertex].free = value; });
		constexpr std::size_t kInfluencesASet = 4;
		for (std::size_t set = 0; set < kGarmentInfluences / kInfluencesASet; ++set)
		{
			const fastgltf::Accessor *pJoints = find(std::format("JOINTS_{}", set));
			const fastgltf::Accessor *pWeights = find(std::format("WEIGHTS_{}", set));
			if (pJoints == nullptr || pWeights == nullptr)
			{
				if (set == 0)
					throw std::runtime_error("has no weights to a skeleton's bones");
				continue;
			}
			const std::size_t first = set * kInfluencesASet;
			fastgltf::iterateAccessorWithIndex<glm::u16vec4>(
			    asset, *pJoints,
			    [&](glm::u16vec4 value, std::size_t vertex)
			    {
				    for (std::size_t influence = 0; influence < kInfluencesASet; ++influence)
					    source.vertices[base + vertex].joints[first + influence] =
					        value[static_cast<glm::length_t>(influence)];
			    });
			fastgltf::iterateAccessorWithIndex<glm::vec4>(
			    asset, *pWeights,
			    [&](glm::vec4 value, std::size_t vertex)
			    {
				    for (std::size_t influence = 0; influence < kInfluencesASet; ++influence)
					    source.vertices[base + vertex].weights[first + influence] =
					        std::max(value[static_cast<glm::length_t>(influence)], 0.0f);
			    });
		}
		if (const fastgltf::Accessor *pPattern = find(kPatternAttribute); pPattern != nullptr)
		{
			patterned = true;
			source.pattern.resize(source.vertices.size());
			fastgltf::iterateAccessorWithIndex<glm::vec2>(
			    asset, *pPattern,
			    [&](glm::vec2 value, std::size_t vertex) { source.pattern[base + vertex] = value; });
		}
		if (patterned && source.pattern.size() != source.vertices.size())
			throw std::runtime_error(
			    std::format("has {} on some of its materials and not on others", kPatternAttribute));
		std::vector<std::uint32_t> corners;
		if (primitive.indicesAccessor)
			fastgltf::iterateAccessor<std::uint32_t>(
			    asset, asset.accessors[*primitive.indicesAccessor],
			    [&](std::uint32_t corner) { corners.push_back(corner); });
		else
			for (std::uint32_t corner = 0; corner < positions.count; ++corner)
				corners.push_back(corner);
		if (std::ranges::any_of(
		        corners, [&](std::uint32_t corner) { return corner >= positions.count; }))
			throw std::runtime_error("has a triangle of a vertex it has not");
		const auto at = [&](std::size_t corner)
		{ return static_cast<std::uint32_t>(base + corners[corner]); };
		for (std::size_t corner = 0; corner + kTriangleCorners <= corners.size();
		     corner += kTriangleCorners)
			source.triangles.push_back({at(corner), at(corner + 1), at(corner + 2)});
	}
	for (GarmentVertex &vertex : source.vertices)
		for (std::size_t influence = 0; influence < kGarmentInfluences; ++influence)
		{
			if (!(vertex.weights[influence] > 0.0f))
				vertex.joints[influence] = 0;
			if (vertex.joints[influence] >= skinJoints)
				throw std::runtime_error("has weights to a bone its skin has not");
		}
	return source;
}


// The garment a mesh is by its mark, of the one skinned node that draws it, whose joints its vertices
// follow. Throws naming the mesh and the file.
Garment ReadGarment(
    const fastgltf::Asset &asset, std::size_t mesh, std::uint32_t primitives, GarmentMark mark,
    const std::string &name)
{
	const auto refuse = [&](std::string_view what)
	{
		throw std::runtime_error(
		    std::format("glTF model's garment '{}' {}: {}", asset.meshes[mesh].name, what, name));
	};
	const std::vector<bool> drawn = SceneNodes(asset);
	std::optional<std::size_t> wearer;
	for (std::size_t node = 0; node < asset.nodes.size(); ++node)
		if (drawn[node] && asset.nodes[node].meshIndex == mesh)
		{
			if (wearer)
				refuse("is drawn by two nodes, and one is simulated");
			wearer = node;
		}
	if (!wearer || !asset.nodes[*wearer].skinIndex ||
	    *asset.nodes[*wearer].skinIndex >= asset.skins.size())
		refuse("has no skin, so nothing wears it");
	const std::size_t joints = asset.skins[*asset.nodes[*wearer].skinIndex].joints.size();
	GarmentSource source;
	try
	{
		source = ReadGarmentSource(asset, asset.meshes[mesh], primitives, joints);
	}
	catch (const std::runtime_error &error)
	{
		refuse(error.what());
	}
	try
	{
		Garment garment = MakeGarment(std::move(mark), std::move(source));
		garment.node = *wearer;
		garment.skinJoints = joints;
		return garment;
	}
	catch (const std::runtime_error &error)
	{
		throw std::runtime_error(
		    std::format(
		        "glTF model's garment '{}': {}: {}", asset.meshes[mesh].name, error.what(), name));
	}
}


// The simulated mesh of that name, for a finished one to follow: one with its own skeleton, as the
// joints that pose its vertices are the other's. Throws naming the mesh and the file.
std::size_t FindFollowed(
    const fastgltf::Asset &asset, std::span<const std::optional<Garment>> garments, std::size_t mesh,
    std::string_view follows, const std::string &name)
{
	const auto refuse = [&](std::string_view what)
	{
		throw std::runtime_error(
		    std::format(
		        "glTF model's garment '{}' follows '{}', {}: {}", asset.meshes[mesh].name, follows,
		        what, name));
	};
	std::size_t followed = 0;
	while (followed < garments.size() &&
	       !(garments[followed] && std::string_view{asset.meshes[followed].name} == follows))
		++followed;
	if (followed == garments.size())
		refuse("and no garment of that name is simulated here: was it left out of the export?");
	const std::optional<std::size_t> skin{*asset.nodes[garments[followed]->node].skinIndex};
	const std::vector<bool> drawn = SceneNodes(asset);
	for (std::size_t node = 0; node < asset.nodes.size(); ++node)
		if (drawn[node] && asset.nodes[node].meshIndex == mesh &&
		    (!asset.nodes[node].skinIndex || *asset.nodes[node].skinIndex != *skin))
			refuse("which is on another skeleton: give both the one armature");
	return followed;
}


// An accessor's component type for a use, and whether it is normalised.
struct Component
{
	fastgltf::ComponentType type;
	bool normalized{false};
};

constexpr Component kFloat{fastgltf::ComponentType::Float};
constexpr Component kByte{fastgltf::ComponentType::Byte};
constexpr Component kByteNormalised{fastgltf::ComponentType::Byte, true};
constexpr Component kUnsignedByte{fastgltf::ComponentType::UnsignedByte};
constexpr Component kUnsignedByteNormalised{fastgltf::ComponentType::UnsignedByte, true};
constexpr Component kShort{fastgltf::ComponentType::Short};
constexpr Component kShortNormalised{fastgltf::ComponentType::Short, true};
constexpr Component kUnsignedShort{fastgltf::ComponentType::UnsignedShort};
constexpr Component kUnsignedShortNormalised{fastgltf::ComponentType::UnsignedShort, true};
constexpr Component kUnsignedInt{fastgltf::ComponentType::UnsignedInt};

// The component types glTF 2.0 allows each use, with KHR_mesh_quantization's for attributes:
// POSITION and TEXCOORD_n are quantised, NORMAL and TANGENT directions, COLOR_n and WEIGHTS_n unit
// values, and a clip's rotations and weights animated.
constexpr std::array kFloats{kFloat};
constexpr std::array kQuantised{
    kFloat,
    kByte,
    kByteNormalised,
    kUnsignedByte,
    kUnsignedByteNormalised,
    kShort,
    kShortNormalised,
    kUnsignedShort,
    kUnsignedShortNormalised};
constexpr std::array kDirections{kFloat, kByteNormalised, kShortNormalised};
constexpr std::array kUnitValues{kFloat, kUnsignedByteNormalised, kUnsignedShortNormalised};
constexpr std::array kJoints{kUnsignedByte, kUnsignedShort};
constexpr std::array kIndices{kUnsignedByte, kUnsignedShort, kUnsignedInt};
constexpr std::array kAnimated{
    kFloat, kByteNormalised, kUnsignedByteNormalised, kShortNormalised, kUnsignedShortNormalised};

// A morph target's POSITION, KHR_mesh_quantization's: its deltas are signed.
constexpr std::array kSignedQuantised{kFloat, kByte, kByteNormalised, kShort, kShortNormalised};


void CheckUse(
    const fastgltf::Asset &asset, std::size_t index, std::string_view use,
    std::initializer_list<fastgltf::AccessorType> types, std::span<const Component> components,
    const std::string &name)
{
	const fastgltf::Accessor &accessor = asset.accessors[index];
	const bool allowed = std::ranges::find(types, accessor.type) != types.end() &&
	                     std::ranges::any_of(
	                         components,
	                         [&](Component component)
	                         {
		                         return component.type == accessor.componentType &&
		                                component.normalized == accessor.normalized;
	                         });
	if (!allowed)
		throw std::runtime_error(
		    std::format(
		        "glTF model's accessor {} is not a type or component type glTF allows for {}: {}",
		        index, use, name));
}


// An attribute the engine does not know, as an application's own (_NAME), is any type; a garment's two
// are the engine's.
void CheckAttribute(
    const fastgltf::Asset &asset, const fastgltf::Attribute &attribute, const std::string &name)
{
	using enum fastgltf::AccessorType;
	const std::string_view semantic = attribute.name;
	const auto check =
	    [&](std::initializer_list<fastgltf::AccessorType> types, std::span<const Component> components)
	{ CheckUse(asset, attribute.accessorIndex, semantic, types, components, name); };
	if (semantic == "POSITION")
		check({Vec3}, kQuantised);
	else if (semantic == "NORMAL")
		check({Vec3}, kDirections);
	else if (semantic == "TANGENT")
		check({Vec4}, kDirections);
	else if (semantic.starts_with("TEXCOORD_"))
		check({Vec2}, kQuantised);
	else if (semantic.starts_with("COLOR_"))
		check({Vec3, Vec4}, kUnitValues);
	else if (semantic.starts_with("JOINTS_"))
		check({Vec4}, kJoints);
	else if (semantic.starts_with("WEIGHTS_"))
		check({Vec4}, kUnitValues);
	else if (semantic == kFreeAttribute)
		check({Scalar}, kFloats);
	else if (semantic == kPatternAttribute)
		check({Vec2}, kFloats);
}


// A primitive's morph targets: as many as the mesh's first primitive has, as glTF requires of every
// primitive of a mesh, since one set of weights serves them all; each POSITION, NORMAL and TANGENT, the
// attributes the readers take, of a type its use allows and a delta for each vertex. Any other a target
// has is read by nothing.
void CheckTargets(
    const fastgltf::Asset &asset, std::size_t mesh, std::size_t primitive, const std::string &name)
{
	using enum fastgltf::AccessorType;
	const auto &primitives = asset.meshes[mesh].primitives;
	const fastgltf::Primitive &read = primitives[primitive];
	if (read.targets.size() != primitives[0].targets.size())
		throw std::runtime_error(
		    std::format(
		        "glTF mesh {}'s primitives have different numbers of morph targets: {}", mesh, name));
	const std::size_t vertices =
	    read.attributes.empty() ? 0 : asset.accessors[read.attributes[0].accessorIndex].count;
	for (const auto &target : read.targets)
		for (const fastgltf::Attribute &attribute : target)
		{
			const std::string_view semantic = attribute.name;
			const std::string use = std::format("a morph target's {}", semantic);
			if (semantic == "POSITION")
				CheckUse(asset, attribute.accessorIndex, use, {Vec3}, kSignedQuantised, name);
			else if (semantic == "NORMAL" || semantic == "TANGENT")
				CheckUse(asset, attribute.accessorIndex, use, {Vec3}, kDirections, name);
			else
				continue;
			if (asset.accessors[attribute.accessorIndex].count != vertices)
				throw std::runtime_error(
				    std::format(
				        "glTF mesh {}'s primitive {} has a morph target's {} of a count not its "
				        "vertices': {}",
				        mesh, primitive, semantic, name));
		}
}


// A mesh's or a node's weights, one for each of its mesh's targets.
void CheckWeights(
    const fastgltf::Asset &asset, std::size_t count, std::size_t mesh, std::string_view holder,
    const std::string &name)
{
	const auto &primitives = asset.meshes[mesh].primitives;
	const std::size_t targets = primitives.empty() ? 0 : primitives[0].targets.size();
	if (count != 0 && count != targets)
		throw std::runtime_error(
		    std::format(
		        "glTF model's {} weights for mesh {} number {}, and it has {} morph targets: {}",
		        holder, mesh, count, targets, name));
}


// fastgltf's accessor tools read an element of the type a reader asks for, whatever an accessor holds,
// so each accessor is held to what its use allows. glTF gives a primitive's attributes one count,
// which a reader sizes its vertices by.
void CheckUses(const fastgltf::Asset &asset, const std::string &name)
{
	using enum fastgltf::AccessorType;
	const auto &accessors = asset.accessors;
	for (std::size_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
		for (std::size_t primitive = 0; primitive < asset.meshes[mesh].primitives.size(); ++primitive)
		{
			const fastgltf::Primitive &read = asset.meshes[mesh].primitives[primitive];
			for (const fastgltf::Attribute &attribute : read.attributes)
				CheckAttribute(asset, attribute, name);
			if (read.indicesAccessor)
				CheckUse(asset, *read.indicesAccessor, "indices", {Scalar}, kIndices, name);
			const bool even = std::ranges::all_of(
			    read.attributes,
			    [&](const auto &attribute)
			    {
				    return accessors[attribute.accessorIndex].count ==
				           accessors[read.attributes[0].accessorIndex].count;
			    });
			if (!even)
				throw std::runtime_error(
				    std::format(
				        "glTF mesh {}'s primitive {} has attributes of different counts: {}", mesh,
				        primitive, name));
			CheckTargets(asset, mesh, primitive, name);
		}
	for (std::size_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
		CheckWeights(asset, asset.meshes[mesh].weights.size(), mesh, "mesh", name);
	for (std::size_t node = 0; node < asset.nodes.size(); ++node)
		if (const auto &weights = asset.nodes[node].weights; !weights.empty())
		{
			if (!asset.nodes[node].meshIndex)
				throw std::runtime_error(
				    std::format("glTF node {} has weights and no mesh: {}", node, name));
			CheckWeights(asset, weights.size(), *asset.nodes[node].meshIndex, "node", name);
		}

	for (const fastgltf::Node &node : asset.nodes)
		for (const fastgltf::Attribute &attribute : node.instancingAttributes)
			if (attribute.name == "ROTATION")
				CheckUse(asset, attribute.accessorIndex, "its instances' turns", {Vec4}, kFloats, name);
			else
				CheckUse(
				    asset, attribute.accessorIndex, "its instances' places", {Vec3}, kFloats, name);
	for (const fastgltf::Skin &skin : asset.skins)
		if (skin.inverseBindMatrices)
			CheckUse(asset, *skin.inverseBindMatrices, "inverse-bind matrices", {Mat4}, kFloats, name);
	for (const fastgltf::Animation &animation : asset.animations)
	{
		for (const fastgltf::AnimationSampler &sampler : animation.samplers)
			CheckUse(asset, sampler.inputAccessor, "a clip's times", {Scalar}, kFloats, name);
		for (const fastgltf::AnimationChannel &channel : animation.channels)
		{
			const std::size_t output = animation.samplers[channel.samplerIndex].outputAccessor;
			switch (channel.path)
			{
				case fastgltf::AnimationPath::Translation:
				case fastgltf::AnimationPath::Scale:
					CheckUse(asset, output, "a clip's translations or scales", {Vec3}, kFloats, name);
					break;
				case fastgltf::AnimationPath::Rotation:
					CheckUse(asset, output, "a clip's rotations", {Vec4}, kAnimated, name);
					break;
				case fastgltf::AnimationPath::Weights:
					CheckUse(asset, output, "a clip's weights", {Scalar}, kAnimated, name);
					break;
			}
		}
	}
}


// A node's matrix as the translation, rotation and scale every reader takes, which glTF holds it to
// being. A mirror is a negative X scale. Not by fastgltf's decomposition, whose scale is never
// negative, so it loses a mirror, and which turns a half turn about a diagonal such as (1, -1, 0) the
// wrong way.
fastgltf::TRS Decompose(const fastgltf::math::fmat4x4 &source)
{
	const glm::dmat4 matrix{glm::make_mat4(source.data())};
	glm::dmat3 axes{matrix};
	glm::dvec3 scale{glm::length(axes[0]), glm::length(axes[1]), glm::length(axes[2])};
	if (glm::determinant(axes) < 0.0)
		scale.x = -scale.x;

	// shortcut: a matrix flattened to no size along an axis loses its rotation, until content has one.
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	if (scale.x != 0.0 && scale.y != 0.0 && scale.z != 0.0)
	{
		for (glm::length_t axis = 0; axis < 3; ++axis)
			axes[axis] /= scale[axis];
		rotation = glm::quat{glm::normalize(glm::quat_cast(axes))};
	}
	const glm::vec3 translation{matrix[3]};
	const glm::vec3 size{scale};
	return {
	    {translation.x, translation.y, translation.z},
	    fastgltf::math::nquat{rotation.x, rotation.y, rotation.z, rotation.w},
	    {size.x, size.y, size.z}};
}


// A node's level and the name of its group: "_lod<N>" in its name, N in decimal, at its end or before
// an
// "_", the first such mark if there are several. A level too large for 32 bits is no level.
struct LevelName
{
	std::string group;
	std::uint32_t level{};
};


std::optional<LevelName> ParseLevelName(std::string_view name)
{
	for (std::size_t mark = name.find(kLevelNodeMark); mark != std::string_view::npos;
	     mark = name.find(kLevelNodeMark, mark + 1))
	{
		const std::size_t first = mark + kLevelNodeMark.size();
		std::size_t end = first;
		while (end < name.size() && std::isdigit(static_cast<unsigned char>(name[end])) != 0)
			++end;
		if (end == first || (end != name.size() && name[end] != '_'))
			continue;
		const std::optional<std::uint32_t> level =
		    Core::ParseNumber<std::uint32_t>(name.substr(first, end - first));
		if (!level)
			continue;
		return LevelName{std::string{name.substr(0, mark)} + std::string{name.substr(end)}, *level};
	}
	return std::nullopt;
}


bool SameLocalTransform(const fastgltf::Node &a, const fastgltf::Node &b)
{
	const auto left = fastgltf::getLocalTransformMatrix(a);
	const auto right = fastgltf::getLocalTransformMatrix(b);
	for (std::size_t element = 0; element < 16; ++element)
		if (!(std::abs(left.data()[element] - right.data()[element]) <= kLevelTransformTolerance))
			return false;
	return true;
}


// A cooked file's groups as its extras give them, held to what a reader can rely on, and to the
// groups its node names make.
void CheckLevelGroups(
    const std::vector<NodeLevelGroup> &groups, const std::vector<NodeLevelGroup> &found,
    const fastgltf::Asset &asset, const std::vector<std::vector<MeshLevel>> &levels,
    const std::string &name)
{
	std::set<std::uint32_t> grouped;
	for (const NodeLevelGroup &group : groups)
	{
		const auto refuse = [&](std::string_view what)
		{
			return std::runtime_error(
			    std::format("glTF model's level group {} {}: {}", group.name, what, name));
		};
		if (group.nodes.size() < 2)
			throw refuse("has fewer than two nodes");
		if (group.errors.size() != group.nodes.size())
			throw refuse("has a different number of errors and nodes");
		for (const std::uint32_t node : group.nodes)
		{
			if (node >= asset.nodes.size())
				throw refuse("names a node the file lacks");
			if (!asset.nodes[node].meshIndex || levels[*asset.nodes[node].meshIndex].size() != 1)
				throw refuse("has a node that draws no mesh, or one of more than one level");
			if (!grouped.insert(node).second)
				throw refuse("names a node that another group, or it, names too");
		}
	}
	const auto same = [](const NodeLevelGroup &a, const NodeLevelGroup &b)
	{ return a.name == b.name && a.nodes == b.nodes; };
	if (!std::ranges::equal(groups, found, same))
		throw std::runtime_error(
		    std::format("glTF model's level groups are not the groups its node names make: {}", name));
}
} // namespace


std::vector<bool> SceneNodes(const fastgltf::Asset &asset)
{
	if (asset.scenes.empty())
		return std::vector<bool>(asset.nodes.size(), true);
	const auto &roots = asset.scenes[asset.defaultScene.value_or(0)].nodeIndices;
	std::vector<bool> drawn(asset.nodes.size(), false);
	std::vector<std::size_t> pending{roots.begin(), roots.end()};
	while (!pending.empty())
	{
		const std::size_t node = pending.back();
		pending.pop_back();

		// Met once however often it is named, so a cycle ends.
		if (node >= drawn.size() || drawn[node])
			continue;
		drawn[node] = true;
		const auto &children = asset.nodes[node].children;
		pending.insert(pending.end(), children.begin(), children.end());
	}
	return drawn;
}


std::vector<NodeLevelGroup> FindLevelGroups(const fastgltf::Asset &asset, std::string_view name)
{
	constexpr std::size_t kRoot = std::numeric_limits<std::size_t>::max();
	std::vector<std::size_t> parents(asset.nodes.size(), kRoot);
	for (std::size_t node = 0; node < asset.nodes.size(); ++node)
		for (const std::size_t child : asset.nodes[node].children)
			parents.at(child) = node;

	// How many nodes of the scene draw each mesh; a collision- node draws none.
	const std::vector<bool> inScene = SceneNodes(asset);
	const auto draws = [&](std::size_t index)
	{
		const fastgltf::Node &node = asset.nodes[index];
		return inScene[index] && node.meshIndex &&
		       !std::string_view{node.name}.starts_with(kCollisionNodePrefix);
	};
	std::vector<std::size_t> drawn(asset.meshes.size(), 0);
	for (std::size_t index = 0; index < asset.nodes.size(); ++index)
		if (draws(index))
			++drawn.at(*asset.nodes[index].meshIndex);

	using Member = std::pair<std::uint32_t, std::uint32_t>;
	std::map<std::pair<std::size_t, std::string>, std::vector<Member>> members;
	for (std::size_t index = 0; index < asset.nodes.size(); ++index)
	{
		const fastgltf::Node &node = asset.nodes[index];
		if (!draws(index))
			continue;
		if (auto level = ParseLevelName(node.name))
			members[{parents[index], std::move(level->group)}].emplace_back(
			    level->level, static_cast<std::uint32_t>(index));
	}

	std::vector<NodeLevelGroup> groups;
	for (auto &[key, levels] : members)
	{
		if (levels.size() < 2)
			continue;
		const auto &group = key.second;
		std::ranges::sort(levels);
		for (std::size_t level = 0; level < levels.size(); ++level)
			if (levels[level].first != level)
				throw std::runtime_error(
				    std::format(
				        "glTF model's level group {} does not have each of the levels 0 to {} once: {}",
				        group, levels.size() - 1, name));
		NodeLevelGroup found{group, {}, {}};
		for (const auto &[level, node] : levels)
		{
			if (!SameLocalTransform(asset.nodes[node], asset.nodes[levels.front().second]))
				throw std::runtime_error(
				    std::format(
				        "glTF model's level group {} has levels that differ in transform: {}", group,
				        name));
			if (drawn.at(*asset.nodes[node].meshIndex) != 1)
				throw std::runtime_error(
				    std::format(
				        "glTF model's level group {} has a level whose mesh another node draws: {}",
				        group, name));
			found.nodes.push_back(node);

			// A file not cooked is one level, exact: the finest.
			found.errors.push_back(level == 0 ? 0.0f : std::numeric_limits<float>::max());
		}
		groups.push_back(std::move(found));
	}
	std::ranges::sort(
	    groups, [](const NodeLevelGroup &a, const NodeLevelGroup &b)
	    { return std::tie(a.name, a.nodes.front()) < std::tie(b.name, b.nodes.front()); });
	return groups;
}


std::vector<std::size_t> FirstSharing(const fastgltf::Mesh &mesh)
{
	using Vertices = std::vector<std::pair<std::string_view, std::size_t>>;
	std::map<Vertices, std::size_t> first;
	std::vector<std::size_t> sharing;
	sharing.reserve(mesh.primitives.size());
	for (std::size_t index = 0; index < mesh.primitives.size(); ++index)
	{
		// The targets' attributes after the vertices', each target's after a mark; each lot by name,
		// since a file may name them in any order.
		Vertices vertices;
		const auto add = [&vertices](const auto &attributes)
		{
			const auto begin = static_cast<std::ptrdiff_t>(vertices.size());
			for (const fastgltf::Attribute &attribute : attributes)
				vertices.emplace_back(attribute.name, attribute.accessorIndex);
			std::sort(vertices.begin() + begin, vertices.end());
		};
		add(mesh.primitives[index].attributes);
		for (const auto &target : mesh.primitives[index].targets)
		{
			vertices.emplace_back(std::string_view{}, 0);
			add(target);
		}
		sharing.push_back(first.try_emplace(std::move(vertices), index).first->second);
	}
	return sharing;
}


bool IsGltf(std::string_view path)
{
	const auto dot = path.rfind('.');
	if (dot == std::string_view::npos)
		return false;
	const std::string extension = Core::ToLowerAscii(path.substr(dot));
	return extension == ".gltf" || extension == ".glb";
}


std::unique_ptr<GltfFile> GltfFile::Parse(
    std::span<const std::byte> bytes, std::string_view name, const std::filesystem::path &directory)
{
	std::string label{name};
	if (!IsGltf(name))
		throw std::runtime_error("Unsupported model format; expected .gltf or .glb: " + label);
	auto data = fastgltf::GltfDataBuffer::FromBytes(bytes.data(), bytes.size());
	if (data.error() != fastgltf::Error::None)
		throw std::runtime_error("Failed to read glTF model: " + label);

	ParsedExtras extras;
	fastgltf::Parser parser{kGltfExtensions};
	parser.setExtrasParseCallback(&ReadExtras);
	parser.setUserPointer(&extras);
	auto parsed = parser.loadGltf(data.get(), {});
	if (parsed.error() != fastgltf::Error::None)
		throw std::runtime_error(
		    std::format(
		        "Failed to parse glTF model ({}): {}", fastgltf::getErrorMessage(parsed.error()),
		        label));
	auto &asset = parsed.get();
	for (fastgltf::Node &node : asset.nodes)
		if (const auto *pMatrix = std::get_if<fastgltf::math::fmat4x4>(&node.transform))
			node.transform = Decompose(*pMatrix);

	if (extras.malformed)
		throw std::runtime_error("glTF model's cook extras are malformed: " + label);
	if (extras.malformedPoseDrivers)
		throw std::runtime_error(
		    std::format(
		        "glTF mesh {}'s extras give pose drivers that are not each a joint, a measure of swing "
		        "or "
		        "twist, and from 2 to {} poses, each a rotation of four numbers, x, y, z and w, of "
		        "length "
		        "1, and its shapes' weights: {}",
		        *extras.malformedPoseDrivers, kMaxDriverPoses, label));
	if (extras.malformedGarment)
		throw std::runtime_error(
		    std::format(
		        "glTF mesh {}'s extras make it a garment that {}: {}", extras.malformedGarment->first,
		        extras.malformedGarment->second, label));
	if (extras.malformedRod)
		throw std::runtime_error(
		    std::format(
		        "glTF node {}'s extras give a rod that is not how round it is, from 0 to 1, its taper, "
		        "between -1 and 1, and whether it is over: {}",
		        *extras.malformedRod, label));
	if (extras.malformedClip)
		throw std::runtime_error(
		    std::format(
		        "glTF clip {}'s extras give events that are not each a name to a time or a list of "
		        "times, in seconds, or a velocity that is not three numbers: {}",
		        *extras.malformedClip, label));
	if (extras.malformedSubsurface)
		throw std::runtime_error(
		    std::format(
		        "glTF material {}'s extras give a subsurface whose weight is not from 0 to 1, whose "
		        "radius is not three numbers, or whose radius or scale is negative, or past a float "
		        "alone or multiplied together: {}",
		        *extras.malformedSubsurface, label));

	const auto zooms = TakePointers(bytes, asset);

	// Each check before the bytes it allows a reader to take: no buffer file is read, nor any view
	// decoded, for a file whose JSON is refused.
	CheckIndices(asset, label);
	CheckMaterials(asset, label);
	CheckHierarchy(asset, label);
	CheckReads(asset, label);
	ReadBufferFiles(asset, directory, label);
	DecodeCompressedViews(asset, label);
	CheckBounds(asset, label);
	CheckUses(asset, label);

	// A .glb's binary chunk is copied into the asset, so it outlives the data buffer.
	std::unique_ptr<GltfFile> pFile{
	    new GltfFile{std::make_unique<fastgltf::Asset>(std::move(asset)), std::move(label)}};
	pFile->m_cookKey = std::move(extras.cookKey);

	pFile->m_stamp = Core::Fnv1a64(bytes);
	pFile->m_libraryMaterials.resize(pFile->m_pAsset->materials.size());
	for (auto &[material, path] : extras.materials)
	{
		if (material >= pFile->m_libraryMaterials.size())
			throw std::runtime_error(
			    "glTF model's extras name a library material for a material it lacks: " +
			    pFile->m_name);
		pFile->m_libraryMaterials[material] = std::move(path);
	}
	pFile->m_clipMarks.resize(pFile->m_pAsset->animations.size());
	for (auto &[clip, marks] : extras.clipMarks)
		pFile->m_clipMarks.at(clip) = std::move(marks);
	for (const auto &[clip, zoom] : zooms)
		pFile->m_clipMarks.at(clip).zooms.push_back(zoom);
	pFile->m_subsurfaces.resize(pFile->m_pAsset->materials.size());
	for (const auto &[material, subsurface] : extras.subsurfaces)
	{
		if (material >= pFile->m_subsurfaces.size())
			throw std::runtime_error(
			    "glTF model's extras give a subsurface for a material it lacks: " + pFile->m_name);
		pFile->m_subsurfaces[material] = subsurface;
	}
	const auto &meshes = pFile->m_pAsset->meshes;
	pFile->m_levels.resize(meshes.size());
	for (auto &[mesh, levels] : extras.levels)
	{
		if (mesh >= meshes.size())
			throw std::runtime_error("glTF model's levels name a mesh it lacks: " + pFile->m_name);
		const std::uint32_t perLevel = levels.front().primitiveCount;
		const bool even = std::ranges::all_of(
		    levels, [&](const MeshLevel &level) { return level.primitiveCount == perLevel; });
		if (!even || std::size_t{perLevel} * levels.size() != meshes[mesh].primitives.size())
			throw std::runtime_error(
			    std::format(
			        "glTF model's levels do not cover mesh {}'s primitives: {}", mesh, pFile->m_name));
		pFile->m_levels[mesh] = std::move(levels);
	}
	pFile->m_rayTracingLevels.resize(meshes.size());
	for (const auto &[mesh, level] : extras.rayTracingLevels)
		pFile->m_rayTracingLevels[mesh] = level;
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
		if (pFile->m_levels[mesh].empty())
			pFile->m_levels[mesh] = {
			    {0, static_cast<std::uint32_t>(meshes[mesh].primitives.size()), 0.0f}};

	// A file not cooked has the groups its node names make, one level of each node's mesh; a cooked
	// file has its extras', which must be those.
	std::vector<NodeLevelGroup> found = FindLevelGroups(*pFile->m_pAsset, pFile->m_name);
	for (const NodeLevelGroup &group : found)
		if (group.nodes.size() > kMaxGroupLevels)
			throw std::runtime_error(
			    std::format(
			        "glTF model's level group {} has more than {} levels: {}", group.name,
			        kMaxGroupLevels, pFile->m_name));
	if (extras.cooked)
	{
		CheckLevelGroups(extras.levelGroups, found, *pFile->m_pAsset, pFile->m_levels, pFile->m_name);
		pFile->m_levelGroups = std::move(extras.levelGroups);
	}
	else
	{
		// A file not cooked may still carry a mesh's levels in its extras: a group's member draws one.
		for (const NodeLevelGroup &group : found)
			for (const std::uint32_t node : group.nodes)
				if (const auto &mesh = pFile->m_pAsset->nodes[node].meshIndex;
				    mesh && pFile->m_levels[*mesh].size() != 1)
					throw std::runtime_error(
					    std::format(
					        "glTF model's level group {} has a node whose mesh is of more than one "
					        "level: {}",
					        group.name, pFile->m_name));
		pFile->m_levelGroups = std::move(found);
	}

	// Each mesh's target names, as its extras give them or by number.
	pFile->m_targetNames.resize(meshes.size());
	for (auto &[mesh, names] : extras.targetNames)
		if (mesh < meshes.size())
			pFile->m_targetNames[mesh] = std::move(names);
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		const std::size_t targets =
		    meshes[mesh].primitives.empty() ? 0 : meshes[mesh].primitives[0].targets.size();
		std::vector<std::string> &names = pFile->m_targetNames[mesh];
		if (names.empty() && targets != 0)
		{
			Core::Log(
			    Core::Severity::Warning, kGeometry,
			    "{}: mesh {}'s {} morph targets have no names in its extras, so they are named by "
			    "number",
			    pFile->m_name, mesh, targets);
			for (std::size_t target = 0; target < targets; ++target)
				names.push_back(std::to_string(target));
		}
		if (names.size() != targets)
			throw std::runtime_error(
			    std::format(
			        "glTF model's extras name {} morph targets for mesh {}, which has {}: {}",
			        names.size(), mesh, targets, pFile->m_name));
	}
	pFile->m_wrinkleRegions.resize(meshes.size());
	for (auto &[mesh, regions] : extras.wrinkleRegions)
		if (mesh < meshes.size())
			pFile->m_wrinkleRegions[mesh] = std::move(regions);
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
		CheckWrinkleRegions(
		    pFile->m_wrinkleRegions[mesh], pFile->m_targetNames[mesh], mesh, pFile->m_name);
	pFile->m_poseDrivers.resize(meshes.size());
	for (auto &[mesh, drivers] : extras.poseDrivers)
		if (mesh < meshes.size())
			pFile->m_poseDrivers[mesh] = std::move(drivers);
	ResolvePoseDrivers(*pFile->m_pAsset, pFile->m_targetNames, pFile->m_name, pFile->m_poseDrivers);
	pFile->m_garments.resize(meshes.size());
	for (const auto &[mesh, mark] : extras.garments)
		if (mesh < meshes.size() && mark.follows.empty())
			pFile->m_garments[mesh] = ReadGarment(
			    *pFile->m_pAsset, mesh, pFile->m_levels[mesh].front().primitiveCount, mark,
			    pFile->m_name);
	pFile->m_rods = std::move(extras.rods);
	pFile->m_follows.resize(meshes.size());
	for (const auto &[mesh, mark] : extras.garments)
		if (mesh < meshes.size() && !mark.follows.empty())
			pFile->m_follows[mesh] =
			    FindFollowed(*pFile->m_pAsset, pFile->m_garments, mesh, mark.follows, pFile->m_name);

	// The cook names every set a mesh has; a file that was not cooked has its first of each kind by
	// its default role, the rest by none, and no more than a reader takes.
	pFile->m_sets.resize(meshes.size());
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		MeshSets &sets = pFile->m_sets[mesh];
		sets.texCoords.resize(std::min(SetCount(meshes[mesh], "TEXCOORD_"), kMaxVertexSets));
		sets.colors.resize(std::min(SetCount(meshes[mesh], "COLOR_"), kMaxVertexSets));
		if (!sets.texCoords.empty())
			sets.texCoords.front().role = kDefaultTexCoordRole;
		if (!sets.colors.empty())
			sets.colors.front() = kDefaultColorRole;
	}
	for (auto &[mesh, sets] : extras.sets)
	{
		// The levels' own check has held the mesh to the file's.
		MeshSets &named = pFile->m_sets[mesh];
		const auto check = [&](std::size_t count, std::size_t has, std::string_view kind)
		{
			if (count != has)
				throw std::runtime_error(
				    std::format(
				        "glTF model's extras name {} {} sets for mesh {}, which has {}: {}", count,
				        kind, mesh, has, pFile->m_name));
		};
		if (sets.texCoords)
		{
			check(sets.texCoords->size(), SetCount(meshes[mesh], "TEXCOORD_"), "texture coordinate");
			named.texCoords = std::move(*sets.texCoords);
		}
		if (sets.colors)
		{
			check(sets.colors->size(), SetCount(meshes[mesh], "COLOR_"), "colour");
			named.colors = std::move(*sets.colors);
		}
	}
	return pFile;
}


std::size_t SetCount(const fastgltf::Mesh &mesh, std::string_view prefix)
{
	for (std::size_t count = 0;; ++count)
	{
		const std::string name = std::format("{}{}", prefix, count);
		if (std::ranges::none_of(
		        mesh.primitives, [&](const fastgltf::Primitive &primitive)
		        { return primitive.findAttribute(name) != primitive.attributes.end(); }))
			return count;
	}
}


GltfFile::GltfFile(std::unique_ptr<fastgltf::Asset> pAsset, std::string name)
    : m_pAsset{std::move(pAsset)}, m_name{std::move(name)}
{
}


GltfFile::~GltfFile() = default;


std::optional<GarmentMark> GltfFile::GarmentMarkOf(std::size_t mesh) const
{
	if (const Garment *pGarment = GarmentOf(mesh))
		return pGarment->mark;
	const std::optional<std::size_t> followed = Follows(mesh);
	if (!followed)
		return std::nullopt;
	GarmentMark mark;
	mark.follows = m_pAsset->meshes[*followed].name;
	return mark;
}
} // namespace Jettison::Geometry
