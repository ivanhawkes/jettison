#include <jettison/animation/RigLoader.h>

#include <fastgltf/core.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <fastgltf/tools.hpp>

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
	RigNode result;
	if (const auto *trs = std::get_if<fastgltf::TRS>(&source.transform))
	{
		result.translation = ToGlm(trs->translation);
		result.rotation = ToGlm(trs->rotation);
		result.scale = ToGlm(trs->scale);
		return result;
	}

	const auto &matrix = std::get<fastgltf::math::nmat4x4>(source.transform);
	fastgltf::math::nvec3 scale;
	fastgltf::math::nquat rotation;
	fastgltf::math::nvec3 translation;
	fastgltf::math::decomposeTransformMatrix(matrix, scale, rotation, translation);
	result.translation = ToGlm(translation);
	result.rotation = ToGlm(rotation);
	result.scale = ToGlm(scale);
	return result;
}


// A weights channel as a track for each of its node's mesh's targets. glTF keys every target's weight
// at each time, the targets in order, three runs of them a key for a cubic spline: in-tangents, values,
// out-tangents.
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
		track.nodeIndex = *channel.nodeIndex;
		track.path = TrackPath::Weight;
		track.interpolation = interpolation;
		track.shape = shape;
		track.times = times;
		track.values.reserve(times.size() * perKey);
		for (std::size_t value = 0; value < times.size() * perKey; ++value)
			track.values.emplace_back(weights[(value * targets) + shape], 0.0f, 0.0f, 0.0f);
		if (!times.empty())
			clip.duration = std::max(clip.duration, times.back());
		clip.tracks.push_back(std::move(track));
	}
}


Clip ReadClip(const ModelFile &file, std::size_t index)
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

	// The extras hold the events in time order.
	const Geometry::ClipMarks &marks = file.Marks(index);
	for (const Geometry::ClipMark &mark : marks.events)
	{
		for (const std::string_view prefix : {kHoldTagEvent, kReleaseTagEvent})
			if (mark.name.starts_with(prefix) &&
			    !IsTag(std::string_view{mark.name}.substr(prefix.size())))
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
} // namespace


Rig ReadGltfRig(const ModelFile &file)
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

	const std::vector<bool> drawn = Geometry::SceneNodes(asset);
	std::size_t jointCopies = 0;
	for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
	{
		const fastgltf::Node &node = asset.nodes[nodeIndex];
		if (const std::string_view name{node.name}; name.starts_with(Geometry::kSocketNodePrefix))
			rig.sockets.push_back(
			    {std::string{name.substr(Geometry::kSocketNodePrefix.size())}, nodeIndex});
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
	if (rig.meshes.empty())
		throw std::runtime_error("glTF model has no mesh node: " + label);

	for (std::size_t index = 0; index < asset.animations.size(); ++index)
		rig.clips.push_back(ReadClip(file, index));
	return rig;
}


void RegisterRigLoader(Resource::ResourceManager &resources)
{
	resources.RegisterLoader(
	    Resource::Loader<ModelFile>{
	        [](std::span<const std::byte> bytes, std::string_view path)
	        { return ModelFile::Parse(bytes, path); },
	        {},
	        {},
	        false});
	resources.RegisterLoader(
	    Resource::DerivedLoader<Rig, ModelFile>{
	        [](const ModelFile &file, std::string_view)
	        { return std::make_unique<Rig>(ReadGltfRig(file)); },
	        {},
	        {}});
}
} // namespace Jettison::Animation
