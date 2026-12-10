#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <string_view>

#include <jettison/render/ColourGrade.h>

#include "GradeBlend.h"

using namespace Jettison::Render;

namespace
{
// The output pass's tables by the names they were given, and how many were uploaded.
struct NamedTables : GradeTables
{
	std::string from{"identity"};
	std::string to{"identity"};
	std::string sequence{"identity"};
	int uploads{0};

	void Replace(const ColourLut & /*lut*/, std::string_view name, bool keepAsFrom) override
	{
		if (keepAsFrom)
			from = to;
		to = name;
		++uploads;
	}

	void ReplaceSequence(const ColourLut & /*lut*/, std::string_view name) override
	{
		sequence = name;
		++uploads;
	}
};

const ColourLut kTable = IdentityLut(kMinLutSize);


GradeOffer Ready(std::string_view name, float strength)
{
	return {&kTable, name, 1, false, strength};
}


GradeOffer Loading(std::string_view name)
{
	return {nullptr, name, 0, true, 0.0f};
}

constexpr float kFrame = 0.016f;
} // namespace


TEST_CASE("Colour grade: a sequence's grade that replaces another's is mixed over the scene's")
{
	GradeBlend grade;
	NamedTables tables;
	grade.SceneTableChanged();
	grade.Update(tables, Ready("scene", 1.0f), 0.0f, {}, 0.0f, kFrame);
	CHECK(tables.to == "scene");

	grade.SequenceTableChanged();
	grade.Update(tables, Ready("scene", 1.0f), 0.0f, Ready("first", 0.8f), 0.5f, kFrame);
	CHECK(tables.to == "scene");
	CHECK(tables.sequence == "first");

	// The next sequence's table, already in, replaces the first's at once; the scene's stays.
	grade.SequenceTableChanged();
	grade.Update(tables, Ready("scene", 1.0f), 0.0f, Ready("second", 0.8f), 0.5f, kFrame);
	CHECK(tables.to == "scene");
	CHECK(grade.Strength() == 1.0f);
	CHECK(grade.Mix() == 1.0f);
	CHECK(tables.sequence == "second");
	CHECK(grade.SequenceStrength() == 0.8f);
	CHECK(grade.SequenceWeight() == 0.5f);

	// Gone, it leaves the scene's grade as it was, with no table touched: nothing waits on the device.
	const int uploads = tables.uploads;
	grade.Update(tables, Ready("scene", 1.0f), 0.0f, {}, 0.0f, kFrame);
	CHECK(tables.to == "scene");
	CHECK(grade.Strength() == 1.0f);
	CHECK(grade.Mix() == 1.0f);
	CHECK(grade.SequenceWeight() == 0.0f);
	CHECK(tables.uploads == uploads);
}


TEST_CASE("Colour grade: a sequence that ends as the scene's next table loads leaves the scene's shown")
{
	GradeBlend grade;
	NamedTables tables;
	grade.SceneTableChanged();
	grade.Update(tables, Ready("old", 1.0f), 2.0f, {}, 0.0f, kFrame);
	grade.Update(tables, Ready("old", 1.0f), 2.0f, {}, 0.0f, 2.0f);
	REQUIRE(grade.Mix() == 1.0f);

	grade.SequenceTableChanged();
	grade.Update(tables, Ready("old", 1.0f), 2.0f, Ready("sequence", 1.0f), 1.0f, kFrame);
	grade.SceneTableChanged();
	grade.Update(tables, Loading("new"), 2.0f, Ready("sequence", 1.0f), 1.0f, kFrame);
	CHECK(tables.sequence == "sequence");
	CHECK(tables.to == "old");

	grade.Update(tables, Loading("new"), 2.0f, {}, 0.0f, kFrame);
	CHECK(tables.to == "old");
	CHECK(grade.Strength() == 1.0f);
	CHECK(grade.Mix() == 1.0f);
	CHECK(grade.SequenceWeight() == 0.0f);

	// Once in, the new table is blended to from the old over the scene's blend.
	grade.Update(tables, Ready("new", 1.0f), 2.0f, {}, 0.0f, kFrame);
	CHECK(tables.from == "old");
	CHECK(grade.FromStrength() == 1.0f);
	CHECK(tables.to == "new");
	CHECK(grade.Mix() == 0.0f);
	grade.Update(tables, Ready("new", 1.0f), 2.0f, {}, 0.0f, 1.0f);
	CHECK(grade.Mix() == 0.5f);
}


