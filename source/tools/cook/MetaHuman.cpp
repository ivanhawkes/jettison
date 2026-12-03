#include "MetaHuman.h"

#include <dna/BinaryStreamReader.h>
#include <dna/BinaryStreamWriter.h>
#include <dna/Reader.h>
#include <fastgltf/core.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>

#include <jettison/animation/ControlRig.h>
#include <jettison/core/Log.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/geometry/MaterialValues.h>

namespace Jettison::Cook
{
namespace
{
namespace fs = std::filesystem;

constexpr Core::Category kCook{"cook"};

// The influences the cooked vertex holds (JOINTS_0 and JOINTS_1), four a set.
constexpr std::size_t kMaxInfluences = 8;

constexpr std::size_t kInfluencesPerSet = 4;

constexpr float kMetresPerCentimetre = 0.01f;

// What ends a DNA mesh's name after the name its source binds a material by: head_lod0_mesh.
constexpr std::string_view kLevelMark = "_lod";

// A joint of the DNA that a level's skin does not hold; a skin holds at most the DNA's joints, which
// its 16-bit indices number below this, so no skin's own index is this.
constexpr std::uint16_t kNotInSkin = std::numeric_limits<std::uint16_t>::max();

// A joint's attributes in a DNA's joint groups, its translation's three first.
constexpr std::size_t kDnaJointAttributes = 9;

constexpr std::size_t kTranslationAttributes = 3;

// What the engine evaluates of a DNA (Animation::ControlRig): its behaviour, its correctives' solvers
// and twists, and each joint's representations. The machine-learned behaviour is read to be refused.
const dna::DataLayer kRigLayers = dna::DataLayer::RBFBehavior | dna::DataLayer::TwistSwingBehavior |
                                  dna::DataLayer::JointBehaviorMetadata;

// What the model's cook reads of a DNA: its geometry, and the twists' and solvers' quaternion inputs,
// whose controls a clip that does not key them leaves at the identity (Builder::AddClips).
const dna::DataLayer kModelLayers =
    dna::DataLayer::Geometry | dna::DataLayer::RBFBehavior | dna::DataLayer::TwistSwingBehavior;

// The most wrong names CheckMetaHumanModel gives, so a model with no skin is refused in a line and
// not a page; the rest are counted.
constexpr std::size_t kMaxNamedProblems = 20;

// Every view starts on a word, the alignment of every component type written here.
constexpr std::size_t kWordBytes = 4;


std::runtime_error Error(const std::string &path, std::string_view what)
{
	return std::runtime_error(std::format("{}: {}", path, what));
}


std::string JsonString(std::string_view text)
{
	std::string out = "\"";
	for (const char ch : text)
	{
		if (ch == '"' || ch == '\\')
			out += '\\';
		if (static_cast<unsigned char>(ch) < ' ')
			out += std::format("\\u{:04x}", static_cast<unsigned>(ch));
		else
			out += ch;
	}
	return out + "\"";
}


bool Finite(const glm::vec3 &value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}


// A track's value at time seconds: held before its first key and after its last, linear between.
float Sample(const MetaHumanTrack &track, float time)
{
	const auto after = std::ranges::upper_bound(track.times, time);
	if (after == track.times.begin())
		return track.values.front();
	if (after == track.times.end())
		return track.values.back();
	const auto key = static_cast<std::size_t>(after - track.times.begin());
	const float span = track.times[key] - track.times[key - 1];
	return glm::mix(track.values[key - 1], track.values[key], (time - track.times[key - 1]) / span);
}


// A source's clips (MetaHumanSource::clips), checked as ReadMetaHumanSource says.
std::vector<MetaHumanClip> ReadClips(const YAML::Node &node, const std::string &path)
{
	const auto refuse = [&](std::string_view what)
	{ return Error(path, std::format("its clips {}", what)); };
	if (!node.IsSequence())
		throw refuse("are not a list");
	const auto numbers = [&](const YAML::Node &list, const std::string &where)
	{
		std::vector<float> values;
		if (!list.IsSequence())
			throw refuse(std::format("have {}, which is not a list of numbers", where));
		for (const YAML::Node &value : list)
		{
			try
			{
				values.push_back(value.as<float>());
			}
			catch (const YAML::Exception &)
			{
				throw refuse(std::format("have {}, which is not a list of numbers", where));
			}
			if (!std::isfinite(values.back()))
				throw refuse(std::format("have {}, which holds a number that is not finite", where));
		}
		return values;
	};
	std::vector<MetaHumanClip> clips;
	for (const YAML::Node &entry : node)
	{
		if (!entry.IsMap() || entry.size() != 2 || !entry["name"].IsScalar() ||
		    !entry["tracks"].IsSequence())
			throw refuse("are not each a name and a list of tracks");
		MetaHumanClip &clip = clips.emplace_back();
		clip.name = entry["name"].as<std::string>();
		if (clip.name.empty() || std::ranges::count(clips, clip.name, &MetaHumanClip::name) > 1)
			throw refuse(std::format("name '{}' twice, or a clip with no name", clip.name));
		for (const YAML::Node &item : entry["tracks"])
		{
			if (!item.IsMap() || item.size() != 3 || !item["control"].IsScalar())
				throw refuse(
				    std::format(
				        "have a track in {} that is not a control, its times and its values",
				        clip.name));
			MetaHumanTrack &track = clip.tracks.emplace_back();
			track.control = item["control"].as<std::string>();
			const std::string where = std::format("{}'s track of '{}'", clip.name, track.control);
			if (track.control.empty() ||
			    std::ranges::count(clip.tracks, track.control, &MetaHumanTrack::control) > 1)
				throw refuse(
				    std::format("key '{}' twice in {}, or no control", track.control, clip.name));
			track.times = numbers(item["times"], where + "'s times");
			track.values = numbers(item["values"], where + "'s values");
			if (track.times.empty() || track.values.size() != track.times.size() ||
			    track.times.front() < 0.0f ||
			    std::ranges::adjacent_find(track.times, std::greater_equal{}) != track.times.end())
				throw refuse(
				    std::format(
				        "have {}, whose times are not a value each, not negative and rising", where));
		}

		// A clip keys no time without a track, so one with none has no length to cook.
		if (clip.tracks.empty())
			throw refuse(std::format("have {}, which keys no control", clip.name));
	}
	return clips;
}


// The DNA, read to the layer given in glTF's axes and rotation order, closed with it.
class Dna
{
  public:
	Dna(const fs::path &file, std::string name, dna::DataLayer layer) : m_name{std::move(name)}
	{
		// The library asserts, rather than refuse, on a file it cannot open (OpenRigLogic 5.8, its
		// status registry, found 2026-12-02), so one it cannot is refused first.
		std::error_code error;
		if (!fs::is_regular_file(file, error) || !std::ifstream{file, std::ios::binary})
			throw std::runtime_error(
			    std::format("{} does not read: it is not a file it can open", m_name));
		m_pStream = dna::makeScoped<dna::FileStream>(
		    file.string().c_str(), dna::FileStream::AccessMode::Read,
		    dna::FileStream::OpenMode::Binary);
		dna::Configuration config;
		config.layer = layer;
		config.coordinateSystemTransformPolicy = dna::CoordinateSystemTransformPolicy::Transform;
		config.coordinateSystem = {dna::Direction::left, dna::Direction::up, dna::Direction::front};
		config.rotationSequence = dna::RotationSequence::xyz;
		config.faceWindingOrder = dna::FaceWindingOrder::ccw;
		m_pReader = dna::makeScoped<dna::BinaryStreamReader>(m_pStream.get(), config);
		m_pReader->read();
		if (!dna::Status::isOk())
			throw std::runtime_error(
			    std::format("{} does not read: {}", m_name, dna::Status::get().message));
	}


