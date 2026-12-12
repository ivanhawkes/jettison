#include "GradeBlend.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include <glm/glm.hpp>

namespace Jettison::Render
{
namespace
{
// What the output pass shows over a blend, as one table at the finer of the two tables' sizes, each
// entry the blend of its colour (BlendGrades). Where the two have that size it is exact: the shader's
// mix of two tables sampled on one grid, and of the colour itself, which is linear, is the trilinear
// sample of the mixed entries. A coarser table is resampled, to within its interpolation's error.
ColourLut BakeBlend(
    const ColourLut &from, float fromStrength, const ColourLut &to, float toStrength, float mix)
{
	ColourLut baked;
	baked.size = std::max({from.size, to.size, kMinLutSize});
	baked.title = "blend";
	const auto last = static_cast<float>(baked.size - 1);
	baked.values.reserve(std::size_t{baked.size} * baked.size * baked.size);
	for (std::uint32_t blue = 0; blue < baked.size; ++blue)
		for (std::uint32_t green = 0; green < baked.size; ++green)
			for (std::uint32_t red = 0; red < baked.size; ++red)
				baked.values.push_back(BlendGrades(
				    from, fromStrength, to, toStrength, mix, glm::vec3{red, green, blue} / last));
	return baked;
}
} // namespace


void GradeBlend::Show(GradeTables &tables, ColourLut lut, std::string_view name, bool keepAsFrom)
{
	tables.Replace(lut, name, keepAsFrom);
	if (keepAsFrom)
		m_fromLut = std::move(m_toLut);
	m_toLut = std::move(lut);
}


void GradeBlend::SceneTableChanged()
{
	m_sceneRevision = 0;
}


void GradeBlend::SequenceTableChanged()
{
	m_sequenceRevision = 0;
}


bool GradeBlend::Update(
    GradeTables &tables, const GradeOffer &scene, std::optional<float> sceneBlend,
    const GradeOffer &sequence, float sequenceWeight, float seconds)
{
	// The sequence's table goes up as soon as it is in, so the first frame it is weighed in has it.
	if (sequence.pLut != nullptr && sequence.revision != m_sequenceRevision)
	{
		tables.ReplaceSequence(*sequence.pLut, sequence.name);
		m_sequenceRevision = sequence.revision;
	}
	const bool sequenceShown = sequence.pLut != nullptr && sequenceWeight > 0.0f;
	m_sequenceStrength = sequenceShown ? sequence.strength : 0.0f;
	m_sequenceWeight = sequenceShown ? sequenceWeight : 0.0f;

	// The scene's blend moves on by the frame's time, under a sequence's grade as without one.
	if (m_mix < 1.0f)
	{
		m_blendElapsed += seconds;
		m_mix = std::min(m_blendElapsed / m_blendSeconds, 1.0f);
		if (m_mix >= 1.0f)
		{
			m_fromStrength = 0.0f;
			m_strengthFade = false;
		}
	}
	if (sceneBlend.has_value())
		m_sceneBlend = std::max(*sceneBlend, 0.0f);

	// A grade that blends keeps showing the one before until the new table is in.
	if (scene.loading && m_sceneBlend > 0.0f)
		return false;

	// A table not uploaded yet is a new one; a reload is a new revision, uploaded over the old.
	const bool newTable = scene.pLut != nullptr && m_sceneRevision == 0;
	const bool reload = scene.pLut != nullptr && !newTable && scene.revision != m_sceneRevision;
	const bool changed = newTable || scene.strength != m_strength;
	if (!changed && !reload)
		return false;
	const bool upload = newTable || reload;
	if (changed && m_sceneBlend > 0.0f)
	{
		// The table shown at another strength fades its strength, unless it is itself blending from
		// another table; otherwise what was shown, held as it is, mixes to the new grade.
		if (!upload && scene.pLut != nullptr && (m_mix >= 1.0f || m_strengthFade))
		{
			m_fadeFrom = Strength();
			m_strengthFade = true;
		}
		else
		{
			// Mid-blend between two tables, what was shown is baked into one, which is blended from.
			if (m_mix < 1.0f && !m_strengthFade)
			{
				Show(
				    tables, BakeBlend(m_fromLut, m_fromStrength, m_toLut, m_strength, m_mix), "blend",
				    false);
				m_fromStrength = 1.0f;
			}
			else
				m_fromStrength = Strength();
			Show(
			    tables, scene.pLut != nullptr ? *scene.pLut : IdentityLut(kMinLutSize), scene.name,
			    true);
			m_strengthFade = false;
		}
		m_mix = 0.0f;
		m_blendElapsed = 0.0f;
		m_blendSeconds = m_sceneBlend;
	}
	else
	{
		if (upload)
			Show(tables, *scene.pLut, scene.name, false);
		if (changed)
		{
			m_fromStrength = 0.0f;
			m_mix = 1.0f;
			m_strengthFade = false;
		}
	}
	m_strength = scene.strength;
	if (upload)
		m_sceneRevision = scene.revision;
	return upload;
}
} // namespace Jettison::Render
