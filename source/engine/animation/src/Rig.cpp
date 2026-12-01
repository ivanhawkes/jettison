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


void Rig::RestPose(Pose &pose) const
{
	pose.nodes = nodes;
	pose.nodeCover.assign(nodes.size(), 0.0f);
	pose.weights.resize(meshes.size());
	pose.weightCover.resize(meshes.size());
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		pose.weights[mesh] = meshes[mesh].weights;
		pose.weightCover[mesh].assign(meshes[mesh].weights.size(), 0.0f);
	}
}


void Rig::SampleClip(const Clip &clip, float time, Pose &pose) const
{
	RestPose(pose);
	for (const Track &track : clip.tracks)
	{
		const glm::vec4 value = Sample(track, time);
		if (track.path == TrackPath::Weight)
		{
			for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
				if (meshes[mesh].nodeIndex == track.nodeIndex &&
				    track.shape < pose.weights[mesh].size())
				{
					pose.weights[mesh][track.shape] = value.x;
					pose.weightCover[mesh][track.shape] = 1.0f;
				}
			continue;
		}
		RigNode &node = pose.nodes[track.nodeIndex];
		pose.nodeCover[track.nodeIndex] = 1.0f;
		if (track.path == TrackPath::Translation)
			node.translation = glm::vec3(value);
		else if (track.path == TrackPath::Scale)
			node.scale = glm::vec3(value);
		else
			node.rotation = glm::normalize(glm::quat(value.w, value.x, value.y, value.z));
	}
}


void Rig::JointMask(std::span<const std::string> joints, std::vector<std::uint8_t> &mask) const
{
	mask.clear();
	if (joints.empty())
		return;
	mask.resize(nodes.size(), 0);
	for (std::size_t node = 0; node < nodes.size(); ++node)
	{
		// Bounded by the nodes' count, so a hierarchy with a cycle, refused when posed, ends here.
		std::size_t steps = 0;
		for (int at = static_cast<int>(node); at >= 0 && steps <= nodes.size();
		     at = nodes[static_cast<std::size_t>(at)].parent, ++steps)
		{
			const auto index = static_cast<std::size_t>(at);
			if (index < nodeNames.size() && std::ranges::find(joints, nodeNames[index]) != joints.end())
			{
				mask[node] = 1;
				break;
			}
		}
	}
}


void Rig::ShapeMask(
    std::span<const std::string> shapes, std::vector<std::vector<std::uint8_t>> &mask) const
{
	mask.clear();
	if (shapes.empty())
		return;
	mask.resize(meshes.size());
	for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh)
	{
		mask[mesh].assign(meshes[mesh].shapes.size(), 0);
		for (std::size_t shape = 0; shape < meshes[mesh].shapes.size(); ++shape)
			if (std::ranges::find(shapes, meshes[mesh].shapes[shape]) != shapes.end())
				mask[mesh][shape] = 1;
	}
}


void Rig::MeshPoses(
    const Pose &pose, std::vector<MeshPose> &poses, const ShapeWeightsComponent *pShapeWeights) const
{
	if (nodes.empty() ||
	    std::ranges::any_of(
	        meshes, [&](const RigMesh &mesh) { return mesh.nodeIndex >= nodes.size(); }))
		throw std::runtime_error("Cannot evaluate a skin without glTF node data");
	const std::vector<glm::mat4> worldTransforms = WorldTransforms(pose.nodes);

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
		meshPose.weights = pose.weights[mesh];
	}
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


void Rig::EvaluatePose(
    std::string_view animationName, float time, std::vector<MeshPose> &poses,
    const ShapeWeightsComponent *pShapeWeights) const
{
	Pose pose;
	if (animationName.empty())
		RestPose(pose);
	else
	{
		const Clip *clip = FindClip(clips, animationName);
		if (clip == nullptr)
			throw std::runtime_error("Unknown glTF animation clip: " + std::string(animationName));
		SampleClip(*clip, time, pose);
	}
	MeshPoses(pose, poses, pShapeWeights);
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