	const dna::Reader &operator*() const
	{
		return *m_pReader;
	}


	const dna::Reader *operator->() const
	{
		return m_pReader.get();
	}


	const std::string &Name() const
	{
		return m_name;
	}


	const dna::BinaryStreamReader &Binary() const
	{
		return *m_pReader;
	}

  private:
	std::string m_name;
	pma::ScopedPtr<dna::FileStream> m_pStream;
	pma::ScopedPtr<dna::BinaryStreamReader> m_pReader;
};


std::string_view Text(dna::StringView text)
{
	return {text.c_str(), text.size()};
}


struct Joint
{
	std::string name;
	std::optional<std::size_t> parent;
	glm::vec3 translation{0.0f};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
};


// What a DNA's joints are in the model: each one's node, and where its own neutral pose puts it.
struct DnaJoints
{
	std::vector<std::size_t> nodes;
	std::vector<glm::mat4> inverseBinds;
};


class Builder
{
  public:
	explicit Builder(std::string path) : m_path{std::move(path)}
	{
	}


	std::size_t AddView(std::span<const std::byte> bytes)
	{
		m_bytes.resize((m_bytes.size() + kWordBytes - 1) / kWordBytes * kWordBytes);
		fastgltf::BufferView view{};
		view.bufferIndex = 0;
		view.byteOffset = m_bytes.size();
		view.byteLength = bytes.size();
		m_bytes.insert(m_bytes.end(), bytes.begin(), bytes.end());
		m_asset.bufferViews.push_back(std::move(view));
		return m_asset.bufferViews.size() - 1;
	}


	template <typename T>
	std::size_t Add(
	    std::span<const T> values, fastgltf::AccessorType type, fastgltf::ComponentType componentType)
	{
		fastgltf::Accessor accessor{};
		accessor.bufferViewIndex = AddView(std::as_bytes(values));
		accessor.count = values.size();
		accessor.type = type;
		accessor.componentType = componentType;
		m_asset.accessors.push_back(std::move(accessor));
		return m_asset.accessors.size() - 1;
	}


	// glTF requires a position's bounds, a morph target's included.
	void Bound(std::size_t accessor, const glm::vec3 &low, const glm::vec3 &high)
	{
		auto min = fastgltf::AccessorBoundsArray::ForType<double>(3);
		auto max = fastgltf::AccessorBoundsArray::ForType<double>(3);
		for (glm::length_t axis = 0; axis < 3; ++axis)
		{
			min.data<double>()[axis] = double{low[axis]};
			max.data<double>()[axis] = double{high[axis]};
		}
		m_asset.accessors[accessor].min = std::move(min);
		m_asset.accessors[accessor].max = std::move(max);
	}


	// The joints of one DNA: those another DNA has named already are that DNA's nodes, the rest new
	// nodes under their parents'.
	DnaJoints AddJoints(const Dna &file, float scale)
	{
		const dna::Reader &reader = *file;
		const std::uint16_t count = reader.getJointCount();
		const bool degrees = reader.getRotationUnit() == dna::RotationUnit::degrees;
		DnaJoints joints;
		joints.nodes.reserve(count);
		std::vector<glm::mat4> world(count);
		std::set<std::string, std::less<>> named;
		for (std::uint16_t index = 0; index < count; ++index)
		{
			const std::string name{Text(reader.getJointName(index))};
			if (!named.insert(name).second)
				throw Error(m_path, std::format("{} names joint {} twice", file.Name(), name));
			const std::uint16_t parent = reader.getJointParentIndex(index);
			if (parent > index)
				throw Error(
				    m_path, std::format("{}: joint {}'s parent comes after it", file.Name(), name));
			const dna::Vector3 at = reader.getNeutralJointTranslation(index);
			const dna::Vector3 turn = reader.getNeutralJointRotation(index);
			const glm::vec3 translation = glm::vec3{at.x, at.y, at.z} * scale;
			glm::vec3 angles{turn.x, turn.y, turn.z};
			if (degrees)
				angles = glm::radians(angles);
			if (!Finite(translation) || !Finite(angles))
				throw Error(
				    m_path,
				    std::format("{}: joint {}'s neutral pose is not finite", file.Name(), name));

			// The DNA's xyz order turns about X first, then Y, then Z: checked on a MetaHuman, whose
			// joints so placed lie within 2 cm on average of the vertices each carries most of.
			const glm::quat rotation = glm::angleAxis(angles.z, glm::vec3{0.0f, 0.0f, 1.0f}) *
			                           glm::angleAxis(angles.y, glm::vec3{0.0f, 1.0f, 0.0f}) *
			                           glm::angleAxis(angles.x, glm::vec3{1.0f, 0.0f, 0.0f});
			const glm::mat4 local =
			    glm::translate(glm::mat4{1.0f}, translation) * glm::mat4_cast(rotation);
			world[index] = parent == index ? local : world[parent] * local;
			joints.inverseBinds.push_back(glm::inverse(world[index]));
			if (const auto found = m_jointNodes.find(name); found != m_jointNodes.end())
			{
				joints.nodes.push_back(found->second);
				continue;
			}
			const std::optional<std::size_t> parentNode =
			    parent == index ? std::nullopt : std::optional{joints.nodes[parent]};
			m_joints.push_back({name, parentNode, translation, rotation});
			m_jointNodes.emplace(name, m_joints.size() - 1);
			joints.nodes.push_back(m_joints.size() - 1);
		}
		return joints;
	}


