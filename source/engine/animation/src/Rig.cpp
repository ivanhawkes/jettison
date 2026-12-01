#include <jettison/animation/Rig.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>

#include <jettison/geometry/GltfFile.h>

namespace Jettison::Animation
{
namespace
{
glm::mat4 LocalTransform(const RigNode &node)
{
	glm::mat4 matrix = glm::translate(glm::mat4{1.0f}, node.translation);
	matrix *= glm::mat4_cast(node.rotation);
	return glm::scale(matrix, node.scale);
}


// Each node's transform in the model's space, its parents' applied to its own. Each node's chain of
// ancestors not yet done is walked up, then done from the top down, with no recursion, so a hierarchy
// as deep as the reader allows takes no stack.
std::vector<glm::mat4> WorldTransforms(const std::vector<RigNode> &pose)
{
	std::vector<glm::mat4> worldTransforms(pose.size(), glm::mat4{1.0f});
	enum class State : std::uint8_t
	{
		Pending,
		Walking,
		Done
	};
	std::vector<State> states(pose.size(), State::Pending);
	std::vector<std::size_t> chain;
	for (std::size_t start = 0; start < pose.size(); ++start)
	{
		for (std::size_t index = start; states[index] == State::Pending;)
		{
			states[index] = State::Walking;
			chain.push_back(index);
			if (pose[index].parent < 0)
				break;
			index = static_cast<std::size_t>(pose[index].parent);
			if (states[index] == State::Walking)
				throw std::runtime_error("glTF node hierarchy contains a cycle");
		}
		for (; !chain.empty(); chain.pop_back())
		{
			const std::size_t index = chain.back();
			const glm::mat4 local = LocalTransform(pose[index]);
			worldTransforms[index] =
			    pose[index].parent >= 0
			        ? worldTransforms[static_cast<std::size_t>(pose[index].parent)] * local
			        : local;
			states[index] = State::Done;
		}
	}
	return worldTransforms;
}


// The pose's wrinkle regions' weights from its shapes' (RigMesh::regions), then its regions' own
// channels' weights 0.
void RegionWeights(const RigMesh &mesh, const ShapeWeightsComponent *pShapeWeights, MeshPose &pose)
{
	pose.regions.resize(mesh.regions.size());
	std::string setName;
	for (std::size_t index = 0; index < mesh.regions.size(); ++index)
	{
		const RigRegion &region = mesh.regions[index];
		float weight = 0.0f;
		for (const auto &[shape, gain] : region.drivers)
			weight += pose.weights[shape] * gain;
		if (region.channel)
			weight += pose.weights[*region.channel];
		if (pShapeWeights != nullptr)
		{
			setName.assign(Geometry::kWrinkleShapePrefix);
			setName += region.name;
			if (const auto set = pShapeWeights->weights.find(setName);
			    set != pShapeWeights->weights.end())
				weight += set->second;
		}
		pose.regions[index] = std::clamp(weight, 0.0f, 1.0f);
	}
	for (const RigRegion &region : mesh.regions)
		if (region.channel)
			pose.weights[*region.channel] = 0.0f;
}
} // namespace


bool Rig::HasAnimation(std::string_view name) const
{
	return FindClip(clips, name) != nullptr;
}


bool Rig::HasSkin() const
{
	return std::ranges::any_of(meshes, [](const RigMesh &mesh) { return !mesh.joints.empty(); });
}


float Rig::AnimationDuration(std::string_view name) const
{
	const Clip *clip = FindClip(clips, name);
	return clip == nullptr ? 0.0f : clip->duration;
}


void Rig::EvaluatePose(
    std::string_view animationName, float time, std::vector<MeshPose> &poses,
    const ShapeWeightsComponent *pShapeWeights) const
{
	if (nodes.empty() ||
	    std::ranges::any_of(
	        meshes, [&](const RigMesh &mesh) { return mesh.nodeIndex >= nodes.size(); }))
		throw std::runtime_error("Cannot evaluate a skin without glTF node data");
	std::vector<RigNode> pose = nodes;
	const Clip *clip = nullptr;
	if (!animationName.empty())
	{
		clip = FindClip(clips, animationName);
		if (clip == nullptr)
			throw std::runtime_error("Unknown glTF animation clip: " + std::string(animationName));
		for (const Track &track : clip->tracks)
		{
			if (track.path == TrackPath::Weight)
				continue;
			const glm::vec4 value = Sample(track, time);
			RigNode &node = pose[track.nodeIndex];
			if (track.path == TrackPath::Translation)
				node.translation = glm::vec3(value);
			else if (track.path == TrackPath::Scale)
				node.scale = glm::vec3(value);
			else
				node.rotation = glm::normalize(glm::quat(value.w, value.x, value.y, value.z));
		}
	}

	const std::vector<glm::mat4> worldTransforms = WorldTransforms(pose);

	poses.resize(meshes.size());
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		const RigMesh &rigMesh = meshes[mesh];
		MeshPose &meshPose = poses[mesh];
		meshPose.mesh = rigMesh.meshIndex;
		meshPose.source = source;

		// A skinned mesh is placed by its joints alone, in the model's space: its node's transform is
		// not inverted out of them, so a node scaled to nothing still draws what its joints place.
		const bool skinned = !rigMesh.joints.empty();
		meshPose.transform = skinned ? glm::mat4{1.0f} : worldTransforms[rigMesh.nodeIndex];
		meshPose.jointMatrices.resize(rigMesh.joints.size());
		for (std::size_t index = 0; index < rigMesh.joints.size(); ++index)
			meshPose.jointMatrices[index] = worldTransforms[rigMesh.joints[index].nodeIndex] *
			                                rigMesh.joints[index].inverseBindMatrix;
		meshPose.weights = rigMesh.weights;
	}

	// A weights channel moves its own node's shapes, on whichever of the mesh nodes it is.
	if (clip != nullptr)
		for (const Track &track : clip->tracks)
			if (track.path == TrackPath::Weight)
				for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
					if (meshes[mesh].nodeIndex == track.nodeIndex &&
					    track.shape < poses[mesh].weights.size())
						poses[mesh].weights[track.shape] = Sample(track, time).x;
	if (pShapeWeights != nullptr)
		for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
			for (const auto &[name, weight] : pShapeWeights->weights)
				if (const auto shape = std::ranges::find(meshes[mesh].shapes, name);
				    shape != meshes[mesh].shapes.end() &&
				    !name.starts_with(Geometry::kWrinkleShapePrefix))
					poses[mesh].weights[static_cast<std::size_t>(shape - meshes[mesh].shapes.begin())] =
					    weight;
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
		RegionWeights(meshes[mesh], pShapeWeights, poses[mesh]);
}


std::optional<glm::mat4> Rig::SocketTransform(std::string_view name) const
{
	const auto socket = std::ranges::find_if(
	    sockets, [&](const RigSocket &candidate) { return candidate.name == name; });
	if (socket == sockets.end())
		return std::nullopt;
	return WorldTransforms(nodes).at(socket->nodeIndex);
}
} // namespace Jettison::Animation
