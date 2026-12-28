#include "Profile.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <numbers>
#include <stdexcept>
#include <string>

namespace Jettison::Cook
{
namespace
{
constexpr std::string_view kTilt = "TILT=";
constexpr std::string_view kNoTilt = "NONE";

// What parts the numbers, a comma in some makers' files.
constexpr std::string_view kBetween = " \t\r\n,";

// Photometry about the axis a fitting hangs by, the one type fittings indoors and streets' are measured
// by.
constexpr double kTypeC = 1.0;

constexpr double kRightAngle = 90.0;
constexpr double kHalfTurn = 180.0;
constexpr double kTurn = 360.0;

// The steps each row's light is summed by, against the sine of its angle.
constexpr int kStepsPerRow = 16;


class Reader
{
  public:
	Reader(std::string_view text, std::string_view name) : m_text{text}, m_name{name}
	{
	}

	[[noreturn]] void Refuse(const std::string &what) const
	{
		throw std::runtime_error(std::format("{}, line {}: {}", m_name, m_line, what));
	}

	// Past the maker's own lines, to the numbers.
	void SkipToNumbers()
	{
		while (!m_text.empty())
		{
			const std::size_t end = std::min(m_text.find('\n'), m_text.size());
			std::string_view line = m_text.substr(0, end);
			line = line.substr(0, line.find_last_not_of(kBetween) + 1);
			if (line.starts_with(kTilt))
			{
				if (line.substr(kTilt.size()) != kNoTilt)
					Refuse(std::format("its lamp is measured tilted ({}); TILT=NONE is read", line));
				Pass(end);
				return;
			}
			Pass(std::min(end + 1, m_text.size()));
		}
		Refuse("it has no TILT= line, which an IES file's numbers follow");
	}

	double Number(std::string_view what)
	{
		Pass(std::min(m_text.find_first_not_of(kBetween), m_text.size()));
		const std::string_view word = m_text.substr(0, m_text.find_first_of(kBetween));
		if (word.empty())
			Refuse(std::format("it ends before {}", what));
		double value = 0.0;
		const char *pEnd = word.data() + word.size();
		const auto [pStopped, error] = std::from_chars(word.data(), pEnd, value);
		if (error != std::errc{} || pStopped != pEnd || !std::isfinite(value))
			Refuse(std::format("'{}' is no number, where {} goes", word, what));
		Pass(word.size());
		return value;
	}

	// A count no larger than what is left could hold, a number and what parts it from the next.
	std::size_t Count(std::string_view what)
	{
		const double count = Number(what);
		if (!(count >= 1.0) || count != std::floor(count) ||
		    count > static_cast<double>(m_text.size() / 2 + 1))
			Refuse(std::format("{} is {}, which is no count of what follows", what, count));
		return static_cast<std::size_t>(count);
	}

	std::vector<double> Angles(std::size_t count, std::string_view what)
	{
		std::vector<double> angles;
		for (std::size_t index = 0; index < count; ++index)
		{
			angles.push_back(Number(what));
			if (index > 0 && !(angles[index] > angles[index - 1]))
				Refuse(
				    std::format("{} do not rise: {} after {}", what, angles[index], angles[index - 1]));
		}
		return angles;
	}

  private:
	void Pass(std::size_t characters)
	{
		m_line += std::ranges::count(m_text.substr(0, characters), '\n');
		m_text.remove_prefix(characters);
	}

