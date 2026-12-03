#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace Jettison::Render
{
struct ColourLut;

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

// The output pass's two grade tables as GradeBlend moves them: the renderer's images, or a test's.
class GradeTables
{
  public:
	virtual ~GradeTables() = default;

	// The table made "to", in place of the one before, which keepAsFrom makes "from" and which is
	// otherwise dropped.
	virtual void Replace(const ColourLut &lut, std::string_view name, bool keepAsFrom) = 0;

	// "from" and "to" trade places.
	virtual void Swap() = 0;
};

// The colour grade from frame to frame (docs/rendering-effects.md, "Colour grading"): which tables
// the output pass holds as "from" and "to", their strengths, and the mix between them. The scene's
// grade cross-fades to a change of its table or strength over its blend, and a sequence's own is
// mixed over the scene's by the sequence's weight.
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

	// The output pass's push constants: "from"'s strength, "to"'s, and the share of "to" in the mix.
	float FromStrength() const
	{
		return m_fromStrength;
	}

	float Strength() const
	{
		return m_strength;
	}

	float Mix() const
	{
		return m_mix;
	}

  private:
	void UpdateSequence(GradeTables &tables, const GradeOffer &sequence, float weight);

	void HideSequence(GradeTables &tables);

	float m_fromStrength{0.0f};
	float m_strength{0.0f};
	float m_mix{1.0f};

	// A blend of the scene's grade under way: its length, and the seconds done.
	float m_blendSeconds{0.0f};
	float m_blendElapsed{0.0f};

	// The revision of the scene's table uploaded, 0 for none.
	std::uint32_t m_sceneRevision{0};

	// The revision of the sequence's table uploaded, and whether it is "to" now, the scene's "from".
	std::uint32_t m_sequenceRevision{0};
	bool m_sequenceShown{false};

	// The scene's grade's blend, kept when it is taken away, so it fades out over it.
	float m_sceneBlend{0.0f};
};
} // namespace Jettison::Render
