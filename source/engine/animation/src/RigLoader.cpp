#include <jettison/animation/RigLoader.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <format>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <jettison/animation/ControlFile.h>
#include <jettison/geometry/GltfFile.h>
#include <jettison/resource/ResourceManager.h>

namespace Jettison::Animation
{
namespace
{
// The most joints a rig's mesh nodes take from their skins together. Each takes its skin's whole list,
// so a small file naming one skin from many nodes would make a product of the two; 65,536 is 256
// meshes of a 256-joint skin.
constexpr std::size_t kMaxRigJoints = 65'536;


glm::vec3 ToGlm(const fastgltf::math::nvec3 &value)
{
	return {value[0], value[1], value[2]};
}


glm::quat ToGlm(const fastgltf::math::nquat &value)
{
	return {value.w(), value.x(), value.y(), value.z()};
}


Interpolation ReadInterpolation(const fastgltf::AnimationSampler &sampler)
{
	switch (sampler.interpolation)
	{
		case fastgltf::AnimationInterpolation::Step: return Interpolation::Step;
		case fastgltf::AnimationInterpolation::CubicSpline: return Interpolation::CubicSpline;
		case fastgltf::AnimationInterpolation::Linear: break;
	}
	return Interpolation::Linear;
}


RigNode ReadNode(const fastgltf::Node &source)
{
	const auto &trs = std::get<fastgltf::TRS>(source.transform);
	RigNode result;
	result.translation = ToGlm(trs.translation);
	result.rotation = ToGlm(trs.rotation);
	result.scale = ToGlm(trs.scale);
	return result;
}


// The sampler's numbers as a track for each of the targets of a node they are of: a mesh's morph
// targets' weights, or a camera's one field of view. glTF keys every target's at each time, the targets
// in order, three runs of them a key for a cubic spline: in-tangents, values, out-tangents.
void ReadNumbers(
    const fastgltf::Asset &asset, std::size_t node, std::size_t targets,
    const fastgltf::AnimationSampler &sampler, const std::string &label, Clip &clip,
    std::vector<Track> &tracks)
{
	const Interpolation interpolation = ReadInterpolation(sampler);
	std::vector<float> times;
	fastgltf::iterateAccessor<float>(
	    asset, asset.accessors[sampler.inputAccessor], [&](float value) { times.push_back(value); });
	std::vector<float> weights;
	weights.reserve(asset.accessors[sampler.outputAccessor].count);
	fastgltf::iterateAccessor<float>(
	    asset, asset.accessors[sampler.outputAccessor], [&](float value) { weights.push_back(value); });
	const std::size_t perKey = interpolation == Interpolation::CubicSpline ? 3 : 1;
	if (weights.size() != times.size() * perKey * targets)
		throw std::runtime_error(
		    std::format(
		        "glTF clip '{}' has {} weights for {} keys of {} targets, where it needs {}: {}",
		        clip.name, weights.size(), times.size(), targets, times.size() * perKey * targets,
		        label));
	for (std::size_t shape = 0; shape < targets; ++shape)
	{
		Track track;
		track.nodeIndex = node;
		track.path = TrackPath::Weight;
		track.interpolation = interpolation;
		track.shape = shape;
		track.times = times;
		track.values.reserve(times.size() * perKey);
		for (std::size_t value = 0; value < times.size() * perKey; ++value)
			track.values.emplace_back(weights[(value * targets) + shape], 0.0f, 0.0f, 0.0f);
		if (!times.empty())
			clip.duration = std::max(clip.duration, times.back());
		tracks.push_back(std::move(track));
	}
}


// A weights channel as a track for each of its node's mesh's targets.
void ReadWeights(
    const fastgltf::Asset &asset, const fastgltf::AnimationChannel &channel,
    const fastgltf::AnimationSampler &sampler, const std::string &label, Clip &clip)
{
	const fastgltf::Node &node = asset.nodes[*channel.nodeIndex];
	const std::size_t targets = node.meshIndex && !asset.meshes[*node.meshIndex].primitives.empty()
	                                ? asset.meshes[*node.meshIndex].primitives[0].targets.size()
	                                : 0;
	if (targets == 0)
		throw std::runtime_error(
		    std::format(
		        "glTF clip '{}' weighs node {}, whose mesh has no morph targets: {}", clip.name,
		        *channel.nodeIndex, label));
	ReadNumbers(asset, *channel.nodeIndex, targets, sampler, label, clip, clip.tracks);
}


// Whether a vertical field of view, in radians, is one a perspective has.
bool IsLens(float verticalFov)
{
	return verticalFov > 0.0f && verticalFov < glm::pi<float>();
}


// The clip's zooms (Geometry::ZoomChannel), each a track of the first node with its camera: of that one
// alone, so that many nodes naming one camera do not make a product of them and its keys.
void ReadZooms(const Geometry::GltfFile &file, std::size_t index, Clip &clip)
{
	const fastgltf::Asset &asset = file.Asset();
	const fastgltf::Animation &animation = asset.animations[index];
	for (const Geometry::ZoomChannel &zoom : file.Marks(index).zooms)
	{
		const auto node = std::ranges::find_if(
		    asset.nodes, [&](const fastgltf::Node &candidate)
		    { return candidate.cameraIndex && *candidate.cameraIndex == zoom.camera; });
		if (node == asset.nodes.end())
			continue;
		ReadNumbers(
		    asset, static_cast<std::size_t>(node - asset.nodes.begin()), 1,
		    animation.samplers[animation.channels[zoom.channel].samplerIndex], file.Name(), clip,
		    clip.zooms);

		// A cubic spline's tangents are no angles.
		const Track &track = clip.zooms.back();
		const bool cubic = track.interpolation == Interpolation::CubicSpline;
		for (std::size_t key = cubic ? 1 : 0; key < track.values.size(); key += cubic ? 3 : 1)
			if (!IsLens(track.values[key].x))
				throw std::runtime_error(
				    std::format(
				        "glTF clip '{}' gives a camera a field of view of other than from 0 to half a "
				        "turn: {}",
				        clip.name, file.Name()));
	}
}


Clip ReadClip(const Geometry::GltfFile &file, std::size_t index)
{
	const fastgltf::Asset &asset = file.Asset();
	const fastgltf::Animation &animation = asset.animations[index];
	const std::string &label = file.Name();
	Clip clip;
	clip.name = animation.name.empty() ? "Animation " + std::to_string(index) : animation.name;
	for (const auto &channel : animation.channels)
	{
		if (!channel.nodeIndex)
			continue;
		if (*channel.nodeIndex >= asset.nodes.size() ||
		    channel.samplerIndex >= animation.samplers.size())
			throw std::runtime_error("glTF animation references an invalid node or sampler");
		const auto &sampler = animation.samplers[channel.samplerIndex];
		if (channel.path == fastgltf::AnimationPath::Weights)
		{
			ReadWeights(asset, channel, sampler, label, clip);
			continue;
		}
		Track track;
		track.nodeIndex = *channel.nodeIndex;
		track.path = channel.path == fastgltf::AnimationPath::Translation ? TrackPath::Translation
		             : channel.path == fastgltf::AnimationPath::Rotation  ? TrackPath::Rotation
		                                                                  : TrackPath::Scale;
		track.interpolation = ReadInterpolation(sampler);
		fastgltf::iterateAccessor<float>(
		    asset, asset.accessors[sampler.inputAccessor],
		    [&](float value) { track.times.push_back(value); });
		const auto &outputAccessor = asset.accessors[sampler.outputAccessor];
		track.values.reserve(outputAccessor.count);
		if (track.path == TrackPath::Rotation)
			fastgltf::iterateAccessor<glm::vec4>(
			    asset, outputAccessor, [&](glm::vec4 value) { track.values.push_back(value); });
		else
			fastgltf::iterateAccessor<glm::vec3>(
			    asset, outputAccessor,
			    [&](glm::vec3 value) { track.values.emplace_back(value, 0.0f); });

		// Sample reads a value at each key, or three for a cubic spline's tangents and value.
		const std::size_t perKey = track.interpolation == Interpolation::CubicSpline ? 3 : 1;
		if (track.values.size() != track.times.size() * perKey)
			throw std::runtime_error(
			    std::format(
			        "glTF clip '{}' has {} values for {} keys, where it needs {}: {}", clip.name,
			        track.values.size(), track.times.size(), track.times.size() * perKey, label));
		if (!track.times.empty())
			clip.duration = std::max(clip.duration, track.times.back());
		clip.tracks.push_back(std::move(track));
	}

	ReadZooms(file, index, clip);

	// The extras hold the events in time order.
	const Geometry::ClipMarks &marks = file.Marks(index);
	for (const Geometry::ClipMark &mark : marks.events)
	{
		for (const std::string_view prefix : {kHoldTagEvent, kReleaseTagEvent})
			if (mark.name.starts_with(prefix) &&
			    !Cues::IsName(std::string_view{mark.name}.substr(prefix.size())))
				throw std::runtime_error(
				    std::format(
				        "glTF clip '{}' has the event '{}', whose tag is not dotted names: {}",
				        clip.name, mark.name, label));
		clip.events.push_back({mark.time, mark.name});
		clip.duration = std::max(clip.duration, mark.time);
	}
	if (marks.velocity)
		clip.velocity = {(*marks.velocity)[0], (*marks.velocity)[1], (*marks.velocity)[2]};
	return clip;
}


// Blender's name for a second object of one name: the name, a dot and three digits.
std::string_view WithoutCopyNumber(std::string_view name)
{
	constexpr std::size_t kDigits = 3;
	if (name.size() <= kDigits + 1 || name[name.size() - kDigits - 1] != '.' ||
	    !std::ranges::all_of(
	        name.substr(name.size() - kDigits), [](char c) { return c >= '0' && c <= '9'; }))
		return name;
	return name.substr(0, name.size() - kDigits - 1);
}


// The rooms and doors a model has. A node of such a name with a mesh, a camera or anything under it is
// a part of the model that happens to be called so.
void ReadBoxes(const fastgltf::Asset &asset, const std::vector<bool> &drawn, Rig &rig)
{
	for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
	{
		const fastgltf::Node &node = asset.nodes[nodeIndex];
		if (!drawn[nodeIndex] || node.meshIndex || node.cameraIndex || !node.children.empty())
			continue;
		const std::string_view name{node.name};
		for (const auto &[prefix, pBoxes] :
		     {std::pair{Geometry::kRoomNodePrefix, &rig.rooms},
		      std::pair{Geometry::kDoorNodePrefix, &rig.doors}})
			if (name.starts_with(prefix))
				pBoxes->push_back(
				    {std::string{WithoutCopyNumber(name.substr(prefix.size()))},
				     rig.RestTransform(nodeIndex)});
	}
}
} // namespace


namespace
{
// The body a garment of that mesh node lies on: each capsule- empty that hangs from one of its skin's
// joints, whatever is between, as it stands at rest.
std::vector<RigRod> ReadBody(
    const Geometry::GltfFile &file, const std::vector<bool> &drawn, const Rig &rig, const RigMesh &mesh)
{
	const fastgltf::Asset &asset = file.Asset();
	std::vector<RigRod> body;
	for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
	{
		if (!drawn[nodeIndex] ||
		    !std::string_view{asset.nodes[nodeIndex].name}.starts_with(Geometry::kCapsuleNodePrefix))
			continue;
		auto joint = mesh.joints.end();
		for (int above = rig.nodes[nodeIndex].parent; above >= 0 && joint == mesh.joints.end();
		     above = rig.nodes[static_cast<std::size_t>(above)].parent)
			joint =
			    std::ranges::find(mesh.joints, static_cast<std::size_t>(above), &SkinJoint::nodeIndex);
		if (joint == mesh.joints.end())
			continue;
		const glm::mat4 toSkin =
		    glm::inverse(rig.RestTransform(joint->nodeIndex) * joint->inverseBindMatrix) *
		    rig.RestTransform(nodeIndex);
		const Geometry::RodMark mark = file.RodMarkOf(nodeIndex);
		const glm::vec2 size{glm::length(glm::vec3{toSkin[0]}), glm::length(glm::vec3{toSkin[2]})};
		const float half = glm::length(glm::vec3{toSkin[1]});
		Rod rod{
		    .across = glm::normalize(glm::vec3{toSkin[0]}),
		    .deep = glm::normalize(glm::vec3{toSkin[2]}),
		    .over = mark.over};
		for (const std::size_t end : {0u, 1u})
		{
			const float way = end == 0 ? -1.0f : 1.0f;
			const glm::vec2 section = size * (1.0f + way * mark.taper);
			rod.radius[end] = mark.round * std::min(section.x, section.y);
			rod.section[end] = section - rod.radius[end];
			(end == 0 ? rod.from : rod.to) = glm::vec3{
			    toSkin *
			    glm::vec4{0.0f, way * std::max(1.0f - rod.radius[end] / half, 0.0f), 0.0f, 1.0f}};
		}
		body.push_back({static_cast<std::size_t>(joint - mesh.joints.begin()), rod});
	}
	std::ranges::stable_partition(body, [](const RigRod &each) { return each.rod.over; });
	return body;
}
} // namespace


Rig ReadGltfRig(const Geometry::GltfFile &file)
{
	const std::string &label = file.Name();
	const fastgltf::Asset &asset = file.Asset();
	if (asset.nodes.empty())
		throw std::runtime_error("glTF model has no nodes: " + label);

	Rig rig;
	rig.source = file.Stamp();
	rig.nodes.resize(asset.nodes.size());
	rig.nodeNames.resize(asset.nodes.size());
	for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
	{
		rig.nodes[nodeIndex] = ReadNode(asset.nodes[nodeIndex]);
		rig.nodeNames[nodeIndex] = std::string_view{asset.nodes[nodeIndex].name};
	}
	for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
	{
		for (const std::size_t child : asset.nodes[nodeIndex].children)
		{
			if (child >= rig.nodes.size() || rig.nodes[child].parent >= 0)
				throw std::runtime_error("glTF node hierarchy has an invalid or repeated parent");
			rig.nodes[child].parent = static_cast<int>(nodeIndex);
		}
	}

	for (std::size_t mesh = 0; mesh < asset.meshes.size(); ++mesh)
		rig.poseDrivers.push_back(file.PoseDrivers(mesh));

	const std::vector<bool> drawn = Geometry::SceneNodes(asset);
	ReadBoxes(asset, drawn, rig);
	std::size_t jointCopies = 0;
	for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
	{
		const fastgltf::Node &node = asset.nodes[nodeIndex];
		if (const std::string_view name{node.name}; name.starts_with(Geometry::kSocketNodePrefix))
			rig.sockets.push_back(
			    {std::string{name.substr(Geometry::kSocketNodePrefix.size())}, nodeIndex});
		if (node.cameraIndex && drawn[nodeIndex])
			if (const auto *pLens = std::get_if<fastgltf::Camera::Perspective>(
			        &asset.cameras[*node.cameraIndex].camera);
			    pLens != nullptr && IsLens(pLens->yfov))
				rig.cameras.push_back({nodeIndex, pLens->yfov});
		// A collision- node's mesh is the collision bake's, never drawn, as the cook strips it.
		if (!node.meshIndex || !drawn[nodeIndex] ||
		    std::string_view{node.name}.starts_with(Geometry::kCollisionNodePrefix))
			continue;
		if (*node.meshIndex >= asset.meshes.size())
			throw std::runtime_error("glTF mesh index is out of range: " + label);
		RigMesh &mesh = rig.meshes.emplace_back();
		mesh.nodeIndex = nodeIndex;
		mesh.meshIndex = *node.meshIndex;

		// The node's weights over its mesh's, so two nodes sharing a mesh keep their own; zeros where
		// neither has any. The reader has held both to one a target.
		mesh.shapes = file.TargetNames(*node.meshIndex);
		const auto &weights =
		    node.weights.empty() ? asset.meshes[*node.meshIndex].weights : node.weights;
		mesh.weights.assign(weights.begin(), weights.end());
		mesh.weights.resize(mesh.shapes.size(), 0.0f);

		// Its wrinkle regions, each driver by its shape's place; the reader has held what they name to
		// the mesh's targets.
		const auto shapeAt = [&](std::string_view name)
		{
			return static_cast<std::size_t>(std::ranges::find(mesh.shapes, name) - mesh.shapes.begin());
		};
		for (const Geometry::WrinkleRegion &source : file.WrinkleRegions(*node.meshIndex))
		{
			RigRegion &region = mesh.regions.emplace_back();
			region.name = source.name;
			for (const Geometry::WrinkleDriver &driver : source.drivers)
				region.drivers.emplace_back(shapeAt(driver.shape), driver.gain);
			std::ranges::sort(region.drivers);
			const std::string channel = std::string{Geometry::kWrinkleShapePrefix} + source.name;
			if (const std::size_t at = shapeAt(channel); at < mesh.shapes.size())
				region.channel = at;
		}
		if (!node.skinIndex)
			continue;
		if (*node.skinIndex >= asset.skins.size())
			throw std::runtime_error("glTF skin index is out of range: " + label);
		const auto &skin = asset.skins[*node.skinIndex];
		jointCopies += skin.joints.size();
		if (jointCopies > kMaxRigJoints)
			throw std::runtime_error(
			    std::format(
			        "glTF model's mesh nodes take more than {} joints from their skins together: {}",
			        kMaxRigJoints, label));
		mesh.joints.reserve(skin.joints.size());
		std::vector<glm::mat4> inverseBindMatrices(skin.joints.size(), glm::mat4{1.0f});
		if (skin.inverseBindMatrices)
		{
			const auto &accessor = asset.accessors[*skin.inverseBindMatrices];
			if (accessor.count != skin.joints.size())
				throw std::runtime_error("glTF inverse-bind matrix count does not match joint count");
			fastgltf::iterateAccessorWithIndex<glm::mat4>(
			    asset, accessor,
			    [&](glm::mat4 matrix, std::size_t index) { inverseBindMatrices[index] = matrix; });
		}
		for (std::size_t index = 0; index < skin.joints.size(); ++index)
		{
			if (skin.joints[index] >= rig.nodes.size())
				throw std::runtime_error("glTF skin joint node index is out of range");
			mesh.joints.push_back({skin.joints[index], inverseBindMatrices[index]});
		}
	}
	for (std::size_t mesh = 0; mesh < rig.meshes.size(); ++mesh)
		if (const Geometry::Garment *pGarment = file.GarmentOf(rig.meshes[mesh].meshIndex))
		{
			RigGarment &garment = rig.garments.emplace_back();
			garment.mesh = mesh;
			garment.shape = *pGarment;
			garment.body = ReadBody(file, drawn, rig, rig.meshes[mesh]);
			for (std::size_t other = 0; other < rig.meshes.size(); ++other)
				if (file.Follows(rig.meshes[other].meshIndex) == rig.meshes[mesh].meshIndex)
					garment.followers.push_back(other);
		}
	if (rig.meshes.empty() && rig.cameras.empty())
		throw std::runtime_error("glTF model has no mesh node, nor a camera's: " + label);

	for (std::size_t index = 0; index < asset.animations.size(); ++index)
		rig.clips.push_back(ReadClip(file, index));
	return rig;
}


void RegisterRigLoader(Resource::ResourceManager &resources)
{
	resources.RegisterLoader(
	    Resource::Loader<Geometry::GltfFile>{
	        [](std::span<const std::byte> bytes, std::string_view path)
	        { return Geometry::GltfFile::Parse(bytes, path); },
	        {},
	        {},
	        false});
	resources.RegisterLoader(
	    Resource::DerivedLoader<Rig, Geometry::GltfFile>{
	        [](const Geometry::GltfFile &file, std::string_view)
	        { return std::make_unique<Rig>(ReadGltfRig(file)); },
	        {},
	        {}});
}
} // namespace Jettison::Animation
