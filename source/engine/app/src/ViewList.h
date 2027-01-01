#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/app/ViewOverlay.h>
#include <jettison/render/DebugViews.h>

namespace Jettison::App
{
// The one list of what the dev tools can show of the scene, and what of it is on: what the surfaces are
// painted with, one at a time (Render::kDebugViews), and what is laid over them, any together. The
// Views panel, the debug key, the console's "view" and a run's --view all read it, so that a view is
// added to them all by one line of the list.
class ViewList
{
  public:
	// Why this run cannot have a painted view; empty when it can.
	using Missing = std::function<std::string(const Render::DebugViewInfo &)>;

	explicit ViewList(Missing missing = {});

	// Throws std::invalid_argument for a name that is no name or is taken.
	void AddOverlay(ViewOverlay overlay);

	Render::DebugView Painted() const
	{
		return m_painted;
	}

	std::span<const ViewOverlay> Overlays() const
	{
		return m_overlays;
	}

	bool OverlayOn(std::string_view name) const;

	// Each throws std::invalid_argument, with the reason, for a name that is none or that this run
	// cannot have.
	void Paint(std::string_view name);

	void TurnOverlay(std::string_view name, bool on);

	void Set(std::string_view overlay, std::string_view setting, float value);

	// A view or an overlay by its name, on. Painting one takes the last one off.
	void Show(std::string_view name);

	void AllOff();

	// The next view this run can have, or the one before, round and round.
	void StepPainted(bool forwards);

	// The debug key's: through the views, then each overlay by itself over the shaded picture, then
	// back to that. What was ticked by hand stays on.
	void Step();

	// Why this run cannot have it; empty when it can.
	std::string WhyNot(const Render::DebugViewInfo &view) const;

	static std::string WhyNot(const ViewOverlay &overlay);

	// The names of what is on, the painted one first; none for the shaded picture alone.
	std::vector<std::string> On() const;

	// What is on as one of the sets kept by name, which are written to the settings as text. A set
	// that names what is no longer there, or what this run cannot have, shows the rest of it, and
	// UseSet gives what it left out.
	void KeepSet(std::string_view name);

	std::vector<std::string> UseSet(std::string_view name);

	void ForgetSet(std::string_view name);

	const std::map<std::string, std::vector<std::string>, std::less<>> &Sets() const
	{
		return m_sets;
	}

	std::string SetsText() const;

	void ReadSets(std::string_view text);

	// Whether what the colours mean is written on the picture, as it is unless turned off.
	bool showKey{true};

	// Whether what is on is there again at the next start.
	bool again{false};

	// What the views of cost are held against, which a game sets; for this run.
	Render::CostMarks marks;

	// Throws std::invalid_argument for a view with no mark, and for numbers that make none.
	void SetMark(std::string_view view, const Render::CostMark &mark);

	// The console's "view" and "views", without the word: what each prints. The first only shows; what
	// the second changes is kept in the settings. Each throws std::invalid_argument, saying why.
	std::vector<std::string> Command(std::span<const std::string> arguments);

	std::vector<std::string> SetsCommand(std::span<const std::string> arguments);

	// Draws what is on.
	void Draw(Render::DebugDraw &draw) const;

  private:
	ViewOverlay &Overlay(std::string_view name);

	std::string SayOn() const;

	Missing m_missing;
	Render::DebugView m_painted{Render::DebugView::Shaded};
	std::vector<ViewOverlay> m_overlays;

	// Whether each overlay is on.
	std::vector<bool> m_on;

	// The overlay the debug key turned on last.
	std::optional<std::size_t> m_stepped;
	std::map<std::string, std::vector<std::string>, std::less<>> m_sets;
};

// Names divided by commas, as a run's --view and the settings have them, those left empty passed over.
std::vector<std::string> SplitNames(std::string_view text);

std::string JoinNames(std::span<const std::string> names);
} // namespace Jettison::App
