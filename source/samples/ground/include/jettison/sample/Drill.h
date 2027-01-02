#pragma once

#include <jettison/ui/Amount.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Ui
{
class Published;
}

namespace Jettison::Sample
{
struct DrillAbility
{
	std::string id;
	std::string name;
	Ui::Wait wait;
	double cost{0.0};
	Ui::Amount charges{1.0, 0.0, 1.0};
	bool working{false};
};

struct DrillFighter
{
	std::string id;
	std::string name;
	std::string role;
	Ui::Amount health;
	Ui::Amount energy;
	std::string ailment;
	bool away{false};
};

struct DrillLine
{
	std::string from;
	std::string text;
};

struct DrillScore
{
	std::string id;
	std::string name;
	Ui::Amount done;
};


// Registers what the drill publishes, once: at start-up, before anything reads the tables.
void RegisterDrillTypes();


// A pretend fight for a mod's display to be tried on, as the sample has none: numbers alone, which
// touch nothing of the world (docs/sample-game.md, "The drill").
class Drill
{
  public:
	Drill();

	void Publish(Ui::Published &values);

	// Set to one of States, which a role of the player's is among, at the game's time in seconds:
	// throws std::invalid_argument for another.
	void Set(std::string_view state, double now);

	// Moves it on while it plays or shakes.
	void Update(double now);

	static std::span<const std::string_view> States();

  private:
	void Gather(std::size_t members);
	void Tell() const;

	bool m_fighting{false};
	std::string m_role{"driver"};
	DrillFighter m_player;
	DrillFighter m_target;
	std::vector<DrillAbility> m_abilities;
	std::vector<DrillFighter> m_members;
	std::vector<DrillLine> m_lines;
	std::vector<DrillScore> m_scores;
	Ui::Published *m_pPublished{nullptr};
	bool m_plays{false};
	bool m_shakes{false};

	// The last beat it played.
	std::optional<std::size_t> m_beat;
};
} // namespace Jettison::Sample