	// Each level's meshes, finest level first, each level's skin holding the joints the DNA lists for
	// it and then those its meshes weigh that the list lacks: Betty's head lists 840 of its 870 joints
	// at the finest level, and a vertex of that level weighs only one that it does not (measured
	// 2026-12-02), so the list is what the rig drives, not what the skin holds. A mesh the DNA lists
	// for more than one level is written once, under the finest level that lists it (its name,
	// head_lod0_mesh, says which level it is), so the DNA's own lists, which give each mesh to one
	// level, decide how the nodes group (FindLevelGroups); a level that lists none has no skin.
	void AddMeshes(
	    const Dna &file, const DnaJoints &joints, float scale,
	    const std::map<std::string, std::size_t, std::less<>> &materials, std::set<std::string> &bound)
	{
		const dna::Reader &reader = *file;
		const auto refuse = [&](std::string_view what)
		{ return Error(m_path, std::format("{}: {}", file.Name(), what)); };
		std::set<std::uint16_t> written;
		for (std::uint16_t level = 0; level < reader.getLODCount(); ++level)
		{
			std::vector<std::uint16_t> meshes;
			for (const std::uint16_t mesh : reader.getMeshIndicesForLOD(level))
			{
				if (mesh >= reader.getMeshCount())
					throw refuse(std::format("level {} lists a mesh it lacks", level));
				if (written.insert(mesh).second)
					meshes.push_back(mesh);
			}
			if (meshes.empty())
				continue;

			// A vertex's influence on a joint is that joint's place in the skin.
			fastgltf::Skin skin{};
			std::vector<glm::mat4> inverseBinds;
			std::vector<std::uint16_t> skinJoints(joints.nodes.size(), kNotInSkin);
			const auto addJoint = [&](std::uint16_t joint)
			{
				skinJoints[joint] = static_cast<std::uint16_t>(skin.joints.size());
				skin.joints.push_back(joints.nodes[joint]);
				inverseBinds.push_back(joints.inverseBinds[joint]);
			};
			for (const std::uint16_t joint : reader.getJointIndicesForLOD(level))
			{
				if (joint >= joints.nodes.size() || skinJoints[joint] != kNotInSkin)
					throw refuse(
					    std::format("level {} lists a joint it lacks, or lists one twice", level));
				addJoint(joint);
			}
			std::set<std::uint16_t> weighed;
			for (const std::uint16_t mesh : meshes)
				for (std::uint32_t vertex = 0; vertex < reader.getVertexPositionCount(mesh); ++vertex)
				{
					const auto weights = reader.getSkinWeightsValues(mesh, vertex);
					const auto influences = reader.getSkinWeightsJointIndices(mesh, vertex);
					for (std::size_t index = 0; index < std::min(weights.size(), influences.size());
					     ++index)
						if (weights[index] > 0.0f && influences[index] < joints.nodes.size() &&
						    skinJoints[influences[index]] == kNotInSkin)
							weighed.insert(influences[index]);
				}
			for (const std::uint16_t joint : weighed)
				addJoint(joint);
			if (!weighed.empty())
				Core::Log(
				    Core::Severity::Info, kCook,
				    "{}: {}: level {}'s meshes weigh {} joints its list lacks, added to its skin",
				    m_path, file.Name(), level, weighed.size());
			if (inverseBinds.empty())
				throw refuse(std::format("level {} lists meshes and no joints", level));
			skin.inverseBindMatrices = Add<glm::mat4>(
			    inverseBinds, fastgltf::AccessorType::Mat4, fastgltf::ComponentType::Float);
			m_asset.skins.push_back(std::move(skin));
			for (const std::uint16_t mesh : meshes)
				AddMesh(file, mesh, m_asset.skins.size() - 1, skinJoints, scale, materials, bound);
		}
	}


	void AddMaterial(const std::string &name)
	{
		fastgltf::Material material{};
		material.name = name;
		material.pbrData.metallicFactor = Geometry::kDefaultMetallic;
		material.pbrData.roughnessFactor = Geometry::kDefaultRoughness;
		m_asset.materials.push_back(std::move(material));
	}


	std::size_t MeshCount() const
	{
		return m_asset.meshes.size();
	}


	// Each mesh's wrinkle regions, by its name less its level, as its source names them; returns the
	// names that named a mesh.
	std::set<std::string> SetWrinkleRegions(
	    const std::map<std::string, std::vector<std::string>, std::less<>> &regions)
	{
		std::set<std::string> bound;
		m_wrinkleRegions.resize(m_asset.meshes.size());
		for (std::size_t mesh = 0; mesh < m_asset.meshes.size(); ++mesh)
		{
			const std::string_view name{m_asset.meshes[mesh].name};
			const std::string key{name.substr(0, name.find(kLevelMark))};
			if (const auto found = regions.find(key); found != regions.end())
			{
				m_wrinkleRegions[mesh] = found->second;
				bound.insert(key);
			}
		}
		return bound;
	}


	// The controls the clips key as channels on the mesh, ctrl.<control>, targets with no view after
	// its shapes, in name order, and each clip as a weights channel on its node, which is the mesh's
	// own index as the mesh nodes come first (MetaHumanGlb).
	void AddClips(
	    std::size_t mesh, const std::vector<MetaHumanClip> &clips,
	    const std::set<std::string, std::less<>> &quaternionWs)
	{
		std::set<std::string, std::less<>> controls;
		for (const MetaHumanClip &clip : clips)
			for (const MetaHumanTrack &track : clip.tracks)
				controls.insert(track.control);
		if (controls.empty())
			return;
		fastgltf::Primitive &primitive = m_asset.meshes[mesh].primitives.front();
		const std::size_t vertices =
		    m_asset.accessors[primitive.findAttribute("POSITION")->accessorIndex].count;
		std::vector<std::string> &names = m_targetNames[mesh];
		const std::size_t shapes = names.size();
		for (const std::string &control : controls)
		{
			fastgltf::Accessor accessor{};
			accessor.count = vertices;
			accessor.type = fastgltf::AccessorType::Vec3;
			accessor.componentType = fastgltf::ComponentType::Float;
			m_asset.accessors.push_back(std::move(accessor));
			Bound(m_asset.accessors.size() - 1, glm::vec3{0.0f}, glm::vec3{0.0f});
			primitive.targets.push_back({{"POSITION", m_asset.accessors.size() - 1}});
			names.push_back(std::string{Geometry::kControlShapePrefix} + control);
		}

		// What a clip that does not key a control holds it at: where the rig starts it, 1 for a
		// quaternion's w and 0 for the rest (Animation::ControlRigState::ResetControls), as the
		// playback drives every control a clip's channel covers.
		std::vector<float> rest(names.size(), 0.0f);
		for (const std::string &control : controls)
			if (quaternionWs.contains(control))
				rest
				    [shapes + static_cast<std::size_t>(
				                  std::distance(controls.begin(), controls.find(control)))] = 1.0f;
		for (const MetaHumanClip &clip : clips)
		{
			std::vector<float> times;
			for (const MetaHumanTrack &track : clip.tracks)
				times.insert(times.end(), track.times.begin(), track.times.end());
			std::ranges::sort(times);
			const auto [first, last] = std::ranges::unique(times);
			times.erase(first, last);
			std::vector<float> weights;
			weights.reserve(times.size() * names.size());
			for (std::size_t key = 0; key < times.size(); ++key)
				weights.insert(weights.end(), rest.begin(), rest.end());
			for (const MetaHumanTrack &track : clip.tracks)
			{
				const auto target = shapes + static_cast<std::size_t>(std::distance(
				                                 controls.begin(), controls.find(track.control)));
				for (std::size_t key = 0; key < times.size(); ++key)
					weights[(key * names.size()) + target] = Sample(track, times[key]);
			}

			// glTF requires an animation's input's bounds.
			const std::size_t input =
			    Add(std::span<const float>{times}, fastgltf::AccessorType::Scalar,
			        fastgltf::ComponentType::Float);
			auto min = fastgltf::AccessorBoundsArray::ForType<double>(1);
			auto max = fastgltf::AccessorBoundsArray::ForType<double>(1);
			min.data<double>()[0] = double{times.front()};
			max.data<double>()[0] = double{times.back()};
			m_asset.accessors[input].min = std::move(min);
			m_asset.accessors[input].max = std::move(max);
			const std::size_t output =
			    Add(std::span<const float>{weights}, fastgltf::AccessorType::Scalar,
			        fastgltf::ComponentType::Float);
			fastgltf::Animation animation{};
			animation.name = clip.name;
			animation.samplers.push_back({input, output, fastgltf::AnimationInterpolation::Linear});
			animation.channels.push_back({0, mesh, fastgltf::AnimationPath::Weights});
			m_asset.animations.push_back(std::move(animation));
		}
	}


