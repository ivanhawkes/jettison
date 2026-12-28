#include <jettison/animation/Rig.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include <jettison/geometry/GltfFile.h>

namespace Jettison::Animation
{
namespace
{
// How often a clip is sampled for its stride: five times a frame of a clip keyed at 24 a second, so a
// landing is found within a fifth of such a frame of where the foot comes down.
constexpr float kStrideRate = 120.0f;

// The share of a foot's rise above its lowest within which it is planted: enough to take a heel's
// roll, not so much that a foot still swinging down counts.
constexpr float kPlantedShare = 0.1f;

// The most samples a clip is searched over, ten minutes of it: an event's time, which lengthens a
// clip, may be anything a float holds.
constexpr float kMaxStrideSamples = 72'000.0f;

// The least a foot rises, in metres, to be stepping.
constexpr float kLeastStep = 0.02f;

// A contact's slide is measured over its middle half: a quarter of it, where the foot is landing or
// lifting, is left off each end.
constexpr std::size_t kContactTrim = 4;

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


// The driver's shapes weighed by how the pose has its joint turned from the rest, in place of what the
// rest gives them. A pose's weight holds the rest's by as much as its clips do not cover it, however
// many layers and fades it was made of, so that share is the driver's: a clip that keys a shape keeps
// it, and one that fades out hands it over evenly.
void Drive(
    const Geometry::PoseDriver &driver, const Rig &rig, std::size_t mesh, const Pose &pose,
    std::vector<float> &weights)
{
	const std::vector<float> &rest = rig.meshes[mesh].weights;
	const std::vector<float> &cover = pose.weightCover[mesh];
	std::array<float, Geometry::kMaxDriverPoses> held{};
	const glm::quat turn =
	    glm::conjugate(rig.nodes[driver.node].rotation) * pose.nodes[driver.node].rotation;
	driver.solver.Weigh(turn, std::span{held}.first(driver.poses.size()));
	for (const std::size_t shape : driver.targets)
		weights[shape] -= (1.0f - cover[shape]) * rest[shape];
	for (std::size_t index = 0; index < driver.poses.size(); ++index)
		for (const Geometry::DriverShape &shape : driver.poses[index].shapes)
			weights[shape.target] += (1.0f - cover[shape.target]) * held[index] * shape.weight;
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
		if (pShapeWeights != nullptr && !region.name.empty())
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
			if (std::ranges::any_of(
			        shapes,
			        [&name = meshes[mesh].shapes[shape]](std::string_view named)
			        {
				        return named.ends_with('*')
				                   ? name.starts_with(named.substr(0, named.size() - 1))
				                   : name == named;
			        }))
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
		if (rigMesh.meshIndex < poseDrivers.size())
			for (const Geometry::PoseDriver &driver : poseDrivers[rigMesh.meshIndex])
				Drive(driver, *this, mesh, pose, meshPose.weights);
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


CameraSample Rig::SampleCamera(std::size_t camera, const Clip *pClip, float time) const
{
	const auto &[node, restFov] = cameras.at(camera);
	Pose pose;
	CameraSample sample;
	sample.verticalFov = restFov;
	if (pClip == nullptr)
		RestPose(pose);
	else
	{
		SampleClip(*pClip, time, pose);
		for (const Track &zoom : pClip->zooms)
			if (zoom.nodeIndex == node)
				sample.verticalFov = Sample(zoom, time).x;
	}
	const glm::mat4 world = WorldTransforms(pose.nodes).at(node);
	sample.position = glm::vec3{world[3]};
	sample.orientation = glm::normalize(
	    glm::quat_cast(
	        glm::mat3{
	            glm::normalize(glm::vec3{world[0]}), glm::normalize(glm::vec3{world[1]}),
	            glm::normalize(glm::vec3{world[2]})}));
	return sample;
}


std::optional<glm::mat4> Rig::SocketTransform(std::string_view name) const
{
	const auto socket = std::ranges::find_if(
	    sockets, [&](const RigSocket &candidate) { return candidate.name == name; });
	if (socket == sockets.end())
		return std::nullopt;
	return RestTransform(socket->nodeIndex);
}


glm::mat4 Rig::RestTransform(std::size_t node) const
{
	return WorldTransforms(nodes).at(node);
}


std::optional<Stride> FindStride(
    const Rig &rig, const Clip &clip, std::string_view leftFoot, std::string_view rightFoot)
{
	if (!(clip.duration * kStrideRate <= kMaxStrideSamples))
		return std::nullopt;
	const auto samples = static_cast<std::size_t>(std::lround(clip.duration * kStrideRate));
	if (samples < 2)
		return std::nullopt;
	const float step = clip.duration / static_cast<float>(samples);

	// Each foot's position at each sample, the clip's end included.
	struct Foot
	{
		std::size_t node{};
		std::string_view event;
		std::vector<glm::vec3> path;
	};
	std::vector<Foot> feet;
	for (const auto &[name, event] :
	     {std::pair{leftFoot, kLeftFootEvent}, std::pair{rightFoot, kRightFootEvent}})
		if (const auto found = std::ranges::find(rig.nodeNames, name); found != rig.nodeNames.end())
			feet.push_back({static_cast<std::size_t>(found - rig.nodeNames.begin()), event, {}});
	Pose pose;
	for (std::size_t sample = 0; sample <= samples && !feet.empty(); ++sample)
	{
		rig.SampleClip(
		    clip, sample == samples ? clip.duration : static_cast<float>(sample) * step, pose);
		const std::vector<glm::mat4> transforms = WorldTransforms(pose.nodes);
		for (Foot &foot : feet)
			foot.path.emplace_back(transforms[foot.node][3]);
	}

	Stride stride;
	std::size_t stepping = 0;
	for (const Foot &foot : feet)
	{
		const auto [low, high] = std::ranges::minmax(foot.path, {}, [](glm::vec3 at) { return at.y; });
		if (high.y - low.y < kLeastStep)
			continue;
		const float planted = low.y + (kPlantedShare * (high.y - low.y));

		// A sample past the end is a later lap's, carried on by how far the foot ends from its start.
		const glm::vec3 lap = foot.path[samples] - foot.path[0];
		const auto at = [&](std::size_t sample)
		{
			const std::size_t laps = sample / samples;
			return foot.path[sample % samples] + (static_cast<float>(laps) * lap);
		};
		const auto isPlanted = [&](std::size_t sample)
		{ return foot.path[sample % samples].y <= planted; };
		glm::vec3 slide{0.0f};
		float slideTime = 0.0f;
		for (std::size_t start = 0; start < samples; ++start)
		{
			if (!isPlanted(start) || isPlanted(start + samples - 1))
				continue;
			std::size_t length = 1;
			while (length < samples && isPlanted(start + length))
				++length;
			stride.contacts.push_back({static_cast<float>(start) * step, std::string{foot.event}});
			const std::size_t trim = length / kContactTrim;
			if (const std::size_t last = start + length - 1 - trim; last > start + trim)
			{
				slide += at(last) - at(start + trim);
				slideTime += static_cast<float>(last - start - trim) * step;
			}
		}
		stride.velocity +=
		    (lap / clip.duration) - (slideTime > 0.0f ? slide / slideTime : glm::vec3{0.0f});
		++stepping;
	}
	if (stepping == 0)
		return std::nullopt;
	stride.velocity /= static_cast<float>(stepping);
	stride.velocity.y = 0.0f;
	std::ranges::sort(
	    stride.contacts, [](const ClipEvent &a, const ClipEvent &b)
	    { return std::tie(a.time, a.name) < std::tie(b.time, b.name); });
	return stride;
}
} // namespace Jettison::Animation