	std::string_view m_text;
	std::string_view m_name;
	std::ptrdiff_t m_line{1};
};


// Where a value lies among rising ones that hold it: the one before, and the share of the way to the
// next.
struct Place
{
	std::size_t before{0};
	double share{0.0};
};


Place Among(const std::vector<double> &angles, double angle)
{
	const auto after =
	    static_cast<std::size_t>(std::ranges::upper_bound(angles, angle) - angles.begin());
	const std::size_t before = after == 0 ? 0 : after - 1;
	if (before + 1 >= angles.size())
		return {before, 0.0};
	return {before, std::max((angle - angles[before]) / (angles[before + 1] - angles[before]), 0.0)};
}


// Each row's share of all the ways there are, its light passing evenly into its neighbours'.
std::vector<double> RowShares()
{
	std::vector<double> shares(kProfileSide, 0.0);
	const double step = std::numbers::pi / ((kProfileSide - 1) * kStepsPerRow);
	for (std::size_t row = 0; row + 1 < kProfileSide; ++row)
		for (int at = 0; at < kStepsPerRow; ++at)
		{
			const double part = (at + 0.5) / kStepsPerRow;
			const double angle = (static_cast<double>(row) + part) * step * kStepsPerRow;
			const double share = 0.5 * std::sin(angle) * step;
			shares[row] += share * (1.0 - part);
			shares[row + 1] += share * part;
		}
	return shares;
}
} // namespace


std::vector<glm::vec4> ReadProfile(std::string_view text, std::string_view name)
{
	Reader reader{text, name};
	reader.SkipToNumbers();
	reader.Number("the number of lamps");
	reader.Number("the lumens a lamp");
	reader.Number("the candelas' multiplier");
	const std::size_t downs = reader.Count("the number of vertical angles");
	const std::size_t arounds = reader.Count("the number of horizontal angles");
	if (const double type = reader.Number("the photometric type"); type != kTypeC)
		reader.Refuse(std::format("its photometric type is {}; type C, 1, is read", type));
	for (const char *what :
	     {"the units", "the width", "the length", "the height", "the ballast factor",
	      "the reserved number", "the watts"})
		reader.Number(what);

	const std::vector<double> down = reader.Angles(downs, "the vertical angles");
	if ((down.front() != 0.0 && down.front() != kRightAngle) ||
	    (down.back() != kRightAngle && down.back() != kHalfTurn) || down.size() < 2)
		reader.Refuse(
		    std::format(
		        "its vertical angles are {} to {}, not 0 to 90, 90 to 180 or 0 to 180", down.front(),
		        down.back()));
	const std::vector<double> around = reader.Angles(arounds, "the horizontal angles");
	const double last = around.back();
	if (around.front() != 0.0 ||
	    (last != 0.0 && last != kRightAngle && last != kHalfTurn && last != kTurn))
		reader.Refuse(
		    std::format(
		        "its horizontal angles are {} to {}, not 0 alone, or 0 to 90, 180 or 360",
		        around.front(), last));
	std::vector<double> candelas;
	for (std::size_t index = 0; index < downs * arounds; ++index)
	{
		candelas.push_back(reader.Number("the candelas"));
		if (candelas.back() < 0.0)
			reader.Refuse(std::format("it shines {} candelas one way", candelas.back()));
	}

	const std::vector<double> rowShares = RowShares();
	std::vector<double> texels;
	double mean = 0.0;
	for (std::uint32_t row = 0; row < kProfileSide; ++row)
	{
		const double angle = kHalfTurn * row / (kProfileSide - 1);
		const bool measured = angle >= down.front() && angle <= down.back();
		const Place at = Among(down, angle);
		for (std::uint32_t column = 0; column < kProfileSide; ++column)
		{
			// What is measured of a turn is the rest of it, folded.
			double turn = kTurn * column / kProfileSide;
			if (last <= kHalfTurn)
				turn = turn > kHalfTurn ? kTurn - turn : turn;
			if (last <= kRightAngle)
				turn = turn > kRightAngle ? kHalfTurn - turn : turn;
			const Place side = Among(around, last == 0.0 ? 0.0 : turn);
			const auto lit = [&](std::size_t plane)
			{
				const std::size_t from = plane * downs + at.before;
				return std::lerp(
				    candelas[from], candelas[std::min(from + 1, plane * downs + downs - 1)], at.share);
			};
			texels.push_back(
			    measured
			        ? std::lerp(
			              lit(side.before), lit(std::min(side.before + 1, arounds - 1)), side.share)
			        : 0.0);
			mean += texels.back() * rowShares[row] / kProfileSide;
		}
	}
	if (!(mean > 0.0))
		reader.Refuse("it shines no way at all");
	std::vector<glm::vec4> image;
	image.reserve(texels.size());
	for (const double texel : texels)
		image.emplace_back(static_cast<float>(texel / mean), 0.0f, 0.0f, 1.0f);
	return image;
}
} // namespace Jettison::Cook