	std::vector<std::byte> Export(const std::string &name)
	{
		const std::size_t meshNodes = m_asset.nodes.size();
		std::vector<std::size_t> rootChildren;
		for (const Joint &joint : m_joints)
		{
			fastgltf::Node node{};
			node.name = joint.name;
			fastgltf::TRS transform{};
			transform.translation = {joint.translation.x, joint.translation.y, joint.translation.z};
			transform.rotation = fastgltf::math::fquat{
			    joint.rotation.x, joint.rotation.y, joint.rotation.z, joint.rotation.w};
			node.transform = transform;
			m_asset.nodes.push_back(std::move(node));
		}

		// The mesh nodes were added first; the joints follow them.
		for (fastgltf::Skin &skin : m_asset.skins)
			for (std::size_t &joint : skin.joints)
				joint += meshNodes;
		for (std::size_t index = 0; index < m_joints.size(); ++index)
		{
			if (const auto parent = m_joints[index].parent)
				m_asset.nodes[meshNodes + *parent].children.push_back(meshNodes + index);
			else
				rootChildren.push_back(meshNodes + index);
		}
		for (std::size_t index = 0; index < meshNodes; ++index)
			rootChildren.push_back(index);
		fastgltf::Node root{};
		root.name = name;
		root.children = std::move(rootChildren);
		m_asset.nodes.push_back(std::move(root));

		fastgltf::Buffer buffer{};
		buffer.byteLength = m_bytes.size();
		buffer.data = fastgltf::sources::Vector{std::move(m_bytes)};
		m_asset.buffers.push_back(std::move(buffer));
		m_asset.scenes.push_back({{m_asset.nodes.size() - 1}, name});
		m_asset.defaultScene = 0;

		// Each mesh's targets' names in its extras, and its wrinkle regions, with no drivers: its rigs'
		// animated maps weigh them by name.
		m_wrinkleRegions.resize(m_targetNames.size());
		for (std::size_t mesh = 0; mesh < m_targetNames.size(); ++mesh)
		{
			std::string &extras = m_meshExtras.emplace_back();
			for (const std::string &target : m_targetNames[mesh])
				extras +=
				    std::format("{}{}", extras.empty() ? "\"targetNames\":[" : ",", JsonString(target));
			if (!extras.empty())
				extras += "]";
			const std::vector<std::string> &regions = m_wrinkleRegions[mesh];
			if (!regions.empty())
			{
				extras += std::format("{}\"wrinkleRegions\":[", extras.empty() ? "" : ",");
				for (std::size_t region = 0; region < regions.size(); ++region)
					extras += std::format(
					    "{}{{\"name\":{},\"drivers\":{{}}}}", region == 0 ? "" : ",",
					    JsonString(regions[region]));
				extras += "]";
			}
			if (!extras.empty())
				extras = std::format("{{{}}}", extras);
		}

		fastgltf::Exporter exporter;
		exporter.setUserPointer(&m_meshExtras);
		exporter.setExtrasWriteCallback(
		    [](std::size_t index, fastgltf::Category category,
		       void *pUser) -> std::optional<std::string>
		    {
			    if (category != fastgltf::Category::Meshes)
				    return std::nullopt;
			    const std::string &extras =
			        (*static_cast<const std::vector<std::string> *>(pUser))[index];
			    return extras.empty() ? std::nullopt : std::optional{extras};
		    });
		auto written = exporter.writeGltfBinary(m_asset);
		if (written.error() != fastgltf::Error::None)
			throw Error(
			    m_path,
			    std::format(
			        "fastgltf could not write it ({})", fastgltf::getErrorMessage(written.error())));
		return std::move(written.get().output);
	}

