#include "GradeBlend.h"

#include <algorithm>

#include <jettison/render/ColourGrade.h>

namespace Jettison::Render
{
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
			tables.Replace(
			    scene.pLut != nullptr ? *scene.pLut : IdentityLut(kMinLutSize), scene.name, true);

			// shortcut: a grade changed again mid-blend blends from the one it was heading to, so the
			// blend before it is cut short; upgrade with a third table if a game changes it that fast.
			m_fromStrength = Strength();
			m_strengthFade = false;
		}
		m_mix = 0.0f;
		m_blendElapsed = 0.0f;
		m_blendSeconds = m_sceneBlend;
	}
	else
	{
		if (upload)
			tables.Replace(*scene.pLut, scene.name, false);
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