TEST_CASE("Colour grade: a scene's cross-fade carries on under a sequence's grade, and after it")
{
	GradeBlend grade;
	NamedTables tables;
	grade.SceneTableChanged();
	grade.Update(tables, Ready("first", 1.0f), 2.0f, {}, 0.0f, 0.0f);
	grade.Update(tables, Ready("first", 1.0f), 2.0f, {}, 0.0f, 2.0f);
	grade.SceneTableChanged();
	grade.Update(tables, Ready("second", 1.0f), 2.0f, {}, 0.0f, 0.0f);
	grade.Update(tables, Ready("second", 1.0f), 2.0f, {}, 0.0f, 0.5f);
	REQUIRE(tables.from == "first");
	REQUIRE(tables.to == "second");
	REQUIRE(grade.Mix() == 0.25f);

	// The sequence's grade at its first weight above 0 leaves the scene's fade where it was, under it.
	grade.SequenceTableChanged();
	grade.Update(tables, Ready("second", 1.0f), 2.0f, Ready("sequence", 1.0f), 0.001f, 0.0f);
	CHECK(tables.from == "first");
	CHECK(tables.to == "second");
	CHECK(grade.FromStrength() == 1.0f);
	CHECK(grade.Strength() == 1.0f);
	CHECK(grade.Mix() == 0.25f);
	CHECK(tables.sequence == "sequence");
	CHECK(grade.SequenceWeight() == 0.001f);

	// The fade goes on by the frame's time while the sequence is weighed in.
	grade.Update(tables, Ready("second", 1.0f), 2.0f, Ready("sequence", 1.0f), 1.0f, 0.5f);
	CHECK(grade.Mix() == 0.5f);

	// Ended mid-fade, the scene's fade is where its own time has it, and finishes on the new grade.
	grade.Update(tables, Ready("second", 1.0f), 2.0f, {}, 0.0f, 0.5f);
	CHECK(tables.from == "first");
	CHECK(tables.to == "second");
	CHECK(grade.Mix() == 0.75f);
	CHECK(grade.SequenceWeight() == 0.0f);
	grade.Update(tables, Ready("second", 1.0f), 2.0f, {}, 0.0f, 0.5f);
	CHECK(grade.Mix() == 1.0f);
	CHECK(grade.FromStrength() == 0.0f);
}


TEST_CASE("Colour grade: a scene's grade taken away fades out over the blend it had")
{
	GradeBlend grade;
	NamedTables tables;
	grade.SceneTableChanged();
	grade.Update(tables, Ready("scene", 1.0f), 2.0f, {}, 0.0f, kFrame);
	CHECK(grade.Mix() == 0.0f);
	grade.Update(tables, Ready("scene", 1.0f), 2.0f, {}, 0.0f, 2.0f);
	REQUIRE(grade.Mix() == 1.0f);

	grade.SceneTableChanged();
	grade.Update(tables, {}, std::nullopt, {}, 0.0f, kFrame);
	CHECK(tables.from == "scene");
	CHECK(grade.FromStrength() == 1.0f);
	CHECK(grade.Strength() == 0.0f);
	CHECK(grade.Mix() == 0.0f);
	grade.Update(tables, {}, std::nullopt, {}, 0.0f, 1.0f);
	CHECK(grade.Mix() == 0.5f);
	grade.Update(tables, {}, std::nullopt, {}, 0.0f, 1.0f);
	CHECK(grade.Mix() == 1.0f);
	CHECK(grade.FromStrength() == 0.0f);
}


TEST_CASE("Colour grade: a change of strength alone fades the table shown, and uploads none")
{
	GradeBlend grade;
	NamedTables tables;
	grade.SceneTableChanged();
	grade.Update(tables, Ready("scene", 1.0f), 2.0f, {}, 0.0f, kFrame);
	grade.Update(tables, Ready("scene", 1.0f), 2.0f, {}, 0.0f, 2.0f);
	REQUIRE(grade.Mix() == 1.0f);
	const int uploads = tables.uploads;

	// Mixing two strengths of one table is the table at the mixed strength, so the pass samples it
	// once.
	grade.Update(tables, Ready("scene", 0.5f), 2.0f, {}, 0.0f, 0.0f);
	CHECK(grade.Strength() == 1.0f);
	CHECK(grade.Mix() == 1.0f);
	grade.Update(tables, Ready("scene", 0.5f), 2.0f, {}, 0.0f, 1.0f);
	CHECK(grade.Strength() == 0.75f);

	// Changed again on the way, it fades on from where it was.
	grade.Update(tables, Ready("scene", 1.0f), 2.0f, {}, 0.0f, 0.0f);
	CHECK(grade.Strength() == 0.75f);
	grade.Update(tables, Ready("scene", 1.0f), 2.0f, {}, 0.0f, 1.0f);
	CHECK(grade.Strength() == 0.875f);
	grade.Update(tables, Ready("scene", 1.0f), 2.0f, {}, 0.0f, 1.0f);
	CHECK(grade.Strength() == 1.0f);
	CHECK(grade.Mix() == 1.0f);
	CHECK(tables.uploads == uploads);
	CHECK(tables.to == "scene");
}