  private:
	void AddMesh(
	    const Dna &file, std::uint16_t mesh, std::size_t skin,
	    const std::vector<std::uint16_t> &skinJoints, float scale,
	    const std::map<std::string, std::size_t, std::less<>> &materials, std::set<std::string> &bound)
	{
		const dna::Reader &reader = *file;
		const std::string name{Text(reader.getMeshName(mesh))};
		const std::string where = std::format("{} mesh {}", file.Name(), name);
		const auto refuse = [&](std::string_view what)
		{ return Error(m_path, std::format("{}: {}", where, what)); };

		const auto xs = reader.getVertexPositionXs(mesh);
		const auto ys = reader.getVertexPositionYs(mesh);
		const auto zs = reader.getVertexPositionZs(mesh);
		const auto us = reader.getVertexTextureCoordinateUs(mesh);
		const auto vs = reader.getVertexTextureCoordinateVs(mesh);
		const auto nxs = reader.getVertexNormalXs(mesh);
		const auto nys = reader.getVertexNormalYs(mesh);
		const auto nzs = reader.getVertexNormalZs(mesh);
		const auto positionOf = reader.getVertexLayoutPositionIndices(mesh);
		const auto texCoordOf = reader.getVertexLayoutTextureCoordinateIndices(mesh);
		const auto normalOf = reader.getVertexLayoutNormalIndices(mesh);
		if (ys.size() != xs.size() || zs.size() != xs.size() || vs.size() != us.size() ||
		    nys.size() != nxs.size() || nzs.size() != nxs.size() ||
		    texCoordOf.size() != positionOf.size() || normalOf.size() != positionOf.size())
			throw refuse("its arrays of one attribute differ in length");
		const std::size_t positionCount = xs.size();
		const std::size_t vertexCount = positionOf.size();

		std::vector<glm::vec3> positions(vertexCount);
		std::vector<glm::vec3> normals(vertexCount);
		std::vector<glm::vec2> texCoords(vertexCount);
		glm::vec3 low{std::numeric_limits<float>::max()};
		glm::vec3 high{std::numeric_limits<float>::lowest()};
		for (std::size_t vertex = 0; vertex < vertexCount; ++vertex)
		{
			const std::uint32_t position = positionOf[vertex];
			const std::uint32_t texCoord = texCoordOf[vertex];
			const std::uint32_t normal = normalOf[vertex];
			if (position >= positionCount || texCoord >= us.size() || normal >= nxs.size())
				throw refuse(std::format("layout {} names an attribute it lacks", vertex));
			positions[vertex] = glm::vec3{xs[position], ys[position], zs[position]} * scale;
			const glm::vec3 direction{nxs[normal], nys[normal], nzs[normal]};
			const float length = glm::length(direction);
			if (!Finite(positions[vertex]) || !std::isfinite(length) || !(length > 0.0f))
				throw refuse(std::format("layout {}'s position or normal is not usable", vertex));
			normals[vertex] = direction / length;

			// shortcut: V flipped as Maya's bottom-left origin becomes glTF's top-left, unchecked
			// against MetaHuman's own textures until they are exported; check it when they are.
			texCoords[vertex] = {us[texCoord], 1.0f - vs[texCoord]};
			if (!std::isfinite(texCoords[vertex].x) || !std::isfinite(texCoords[vertex].y))
				throw refuse(std::format("layout {}'s texture coordinate is not finite", vertex));
			low = glm::min(low, positions[vertex]);
			high = glm::max(high, positions[vertex]);
		}

		std::vector<std::uint32_t> indices;
		const std::uint32_t faceCount = reader.getFaceCount(mesh);
		for (std::uint32_t face = 0; face < faceCount; ++face)
		{
			const auto corners = reader.getFaceVertexLayoutIndices(mesh, face);
			if (corners.size() < 3)
				throw refuse(std::format("face {} has fewer than three corners", face));
			for (const std::uint32_t corner : corners)
				if (corner >= vertexCount)
					throw refuse(std::format("face {} names a layout it lacks", face));
			for (std::size_t corner = 2; corner < corners.size(); ++corner)
				indices.insert(indices.end(), {corners[0], corners[corner - 1], corners[corner]});
		}

		// Influences are the positions'; a layout takes its position's.
		std::vector<std::array<std::uint16_t, kMaxInfluences>> positionJoints(positionCount);
		std::vector<std::array<float, kMaxInfluences>> positionWeights(positionCount);
		const std::uint16_t jointCount = reader.getJointCount();
		std::size_t truncated = 0;
		std::size_t mostInfluences = 0;
		for (std::uint32_t position = 0; position < positionCount; ++position)
		{
			const auto weights = reader.getSkinWeightsValues(mesh, position);
			const auto joints = reader.getSkinWeightsJointIndices(mesh, position);
			if (joints.size() != weights.size())
				throw refuse(std::format("vertex {}'s weights and joints differ in number", position));
			std::vector<std::pair<float, std::uint16_t>> influences;
			for (std::size_t index = 0; index < weights.size(); ++index)
			{
				if (joints[index] >= jointCount || !std::isfinite(weights[index]))
					throw refuse(
					    std::format("vertex {} has an influence that is not usable", position));
				if (weights[index] > 0.0f)
					influences.emplace_back(weights[index], skinJoints[joints[index]]);
			}

			// Heaviest first, a tie by joint, so the same file keeps the same eight.
			std::ranges::sort(
			    influences, [](const auto &a, const auto &b)
			    { return a.first != b.first ? a.first > b.first : a.second < b.second; });
			mostInfluences = std::max(mostInfluences, influences.size());
			if (influences.size() > kMaxInfluences)
			{
				++truncated;
				influences.resize(kMaxInfluences);
			}
			float total = 0.0f;
			for (const auto &influence : influences)
				total += influence.first;
			if (!(total > 0.0f))
				throw refuse(std::format("vertex {} has no influence that weighs anything", position));
			for (std::size_t index = 0; index < influences.size(); ++index)
			{
				positionWeights[position][index] = influences[index].first / total;
				positionJoints[position][index] = influences[index].second;
			}
		}
		if (truncated > 0)
			Core::Log(
			    Core::Severity::Warning, kCook,
			    "{}: {}: {} of its {} vertices have more than {} influences, up to {}; their {} "
			    "heaviest "
			    "are kept",
			    m_path, where, truncated, positionCount, kMaxInfluences, mostInfluences,
			    kMaxInfluences);
		const bool twoSets = mostInfluences > kInfluencesPerSet;
		std::vector<std::array<std::uint16_t, kInfluencesPerSet>> joints0(vertexCount);
		std::vector<std::array<float, kInfluencesPerSet>> weights0(vertexCount);
		std::vector<std::array<std::uint16_t, kInfluencesPerSet>> joints1(twoSets ? vertexCount : 0);
		std::vector<std::array<float, kInfluencesPerSet>> weights1(twoSets ? vertexCount : 0);
		for (std::size_t vertex = 0; vertex < vertexCount; ++vertex)
		{
			const std::uint32_t position = positionOf[vertex];
			std::copy_n(positionJoints[position].begin(), kInfluencesPerSet, joints0[vertex].begin());
			std::copy_n(positionWeights[position].begin(), kInfluencesPerSet, weights0[vertex].begin());
			if (!twoSets)
				continue;
			std::copy_n(
			    positionJoints[position].begin() + kInfluencesPerSet, kInfluencesPerSet,
			    joints1[vertex].begin());
			std::copy_n(
			    positionWeights[position].begin() + kInfluencesPerSet, kInfluencesPerSet,
			    weights1[vertex].begin());
		}

		fastgltf::Primitive primitive{};
		const std::size_t positionAccessor =
		    Add<glm::vec3>(positions, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float);
		Bound(positionAccessor, low, high);
		primitive.attributes.push_back({"POSITION", positionAccessor});
		primitive.attributes.push_back(
		    {"NORMAL",
		     Add<glm::vec3>(normals, fastgltf::AccessorType::Vec3, fastgltf::ComponentType::Float)});
		primitive.attributes.push_back(
		    {"TEXCOORD_0",
		     Add<glm::vec2>(texCoords, fastgltf::AccessorType::Vec2, fastgltf::ComponentType::Float)});
		const auto addInfluences =
		    [&](std::string_view set, const auto &setJoints, const auto &setWeights)
		{
			primitive.attributes.push_back(
			    {std::format("JOINTS_{}", set),
			     Add<std::array<std::uint16_t, kInfluencesPerSet>>(
			         setJoints, fastgltf::AccessorType::Vec4, fastgltf::ComponentType::UnsignedShort)});
			primitive.attributes.push_back(
			    {std::format("WEIGHTS_{}", set),
			     Add<std::array<float, kInfluencesPerSet>>(
			         setWeights, fastgltf::AccessorType::Vec4, fastgltf::ComponentType::Float)});
		};
		addInfluences("0", joints0, weights0);
		if (twoSets)
			addInfluences("1", joints1, weights1);
		primitive.indicesAccessor = Add<std::uint32_t>(
		    indices, fastgltf::AccessorType::Scalar, fastgltf::ComponentType::UnsignedInt);
		const std::string key = name.substr(0, name.find(kLevelMark));
		if (const auto found = materials.find(key); found != materials.end())
		{
			primitive.materialIndex = found->second;
			bound.insert(key);
		}

		std::vector<std::string> targetNames;
		AddTargets(file, mesh, scale, positionOf, primitive, targetNames, refuse);

		fastgltf::Mesh gltfMesh{};
		gltfMesh.name = name;
		gltfMesh.primitives.push_back(std::move(primitive));
		m_asset.meshes.push_back(std::move(gltfMesh));
		m_targetNames.push_back(std::move(targetNames));

		fastgltf::Node node{};
		node.name = name;
		node.meshIndex = m_asset.meshes.size() - 1;
		node.skinIndex = skin;
		m_asset.nodes.push_back(std::move(node));
	}


