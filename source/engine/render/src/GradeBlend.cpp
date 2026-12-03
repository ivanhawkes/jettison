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
	UpdateSequence(tables, sequence, sequenceWeight);

	// A blend under way moves on by the frame's time, unless the sequence's weight mixes instead.
	if (!m_sequenceShown && m_mix < 1.0f)
	{
		m_blendElapsed += seconds;
		m_mix = std::min(m_blendElapsed / m_blendSeconds, 1.0f);
		if (m_mix >= 1.0f)
			m_fromStrength = 0.0f;
	}
	if (sceneBlend.has_value())
		m_sceneBlend = std::max(*sceneBlend, 0.0f);

	// shortcut: a scene's grade that changes while a sequence's own is shown waits for the sequence
	// to end, and is blended to then; upgrade when a game changes it over a cinematic.
	if (m_sequenceShown)
		return false;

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
		// What was shown, held as it is, mixes to the new grade. The table goes up again when only the
		// strength changed, so "from" and "to" are two images.
		tables.Replace(
		    scene.pLut != nullptr ? *scene.pLut : IdentityLut(kMinLutSize), scene.name, true);

		// shortcut: a grade changed again mid-blend blends from the one it was heading to, so the
		// blend before it is cut short; upgrade with a third table if a game changes it that fast.
		m_fromStrength = m_strength;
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
		}
	}
	m_strength = scene.strength;
	if (upload)
		m_sceneRevision = scene.revision;
	return upload;
}


void GradeBlend::UpdateSequence(GradeTables &tables, const GradeOffer &sequence, float weight)
{
	if (sequence.pLut == nullptr || weight <= 0.0f)
	{
		if (m_sequenceShown)
			HideSequence(tables);
		return;
	}
	if (!m_sequenceShown)
	{
		// The scene's table stays where it is, as "from", at the strength the frame had it.
		tables.Replace(*sequence.pLut, sequence.name, true);
		m_fromStrength = m_strength;
		m_sequenceShown = true;
	}

	// Another sequence's table, or a reload, replaces the one shown; the scene's stays "from".
	else if (sequence.revision != m_sequenceRevision)
		tables.Replace(*sequence.pLut, sequence.name, false);
	m_sequenceRevision = sequence.revision;
	m_strength = sequence.strength;
	m_mix = weight;
}


void GradeBlend::HideSequence(GradeTables &tables)
{
	// The scene's table, held as "from" while the sequence's showed, is "to" again as it was, so it
	// shows while a table that replaces it loads, and is not uploaded again.
	tables.Swap();
	m_sequenceShown = false;
	m_strength = m_fromStrength;
	m_fromStrength = 0.0f;
	m_mix = 1.0f;
}
} // namespace Jettison::Render
