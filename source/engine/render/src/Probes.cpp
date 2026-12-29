#include <jettison/render/Probes.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include <jettison/scene/Components.h>

namespace Jettison::Render
{
double ProbeVolume::Distance(const glm::dvec3 &place) const
{
	return std::max(glm::length(place - middle) - glm::length(halfSides), 0.0);
}


double ProbeVolume::Past(const glm::dvec3 &place) const
{
	const glm::dvec3 past = glm::abs((place - middle) * axes) - halfSides;
	return std::max({past.x, past.y, past.z});
}


bool ProbeVolume::HasProbesOf(const ProbeVolume &other) const
{
	// A turn or a scale read back from a matrix is not the same to the last bit.
	constexpr double kSame = 1.0e-3;
	return entity == other.entity && grid == other.grid && first == other.first &&
	       glm::all(glm::lessThan(glm::abs(halfSides - other.halfSides), glm::dvec3{kSame}));
}


std::vector<ProbeVolume> PlaceProbes(const entt::registry &registry, std::uint32_t &leftOut)
{
	std::vector<ProbeVolume> volumes;
	leftOut = 0;
	const auto view =
	    registry.view<const Scene::ProbeVolumeComponent, const Scene::WorldTransformComponent>(
	        entt::exclude<Scene::HiddenComponent>);
	std::vector<entt::entity> entities{view.begin(), view.end()};
	std::ranges::sort(entities, {}, [](entt::entity entity) { return entt::to_integral(entity); });
	std::uint32_t probes = 0;
	for (const entt::entity entity : entities)
	{
		const auto &[component, world] = view.get(entity);
		ProbeVolume volume;
		volume.entity = entity;
		volume.middle = glm::dvec3{world.matrix[3]};
		volume.margin = component.margin;
		double count = 1.0;
		for (glm::length_t axis = 0; axis < 3; ++axis)
		{
			const glm::dvec3 side{world.matrix[axis]};
			volume.halfSides[axis] = glm::length(side);
			volume.axes[axis] = side / std::max(volume.halfSides[axis], 1.0e-9);

			// As near the spacing as whole cells come.
			const double cells =
			    std::max(std::round(2.0 * volume.halfSides[axis] / double{component.spacing}), 1.0);
			count *= cells;
			volume.grid[axis] = static_cast<std::uint32_t>(std::min(cells, double{kMostProbes}));
		}
		if (volumes.size() == kMostProbeVolumes || count > static_cast<double>(kMostProbes - probes))
		{
			++leftOut;
			continue;
		}
		volume.first = probes;
		probes += volume.Probes();
		volumes.push_back(volume);
	}
	return volumes;
}


GpuProbeVolume PackProbes(const ProbeVolume &volume, const glm::dvec3 &camera)
{
	GpuProbeVolume gpu;
	const glm::dvec3 origin = camera - volume.middle;
	for (glm::length_t axis = 0; axis < 3; ++axis)
		gpu.toBox.at(static_cast<std::size_t>(axis)) = glm::vec4{
		    glm::vec3{volume.axes[axis]}, static_cast<float>(glm::dot(volume.axes[axis], origin))};
	const glm::vec3 steps{2.0 * volume.halfSides / glm::dvec3{volume.grid}};
	gpu.halfSides = glm::vec4{glm::vec3{volume.halfSides}, volume.margin};
	gpu.steps = glm::vec4{steps, std::min({steps.x, steps.y, steps.z})};
	gpu.grid = glm::uvec4{volume.grid, volume.first};
	return gpu;
}


namespace
{
// A turn for each step, any as likely as any other (Shoemake, "Uniform Random Rotations", Graphics Gems
// III, 1992), by three numbers that no two steps have near one another (the additive recurrence of the
// root of x^4 = x + 1).
glm::vec4 TurnOf(std::uint32_t step)
{
	constexpr double kRoot = 1.2207440846057596;
	const auto share = [step](double by)
	{
		const double along = 0.5 + by * (step + 1.0);
		return along - std::floor(along);
	};
	const double first = share(1.0 / kRoot);
	const double second = 2.0 * std::numbers::pi * share(1.0 / (kRoot * kRoot));
	const double third = 2.0 * std::numbers::pi * share(1.0 / (kRoot * kRoot * kRoot));
	const double less = std::sqrt(1.0 - first);
	const double more = std::sqrt(first);
	return glm::vec4{glm::dvec4{
	    less * std::sin(second), less * std::cos(second), more * std::sin(third),
	    more * std::cos(third)}};
}
} // namespace


ProbeFill::Part ProbeFill::Next(std::uint32_t probes)
{
	Part part;
	const std::uint32_t one = (m_shown + 1) % kLayers;
	const std::uint32_t other = (m_shown + 2) % kLayers;
	part.push.turn = TurnOf(m_step);
	part.push.firstProbe = m_first;
	part.push.source = m_step % 2 == 0 ? one : other;
	part.push.target = m_step % 2 == 0 ? other : one;

	// The last whole step is the first of the mean.
	part.push.share =
	    m_step < kBounceSteps ? 1.0f : 1.0f / static_cast<float>(m_step - kBounceSteps + 2);

	// One moved is filled afresh from where it is, so the step the mean begins with moves none.
	part.push.does = m_step + 1 < kBounceSteps ? ProbeTask::FillMoving
	                 : m_step + 1 < kSteps     ? ProbeTask::Fill
	                                           : ProbeTask::FillLast;
	part.probes = std::min(probes - m_first, kProbesAFrame);
	part.first = m_step == 0 && m_first == 0;
	m_first += part.probes;
	if (m_first < probes)
		return part;
	m_first = 0;
	if (++m_step < kSteps)
		return part;
	part.last = true;
	m_shown = part.push.target;
	m_filling = false;
	return part;
}


ProbeUpkeep UpkeepOf(ProbeUpdates level)
{
	// Best guesses: the everyday level's come to under a millisecond on an RTX 5060 Ti, and the dear
	// one's follow three times as fast and are asked anew four times as often.
	switch (level)
	{
		case ProbeUpdates::Off: return {};
		case ProbeUpdates::On: return {.rounds = 1, .probes = 896, .besides = 4};
		case ProbeUpdates::High: return {.rounds = 3, .probes = 1280, .besides = 1};
	}
	return {};
}


namespace
{
// Of what a probe's rays bring otherwise than the last time, the share it takes on in a pass: few
// enough for a thing that goes by a ray to be no step. A pass is a bounce, and in a white room each has
// seven tenths of the last, so what is wrong wears off by an eighth a pass, and is a hundredth after so
// many.
constexpr float kFollowShare = 0.4f;
constexpr std::uint32_t kFollowPasses = 40;

// The least a probe takes on of what new rays bring, while something changes and then: the more the
// steadier, and the slower to be right after a great change. And the passes the mean goes on for.
constexpr float kLeastAnew = 1.0f / 40.0f;
constexpr float kLeastOfMean = 1.0f / 200.0f;
constexpr std::uint32_t kMeanPasses = 100;

// Of a round's probes, the part kept from the nearest volume while others wait: a quarter.
constexpr std::uint32_t kOthersPart = 4;
} // namespace


void ProbeKeep::Take(const std::vector<ProbeVolume> &volumes)
{
	std::vector<Kept> taken;
	for (const ProbeVolume &volume : volumes)
	{
		const auto kept = std::ranges::find(m_volumes, volume.entity, &Kept::entity);
		taken.push_back(kept != m_volumes.end() ? *kept : Kept{.entity = volume.entity});
	}
	m_volumes = std::move(taken);
}


bool ProbeKeep::Resting() const
{
	return std::ranges::all_of(m_volumes, &Kept::resting);
}


std::vector<ProbeKeep::Part> ProbeKeep::Next(
    const std::vector<ProbeVolume> &volumes, const glm::dvec3 &camera, const ProbeUpkeep &upkeep,
    bool last)
{
	std::vector<std::uint32_t> waiting;
	std::vector<std::uint32_t> before(volumes.size(), 0);
	for (std::uint32_t index = 0; index < volumes.size(); ++index)
	{
		if (index != 0)
			before[index] = before[index - 1] + volumes[index - 1].Probes();
		if (!m_volumes[index].resting)
			waiting.push_back(index);
	}
	std::vector<Part> parts;
	if (waiting.empty())
		return parts;
	const auto nearest = std::ranges::min_element(
	    waiting, {}, [&](std::uint32_t index) { return volumes[index].Past(camera); });

	// The nearest, then the others from where the last round left off.
	std::ranges::rotate(waiting.begin(), nearest, nearest + 1);
	if (waiting.size() > 2)
		std::ranges::rotate(
		    waiting.begin() + 1, waiting.begin() + 1 + m_turn % (waiting.size() - 1), waiting.end());

	const std::uint32_t round = m_round++;
	const glm::vec4 turn = TurnOf(round);
	std::vector<Part> besides;
	std::uint32_t left = upkeep.probes;
	std::uint32_t done = 0;
	for (std::size_t at = 0; at < waiting.size() && left != 0; ++at)
	{
		const ProbeVolume &volume = volumes[waiting[at]];
		Kept &kept = m_volumes[waiting[at]];
		const std::uint32_t most = at == 0 && waiting.size() > 1 ? left - left / kOthersPart : left;
		const bool follows = kept.passes < kFollowPasses;
		Part part;
		part.probes = std::min(volume.Probes() - kept.next, most);
		part.stored = volume.first + kept.next;
		part.push.turn = turn;
		part.push.volumes = static_cast<std::uint32_t>(volumes.size());
		part.push.firstProbe = before[waiting[at]] + kept.next;
		part.push.does = follows ? ProbeTask::Follow : ProbeTask::AskAnew;
		part.push.share = follows ? kFollowShare : kLeastOfMean;
		parts.push_back(part);
		left -= part.probes;
		if (follows && last)
		{
			const std::uint32_t turned = round / upkeep.rounds % upkeep.besides;
			const std::uint32_t first = part.probes * turned / upkeep.besides;
			Part beside = part;
			beside.probes = part.probes * (turned + 1) / upkeep.besides - first;
			beside.stored += first;
			beside.push.firstProbe += first;
			beside.push.does = ProbeTask::AskBeside;
			beside.push.share = kLeastAnew;
			if (beside.probes != 0)
				besides.push_back(beside);
		}
		kept.next += part.probes;
		if (kept.next < volume.Probes())
			continue;
		kept.next = 0;
		done += at != 0 ? 1 : 0;
		kept.passes += 1;
		kept.resting = kept.passes >= kFollowPasses + kMeanPasses;
	}
	m_turn += done;
	parts.insert(parts.end(), besides.begin(), besides.end());
	return parts;
}


bool ProbeWatch::Changed()
{
	// The least that counts: a hundredth of a turn, a fiftieth of the light.
	constexpr float kTurned = 0.01f;
	constexpr float kBrighter = 0.02f;
	const auto within = [](const glm::vec3 &left, const glm::vec3 &right, float most)
	{ return glm::all(glm::lessThanEqual(glm::abs(left - right), glm::vec3{most})); };
	const auto same = [&](const ProbeSight &one, const ProbeSight &other)
	{
		for (glm::length_t axis = 0; axis < 3; ++axis)
			if (!within(
			        one.stands[axis], other.stands[axis], kTurned * glm::length(other.stands[axis])))
				return false;
		const glm::vec3 more = glm::max(one.shines, other.shines);
		return one.which == other.which && one.looks == other.looks &&
		       within(one.stands[3], other.stands[3], one.least) &&
		       within(one.shines, other.shines, kBrighter * std::max({more.x, more.y, more.z}));
	};
	const bool changed = !std::ranges::equal(m_now, m_last, same);
	if (changed)
		m_last.swap(m_now);
	m_now.clear();
	return changed;
}
} // namespace Jettison::Render