	// Each blend shape as a sparse target over the layouts, a position's delta moving every layout on
	// it, and the targets' names.
	template <typename Refuse>
	void AddTargets(
	    const Dna &file, std::uint16_t mesh, float scale, dna::ConstArrayView<std::uint32_t> positionOf,
	    fastgltf::Primitive &primitive, std::vector<std::string> &names, const Refuse &refuse)
	{
		const dna::Reader &reader = *file;
		const std::uint16_t targetCount = reader.getBlendShapeTargetCount(mesh);
		if (targetCount == 0)
			return;
		const std::size_t positionCount = reader.getVertexPositionCount(mesh);

		// The layouts on each position, in layout order.
		std::vector<std::uint32_t> firstLayout(positionCount + 1, 0);
		for (const std::uint32_t position : positionOf)
			++firstLayout[position + 1];
		for (std::size_t position = 0; position < positionCount; ++position)
			firstLayout[position + 1] += firstLayout[position];
		std::vector<std::uint32_t> layouts(positionOf.size());
		{
			std::vector<std::uint32_t> filled(firstLayout.begin(), firstLayout.end() - 1);
			for (std::uint32_t layout = 0; layout < positionOf.size(); ++layout)
				layouts[filled[positionOf[layout]]++] = layout;
		}

		const std::uint16_t channelCount = reader.getBlendShapeChannelCount();
		for (std::uint16_t target = 0; target < targetCount; ++target)
		{
			const std::uint16_t channel = reader.getBlendShapeChannelIndex(mesh, target);
			if (channel >= channelCount)
				throw refuse(std::format("blend shape {} names a channel it lacks", target));
			const std::string name{Text(reader.getBlendShapeChannelName(channel))};
			names.push_back(name);

			const auto vertices = reader.getBlendShapeTargetVertexIndices(mesh, target);
			const auto xs = reader.getBlendShapeTargetDeltaXs(mesh, target);
			const auto ys = reader.getBlendShapeTargetDeltaYs(mesh, target);
			const auto zs = reader.getBlendShapeTargetDeltaZs(mesh, target);
			if (xs.size() != vertices.size() || ys.size() != vertices.size() ||
			    zs.size() != vertices.size())
				throw refuse(std::format("blend shape {}'s arrays differ in length", name));
			std::vector<std::pair<std::uint32_t, glm::vec3>> moved;
			for (std::size_t index = 0; index < vertices.size(); ++index)
			{
				const std::uint32_t position = vertices[index];
				const glm::vec3 delta = glm::vec3{xs[index], ys[index], zs[index]} * scale;
				if (position >= positionCount || !Finite(delta))
					throw refuse(std::format("blend shape {} has a delta that is not usable", name));
				for (std::uint32_t layout = firstLayout[position]; layout < firstLayout[position + 1];
				     ++layout)
					moved.emplace_back(layouts[layout], delta);
			}
			std::ranges::sort(moved, {}, &std::pair<std::uint32_t, glm::vec3>::first);
			if (std::ranges::adjacent_find(moved, {}, &std::pair<std::uint32_t, glm::vec3>::first) !=
			    moved.end())
				throw refuse(std::format("blend shape {} names a vertex twice", name));

			// A shape that moves nothing has no view and no sparse values, as Blender writes one.
			fastgltf::Accessor accessor{};
			accessor.count = positionOf.size();
			accessor.type = fastgltf::AccessorType::Vec3;
			accessor.componentType = fastgltf::ComponentType::Float;
			glm::vec3 low{0.0f};
			glm::vec3 high{0.0f};
			if (!moved.empty())
			{
				std::vector<std::uint32_t> at;
				std::vector<glm::vec3> values;
				at.reserve(moved.size());
				values.reserve(moved.size());
				for (const auto &[layout, delta] : moved)
				{
					at.push_back(layout);
					values.push_back(delta);
					low = glm::min(low, delta);
					high = glm::max(high, delta);
				}
				const std::size_t indicesView = AddView(std::as_bytes(std::span{at}));
				const std::size_t valuesView = AddView(std::as_bytes(std::span{values}));
				accessor.sparse = fastgltf::SparseAccessor{
				    moved.size(), indicesView, 0, valuesView, 0, fastgltf::ComponentType::UnsignedInt};
			}
			m_asset.accessors.push_back(std::move(accessor));
			Bound(m_asset.accessors.size() - 1, low, high);
			primitive.targets.push_back({{"POSITION", m_asset.accessors.size() - 1}});
		}
	}

