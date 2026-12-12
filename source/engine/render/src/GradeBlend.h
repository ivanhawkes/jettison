#pragma once

#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

#include <jettison/render/ColourGrade.h>

namespace Jettison::Render
{

// A grade as a frame has it: the scene's (Scene::ColourGradeComponent) or a sequence's.
struct GradeOffer
{
	// The table, or nullptr while it loads, after it failed, or with none.
	const ColourLut *pLut{nullptr};
	std::string_view name;

	// The table's revision, which a reload raises: 1 or more once it is in.
	std::uint32_t revision{0};

	// Still loading, so a grade that blends keeps showing the one before.
	bool loading{false};

	// 0 until the table is in.
	float strength{0.0f};
};

// The output pass's grade tables as GradeBlend fills them: the renderer's images, or a test's.
class GradeTables
{
  public:
	virtual ~GradeTables() = default;

	// The scene's table made "to", in place of the one before, which keepAsFrom makes "from" and which
	// is otherwise dropped.
	virtual void Replace(const ColourLut &lut, std::string_view name, bool keepAsFrom) = 0;

	// The sequence's table, in place of the one before.
	virtual void ReplaceSequence(const ColourLut &lut, std::string_view name) = 0;
};

// The colour grade from frame to frame (docs/rendering-effects.md, "Colour grading"): which tables
// the output pass holds as the scene's "from" and "to" and as the sequence's, their strengths, and
// the mixes between them. The scene's grade cross-fades to a change of its table or strength over its
// blend, and a sequence's own is mixed over the scene's by the sequence's weight, the scene's going
// on under it. A change of the scene's grade mid-blend blends on from what was shown, baked into one
// table from the two being mixed.
class GradeBlend
{
  public:
	// The scene names another table, or none, so its first revision is a new table.
	void SceneTableChanged();

	// The sequence names another table, or none.
	void SequenceTableChanged();

	// A frame of seconds: the sequence's grade shown over the scene's from a weight above 0, and the
	// scene's change of grade blended over sceneBlend seconds, nullopt when the scene has no grade,
	// which fades the one taken away out over its own. True when the scene's table was uploaded.
	bool Update(
	    GradeTables &tables, const GradeOffer &scene, std::optional<float> sceneBlend,
	    const GradeOffer &sequence, float sequenceWeight, float seconds);

	// The output pass's push constants: the scene's "from"'s strength, "to"'s, and the share of "to" in
	// their mix; the sequence's table's strength, and its weight over the scene's.
	float FromStrength() const
	{
		return m_fromStrength;
	}

	float Strength() const
	{
		return m_strengthFade ? std::lerp(m_fadeFrom, m_strength, m_mix) : m_strength;
	}

	float Mix() const
	{
		return m_strengthFade ? 1.0f : m_mix;
	}

	float SequenceStrength() const
	{
		return m_sequenceStrength;
	}

	float SequenceWeight() const
	{
		return m_sequenceWeight;
	}

  private:
	// The table made "to", as Replace makes it, and kept with "from", whose entries a blend cut short
	// is baked from.
	void Show(GradeTables &tables, ColourLut lut, std::string_view name, bool keepAsFrom);

	ColourLut m_fromLut;
	ColourLut m_toLut;

	float m_fromStrength{0.0f};
	float m_strength{0.0f};
	float m_mix{1.0f};

	// The blend under way is of "to"'s strength alone, from this one: mixing two strengths of one table
	// is the table at the mixed strength, so it is not uploaded again as "from".
	bool m_strengthFade{false};
	float m_fadeFrom{0.0f};

	// A blend of the scene's grade under way: its length, and the seconds done.
	float m_blendSeconds{0.0f};
	float m_blendElapsed{0.0f};

	// The revision of the scene's table uploaded, 0 for none.
	std::uint32_t m_sceneRevision{0};

	// The revision of the sequence's table uploaded, 0 for none.
	std::uint32_t m_sequenceRevision{0};
	float m_sequenceStrength{0.0f};
	float m_sequenceWeight{0.0f};

	// The scene's grade's blend, kept when it is taken away, so it fades out over it.
	float m_sceneBlend{0.0f};
};
} // namespace Jettison::Render
