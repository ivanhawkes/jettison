#include <jettison/animation/Pose.h>

#include <algorithm>

namespace Jettison::Animation
{
namespace
{
// The rotation, or its negation, whichever is in the hemisphere of reference: the same rotation, so a
// sum with reference does not cancel.
glm::quat Towards(const glm::quat &rotation, const glm::quat &reference)
{
	return glm::dot(rotation, reference) < 0.0f ? -rotation : rotation;
}
} // namespace


void BlendPoses(std::span<const WeightedPose> poses, Pose &out)
{
	std::vector<WeightedPose> order(poses.begin(), poses.end());
	std::ranges::sort(
	    order, [](const WeightedPose &a, const WeightedPose &b)
	    { return a.weight != b.weight ? a.weight > b.weight : a.place < b.place; });
	float total = 0.0f;
	for (const WeightedPose &pose : order)
		total += pose.weight;
	const Pose &first = *order.front().pPose;

	out.nodes.resize(first.nodes.size());
	out.nodeCover.resize(first.nodes.size());
	for (std::size_t node = 0; node < first.nodes.size(); ++node)
	{
		float covered = 0.0f;
		float heaviest = 0.0f;
		const RigNode *pHeaviest = &first.nodes[node];
		for (const WeightedPose &pose : order)
		{
			const float weight = pose.weight * pose.pPose->nodeCover[node];
			covered += weight;
			if (weight > heaviest)
			{
				heaviest = weight;
				pHeaviest = &pose.pPose->nodes[node];
			}
		}
		RigNode &result = out.nodes[node];
		result = *pHeaviest;
		out.nodeCover[node] = total > 0.0f ? covered / total : 0.0f;
		if (!(covered > 0.0f))
			continue;
		glm::vec3 translation{0.0f};
		glm::vec3 scale{0.0f};
		glm::quat rotation{0.0f, 0.0f, 0.0f, 0.0f};
		for (const WeightedPose &pose : order)
		{
			const float weight = pose.weight * pose.pPose->nodeCover[node];
			const RigNode &value = pose.pPose->nodes[node];
			translation += weight * value.translation;
			scale += weight * value.scale;
			rotation += weight * Towards(value.rotation, pHeaviest->rotation);
		}
		result.translation = translation / covered;
		result.scale = scale / covered;
		result.rotation = glm::normalize(rotation);
	}

	out.weights.resize(first.weights.size());
	out.weightCover.resize(first.weights.size());
	for (std::size_t mesh = 0; mesh < first.weights.size(); ++mesh)
	{
		out.weights[mesh].resize(first.weights[mesh].size());
		out.weightCover[mesh].resize(first.weights[mesh].size());
		for (std::size_t shape = 0; shape < first.weights[mesh].size(); ++shape)
		{
			float covered = 0.0f;
			float heaviest = 0.0f;
			float sum = 0.0f;
			float heaviestValue = first.weights[mesh][shape];
			for (const WeightedPose &pose : order)
			{
				const float weight = pose.weight * pose.pPose->weightCover[mesh][shape];
				const float value = pose.pPose->weights[mesh][shape];
				covered += weight;
				sum += weight * value;
				if (weight > heaviest)
				{
					heaviest = weight;
					heaviestValue = value;
				}
			}
			out.weights[mesh][shape] = covered > 0.0f ? sum / covered : heaviestValue;
			out.weightCover[mesh][shape] = total > 0.0f ? covered / total : 0.0f;
		}
	}
}


void ApplyLayer(
    const Pose &layer, float weight, std::span<const std::uint8_t> mask,
    std::span<const std::vector<std::uint8_t>> shapeMask, Pose &below)
{
	for (std::size_t node = 0; node < below.nodes.size(); ++node)
	{
		const float amount = mask.empty() || mask[node] != 0 ? weight * layer.nodeCover[node] : 0.0f;
		if (!(amount > 0.0f))
			continue;
		RigNode &result = below.nodes[node];
		const RigNode &value = layer.nodes[node];
		below.nodeCover[node] = glm::mix(below.nodeCover[node], 1.0f, std::min(amount, 1.0f));

		// Whole, copied, so a layer at full weight gives its clip's values to the bit.
		if (amount >= 1.0f)
		{
			result.translation = value.translation;
			result.rotation = value.rotation;
			result.scale = value.scale;
			continue;
		}
		result.translation = glm::mix(result.translation, value.translation, amount);
		result.scale = glm::mix(result.scale, value.scale, amount);
		result.rotation = glm::normalize(
		    (1.0f - amount) * result.rotation + amount * Towards(value.rotation, result.rotation));
	}
	for (std::size_t mesh = 0; mesh < below.weights.size(); ++mesh)
		for (std::size_t shape = 0; shape < below.weights[mesh].size(); ++shape)
		{
			const float amount = weight * layer.weightCover[mesh][shape];
			if (!(amount > 0.0f) || (!shapeMask.empty() && shapeMask[mesh][shape] == 0))
				continue;
			float &result = below.weights[mesh][shape];
			result = amount >= 1.0f ? layer.weights[mesh][shape]
			                        : glm::mix(result, layer.weights[mesh][shape], amount);
			below.weightCover[mesh][shape] =
			    glm::mix(below.weightCover[mesh][shape], 1.0f, std::min(amount, 1.0f));
		}
}
} // namespace Jettison::Animation