	std::string m_path;
	fastgltf::Asset m_asset;
	std::vector<std::byte> m_bytes;
	std::vector<std::vector<std::string>> m_targetNames;
	std::vector<std::vector<std::string>> m_wrinkleRegions;
	std::vector<std::string> m_meshExtras;
	std::vector<Joint> m_joints;
	std::map<std::string, std::size_t, std::less<>> m_jointNodes;
};
} // namespace


MetaHumanSource ReadMetaHumanSource(std::string_view text, const std::string &path)
{
	YAML::Node root;
	try
	{
		root = YAML::Load(std::string{text});
	}
	catch (const YAML::Exception &error)
	{
		throw Error(path, std::format("it is not YAML ({})", error.what()));
	}
	if (!root.IsMap())
		throw Error(path, "it is not a map of body, head, model, materials, wrinkleRegions and clips");
	MetaHumanSource source;
	const auto string = [&](const YAML::Node &node, std::string_view what)
	{
		if (!node.IsScalar())
			throw Error(path, std::format("its {} is not a string", what));
		return node.as<std::string>();
	};
	for (const auto &entry : root)
	{
		const std::string key = string(entry.first, "key");
		if (key == "body")
			source.body = string(entry.second, "body");
		else if (key == "head")
			source.head = string(entry.second, "head");
		else if (key == "model")
		{
			source.model = string(entry.second, "model");
			if (source.model.empty())
				throw Error(path, "its model is empty");
		}
		else if (key == "materials")
		{
			if (!entry.second.IsMap())
				throw Error(path, "its materials are not a map of mesh names to material names");
			for (const auto &material : entry.second)
				source.materials[string(material.first, "material's mesh")] =
				    string(material.second, "material's name");
		}
		else if (key == "wrinkleRegions")
		{
			if (!entry.second.IsMap())
				throw Error(path, "its wrinkleRegions are not a map of mesh names to lists of regions");
			for (const auto &mesh : entry.second)
			{
				if (!mesh.second.IsSequence())
					throw Error(
					    path, "its wrinkleRegions are not a map of mesh names to lists of regions");
				std::vector<std::string> &regions =
				    source.wrinkleRegions[string(mesh.first, "wrinkle regions' mesh")];
				for (const auto &region : mesh.second)
					regions.push_back(string(region, "wrinkle region"));
			}
		}
		else if (key == "clips")
		{
			// A key a clip or a track lacks reads as a node yaml-cpp throws for.
			try
			{
				source.clips = ReadClips(entry.second, path);
			}
			catch (const YAML::Exception &)
			{
				throw Error(path, "its clips are not each a name and a list of tracks");
			}
		}
		else
			throw Error(
			    path,
			    std::format(
			        "it has a key {}, which is not body, head, model, materials, wrinkleRegions or "
			        "clips",
			        key));
	}
	if (source.body.empty() || source.head.empty())
		throw Error(path, "it names no body or no head");
	if (!source.model.empty() &&
	    (!source.materials.empty() || !source.wrinkleRegions.empty() || !source.clips.empty()))
		throw Error(
		    path,
		    std::format(
		        "it names a model, {}, which has its own materials, wrinkle regions and clips, so "
		        "none are named beside it",
		        source.model));
	return source;
}


std::vector<std::byte> MetaHumanGlb(
    const MetaHumanSource &source, const fs::path &directory, const std::string &path)
{
	const Dna body{directory / source.body, source.body, kModelLayers};
	const Dna head{directory / source.head, source.head, kModelLayers};

	// The quaternion inputs are checked as the engine's rig reader checks them, before the clips' w
	// controls index them, so a DNA with a short twist input is refused here, by name.
	for (const Dna *pFile : {&body, &head})
		if (const auto problem = Animation::QuaternionInputsProblem(**pFile))
			throw Error(path, std::format("{}: {}", pFile->Name(), *problem));
	Builder builder{path};

	// Materials in name order, as the cook lists the model's.
	std::map<std::string, std::size_t, std::less<>> materialIndices;
	std::set<std::string> names;
	for (const auto &[mesh, material] : source.materials)
		names.insert(material);
	for (const std::string &name : names)
	{
		materialIndices.emplace(name, materialIndices.size());
		builder.AddMaterial(name);
	}
	std::map<std::string, std::size_t, std::less<>> meshMaterials;
	for (const auto &[mesh, material] : source.materials)
		meshMaterials.emplace(mesh, materialIndices.at(material));

	std::set<std::string> bound;
	std::size_t headMesh = 0;
	for (const Dna *pFile : {&body, &head})
	{
		const float scale =
		    (*pFile)->getTranslationUnit() == dna::TranslationUnit::cm ? kMetresPerCentimetre : 1.0f;
		headMesh = builder.MeshCount();
		builder.AddMeshes(*pFile, builder.AddJoints(*pFile, scale), scale, meshMaterials, bound);
	}
	for (const auto &[mesh, material] : source.materials)
		if (!bound.contains(mesh))
			throw Error(path, std::format("it binds {} to {}, a mesh neither DNA has", material, mesh));

	// The wrinkle regions name the DNAs' animated maps, or none.
	std::set<std::string, std::less<>> maps{""};
	for (const Dna *pFile : {&body, &head})
		for (std::uint16_t map = 0; map < (*pFile)->getAnimatedMapCount(); ++map)
			maps.emplace(Text((*pFile)->getAnimatedMapName(map)));
	const std::set<std::string> regionsBound = builder.SetWrinkleRegions(source.wrinkleRegions);
	for (const auto &[mesh, regions] : source.wrinkleRegions)
	{
		if (!regionsBound.contains(mesh))
			throw Error(
			    path, std::format("it names wrinkle regions for {}, a mesh neither DNA has", mesh));
		for (const std::string &region : regions)
			if (!maps.contains(region))
				throw Error(
				    path,
				    std::format(
				        "its wrinkle region {} of {} is no animated map either DNA has", region, mesh));
	}

	// The clips' controls are the DNAs' raw controls, on the head's first mesh, its finest.
	std::set<std::string, std::less<>> controls;
	std::set<std::string, std::less<>> quaternionWs;
	for (const Dna *pFile : {&body, &head})
	{
		for (std::uint16_t control = 0; control < (*pFile)->getRawControlCount(); ++control)
			controls.emplace(Text((*pFile)->getRawControlName(control)));
		for (const std::size_t control : Animation::QuaternionWControls(**pFile))
			quaternionWs.emplace(
			    Text((*pFile)->getRawControlName(static_cast<std::uint16_t>(control))));
	}
	for (const MetaHumanClip &clip : source.clips)
		for (const MetaHumanTrack &track : clip.tracks)
			if (!controls.contains(track.control))
				throw Error(
				    path,
				    std::format(
				        "its clip {} keys {}, a control neither DNA has", clip.name, track.control));
	if (!source.clips.empty() && headMesh == builder.MeshCount())
		throw Error(path, std::format("its clips key a head with no mesh: {}", source.head));
	builder.AddClips(headMesh, source.clips, quaternionWs);
	return builder.Export(
	    fs::path{path}.filename().string().substr(
	        0, fs::path{path}.filename().string().size() - kMetaHumanExtension.size()));
}


void CheckMetaHumanModel(
    const MetaHumanSource &source, const fs::path &directory, const std::string &path,
    const Geometry::GltfFile &model)
{
	const Dna body{directory / source.body, source.body, kModelLayers};
	const Dna head{directory / source.head, source.head, kModelLayers};
	const fastgltf::Asset &asset = model.Asset();
	using Names = std::set<std::string, std::less<>>;

	// The model's mesh nodes, and the joints of its skins.
	Names modelMeshes;
	for (const fastgltf::Node &node : asset.nodes)
		if (node.meshIndex)
			modelMeshes.emplace(node.name);
	Names modelJoints;
	for (const fastgltf::Skin &skin : asset.skins)
		for (const std::size_t joint : skin.joints)
			modelJoints.emplace(asset.nodes[joint].name);

	// What the DNAs name. A level's joints are asked of the model only when it keeps a mesh the
	// level is where MetaHumanGlb writes (the first level to list it), as the model's skin of that
	// level is the one that holds them.
	Names dnaJoints;
	Names listedJoints;
	Names controls;
	Names maps;
	std::map<std::string, Names, std::less<>> channels;
	for (const Dna *pFile : {&body, &head})
	{
		const dna::Reader &reader = **pFile;
		const auto refuse = [&](std::string_view what)
		{ return Error(path, std::format("{}: {}", pFile->Name(), what)); };
		const std::uint16_t jointCount = reader.getJointCount();
		for (std::uint16_t joint = 0; joint < jointCount; ++joint)
			dnaJoints.emplace(Text(reader.getJointName(joint)));
		for (std::uint16_t control = 0; control < reader.getRawControlCount(); ++control)
			controls.emplace(Text(reader.getRawControlName(control)));
		for (std::uint16_t map = 0; map < reader.getAnimatedMapCount(); ++map)
			maps.emplace(Text(reader.getAnimatedMapName(map)));
		const std::uint16_t channelCount = reader.getBlendShapeChannelCount();
		for (std::uint16_t mesh = 0; mesh < reader.getMeshCount(); ++mesh)
		{
			Names &own = channels[std::string{Text(reader.getMeshName(mesh))}];
			for (std::uint16_t target = 0; target < reader.getBlendShapeTargetCount(mesh); ++target)
			{
				const std::uint16_t channel = reader.getBlendShapeChannelIndex(mesh, target);
				if (channel >= channelCount)
					throw refuse(
					    std::format("mesh {}'s blend shape {} names a channel it lacks", mesh, target));
				own.emplace(Text(reader.getBlendShapeChannelName(channel)));
			}
		}
		std::set<std::uint16_t> written;
		for (std::uint16_t level = 0; level < reader.getLODCount(); ++level)
		{
			bool kept = false;
			for (const std::uint16_t mesh : reader.getMeshIndicesForLOD(level))
			{
				if (mesh >= reader.getMeshCount())
					throw refuse(std::format("level {} lists a mesh it lacks", level));
				kept |=
				    written.insert(mesh).second && modelMeshes.contains(Text(reader.getMeshName(mesh)));
			}
			if (!kept)
				continue;
			for (const std::uint16_t joint : reader.getJointIndicesForLOD(level))
			{
				if (joint >= jointCount)
					throw refuse(std::format("level {} lists a joint it lacks", level));
				listedJoints.emplace(Text(reader.getJointName(joint)));
			}
		}
	}

	std::vector<std::string> problems;
	for (const std::string &joint : listedJoints)
		if (!modelJoints.contains(joint))
			problems.push_back(std::format("its skins lack joint {}, which a DNA lists", joint));
	for (const std::string &joint : modelJoints)
		if (!dnaJoints.contains(joint))
			problems.push_back(std::format("its skins have joint {}, which neither DNA names", joint));
	for (const fastgltf::Node &node : asset.nodes)
	{
		if (!node.meshIndex)
			continue;
		const std::string name{node.name};
		const auto own = channels.find(name);
		if (own == channels.end())
		{
			if (name.find(kLevelMark) != std::string::npos)
				problems.push_back(
				    std::format("it has mesh {}, named as a level of a mesh neither DNA has", name));
			continue;
		}
		const std::vector<std::string> &names = model.TargetNames(*node.meshIndex);
		const Names targets{names.begin(), names.end()};
		for (const std::string &channel : own->second)
			if (!targets.contains(channel))
				problems.push_back(
				    std::format("mesh {} lacks shape {}, a channel of its DNA's mesh", name, channel));
		for (const std::string &target : targets)
		{
			const bool wrinkle = target.starts_with(Geometry::kWrinkleShapePrefix);
			const bool control = target.starts_with(Geometry::kControlShapePrefix) &&
			                     controls.contains(target.substr(Geometry::kControlShapePrefix.size()));
			if (!own->second.contains(target) && !wrinkle && !control)
				problems.push_back(
				    std::format(
				        "mesh {} has shape {}, which is none of its DNA's channels, a control's or a "
				        "wrinkle region's",
				        name, target));
		}
		for (const Geometry::WrinkleRegion &region : model.WrinkleRegions(*node.meshIndex))
			if (!region.name.empty() && !maps.contains(region.name))
				problems.push_back(
				    std::format(
				        "mesh {} has wrinkle region {}, which is no animated map either DNA has", name,
				        region.name));
	}
	if (problems.empty())
		return;
	const std::size_t named = std::min(problems.size(), kMaxNamedProblems);
	std::string text;
	for (std::size_t problem = 0; problem < named; ++problem)
		text += std::format("{}{}", problem == 0 ? "" : "; ", problems[problem]);
	if (problems.size() > named)
		text += std::format("; and {} more", problems.size() - named);
	throw Error(path, std::format("its model {} does not match its DNA: {}", model.Name(), text));
}


std::vector<std::byte> MetaHumanRig(
    const fs::path &file, const std::string &name, const std::string &path)
{
	const auto refuse = [&](std::string_view what)
	{ return Error(path, std::format("{}: {}", name, what)); };
	const Dna source{file, name, kRigLayers | dna::DataLayer::MachineLearnedBehavior};
	const dna::Reader &reader = *source;
	if (reader.getMLControlCount() != 0 || reader.getNeuralNetworkCount() != 0)
		throw refuse("it has machine-learned behaviour, which the engine does not evaluate");

	auto pStream = pma::makeScoped<trio::MemoryStream>();
	{
		auto pWriter = pma::makeScoped<dna::BinaryStreamWriter>(pStream.get());
		pWriter->setFrom(&source.Binary(), kRigLayers);
		if (reader.getTranslationUnit() == dna::TranslationUnit::cm)
		{
			const auto xs = reader.getNeutralJointTranslationXs();
			const auto ys = reader.getNeutralJointTranslationYs();
			const auto zs = reader.getNeutralJointTranslationZs();
			if (ys.size() != xs.size() || zs.size() != xs.size() || xs.size() != reader.getJointCount())
				throw refuse("its neutral pose is not one a joint");
			std::vector<dna::Vector3> translations;
			translations.reserve(xs.size());
			for (std::size_t joint = 0; joint < xs.size(); ++joint)
				translations.push_back(
				    {xs[joint] * kMetresPerCentimetre, ys[joint] * kMetresPerCentimetre,
				     zs[joint] * kMetresPerCentimetre});
			pWriter->setNeutralJointTranslations(
			    translations.data(), static_cast<std::uint16_t>(translations.size()));

			// A group's values are a row an output, a column an input.
			for (std::uint16_t group = 0; group < reader.getJointGroupCount(); ++group)
			{
				const auto rows = reader.getJointGroupOutputIndices(group);
				const std::size_t columns = reader.getJointGroupInputIndices(group).size();
				const auto groupValues = reader.getJointGroupValues(group);
				if (groupValues.size() != rows.size() * columns)
					throw refuse(
					    std::format(
					        "joint group {}'s values are not its rows times its columns", group));
				std::vector<float> values(groupValues.begin(), groupValues.end());
				for (std::size_t row = 0; row < rows.size(); ++row)
					if (rows[row] % kDnaJointAttributes < kTranslationAttributes)
						for (std::size_t column = 0; column < columns; ++column)
							values[row * columns + column] *= kMetresPerCentimetre;
				pWriter->setJointGroupValues(
				    group, values.data(), static_cast<std::uint32_t>(values.size()));
			}
			pWriter->setTranslationUnit(dna::TranslationUnit::m);
		}
		pWriter->write();
	}
	if (!dna::Status::isOk())
		throw refuse(std::format("its rig was not written: {}", dna::Status::get().message));
	std::vector<std::byte> bytes(pStream->size());
	pStream->open();
	pStream->read(reinterpret_cast<char *>(bytes.data()), bytes.size());

	// One rule, the engine's: a rig it would refuse is refused here.
	Animation::ControlRig::Read(bytes, std::format("{}: {}", path, name));
	return bytes;
}
} // namespace Jettison::Cook
