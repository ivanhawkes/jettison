#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Jettison::Ui
{
namespace Detail
{
class ValueModelState;
}

// How much a mod's values may hold: names, a list's columns each one; rows in a list; and bytes of
// text.
struct ValueLimits
{
	std::uint32_t names{0};
	std::uint32_t rows{0};
	std::uint32_t textBytes{0};
};

// One of the values a document gave with a press: as text, and as a number where it is one, 0 where
// not.
struct PressedValue
{
	std::string text;
	double number{0.0};
};

// press('bid', row.id) in a document of the mod's.
struct PressedEvent
{
	// The document's virtual path, without the mod before it.
	std::string document;
	std::string name;
	std::vector<PressedValue> arguments;

	// It came of a key or a button of the player's, and not of the document itself, as it is shown say.
	bool byPlayer{false};
};

// A value a control is bound to, changed by the player: as text, as a number where it is one, and
// whether it is true.
struct TypedEvent
{
	std::string name;
	std::uint32_t row{0};
	std::string text;
	double number{0.0};
	bool flag{false};
};

// The most values a press may give, and bytes in one of them and in what the player types.
inline constexpr std::size_t kMaxPressedValues = 8;
inline constexpr std::size_t kMaxTypedBytes = 4096;

// What a mod's documents show, set by name as the game runs rather than bound to a program's variables
// (DataModel): "title", or "bids.who" for a row of the list "bids". A document reads {{title}} and
// data-for="row : bids", {{row.who}}; a name not set reads as nothing. It hears press('<name>', ...),
// and data-value and data-checked on what has been set.
//
// Each set throws std::invalid_argument, saying what is wrong, for a name that is not letters, digits
// and underscores after a letter, or that RmlUi keeps for itself, for one used both as a list and as a
// value, for a row past the list's, and past the limits; and changes nothing then.
class ValueModel
{
  public:
	explicit ValueModel(std::unique_ptr<Detail::ValueModelState> pState);

	~ValueModel();

	ValueModel(const ValueModel &) = delete;

	ValueModel &operator=(const ValueModel &) = delete;

	void SetLimits(const ValueLimits &limits);

	// Called as RmlUi handles its events, so neither may open or close a document.
	void Hear(std::function<void(PressedEvent)> pressed, std::function<void(TypedEvent)> typed);

	// The row is passed over for a name in no list.
	void SetText(std::string_view name, std::uint32_t row, std::string_view text);

	void SetNumber(std::string_view name, std::uint32_t row, double number);

	void SetFlag(std::string_view name, std::uint32_t row, bool flag);

	void SetRows(std::string_view list, std::uint32_t count);

	// Every value is gone, as before any was set.
	void Clear();

	Detail::ValueModelState &State()
	{
		return *m_pState;
	}

  private:
	std::unique_ptr<Detail::ValueModelState> m_pState;
};
} // namespace Jettison::Ui
