#pragma once

#include <glm/gtc/quaternion.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/ui/SubtitleText.h>

namespace Jettison::Vfs
{
class FileSystem;
}

namespace Jettison::Ui
{
class StringTable;

// The string table's key of what a voice says, by its file's name alone, as its lip sync is named:
// audio/voice/hail.wav is voice.hail.
std::string VoiceTextKey(std::string_view sound);

// A sound with words, as it plays this frame.
struct SubtitledSound
{
	// The one playing: another play of the same file has another.
	std::uint64_t id{0};

	// The string table's key of its text.
	std::string key;

	// Who speaks, a key of the string table or, where it has none, the name itself; empty for nobody.
	// One under speakers. that no table has, as a scene's entity's by its id, is nobody too.
	std::string_view speaker;

	// A sound named, rather than speech.
	bool caption{false};

	// Whether it plays round, and so is named as it begins and not for as long as it plays.
	bool loops{false};

	// How much of it has been heard, how long it is, and the times its phrases begin, rising, where its
	// file marks them; in seconds.
	double at{0.0};
	double length{0.0};
	std::span<const double> marks;

	// Where it is heard from in the frame; none for one heard alike everywhere.
	std::optional<glm::dvec3> place;
};

// A film as it plays this frame, at so many seconds in.
struct SubtitledFilm
{
	std::uint64_t id{0};
	std::string_view path;
	double at{0.0};
	std::optional<glm::dvec3> place;
};

// What the player sees by: where from, looking down -Z with +Y up, and how far the screen reaches to a
// side and up, a unit ahead (the tangent of half the field of view).
struct SubtitleView
{
	glm::dvec3 position{0.0};
	glm::dquat orientation{1.0, 0.0, 0.0, 0.0};
	glm::dvec2 reach{1.0};
};

// What is on the screen of one line now.
struct Subtitle
{
	// By name, in the player's language; empty for nobody.
	std::string speaker;

	// One or two.
	std::vector<std::string> rows;
	bool caption{false};

	// Which way it is said from, of unit length in the view's axes (+X right, +Y up, -Z ahead): only
	// while that is off the screen.
	std::optional<glm::vec3> towards;

	bool operator==(const Subtitle &) const = default;
};

// What is said and heard, in words (docs/ui.md, "Subtitles"): which lines are on the screen now, for a
// document or a game to draw. It has the text and the timing, and nothing of how it looks.
//
// A line is up for as long as its voice plays and at least as long as it takes to read. One of several
// parts goes to the next as the voice gets there, by the voice's own marks where it has them, else by
// each part's share of the text; never before a part could be read. One cut short goes no further than
// the part it was at. A film's lines come from the file beside it, briefing.de.srt for briefing.webm,
// in the player's language or the nearest there is, as a string's is, by the film's own time.
//
// A text that no table has, or a file refused, is logged once and shown as nothing.
class Subtitles
{
  public:
	// Both outlive it.
	Subtitles(const Vfs::FileSystem &files, const StringTable &strings);

	// Whether speech, films' included, and captions are among the lines: speech alone until set. What
	// is left out is followed all the same, so one turned on is shown from where it is.
	void Show(bool speech, bool captions);

	// Once a frame: what plays now, whence it is seen, and the seconds since the last.
	void Update(
	    std::span<const SubtitledSound> sounds, std::span<const SubtitledFilm> films,
	    const SubtitleView &view, double seconds);

	// In the order they began, the films' last; the same until the next Update.
	const std::vector<Subtitle> &Lines() const
	{
		return m_lines;
	}

	// The keys asked for that no table has, for the dev tools.
	const std::set<std::string, std::less<>> &Missing() const
	{
		return m_missing;
	}

	// Everything on the screen gone, as a scene is torn down.
	void Clear();

  private:
	struct Line
	{
		std::uint64_t id{0};
		std::string key;
		std::string speaker;
		bool caption{false};
		std::vector<SubtitlePart> parts;

		// When each part begins, in seconds of the voice.
		std::vector<double> starts;
		std::size_t part{0};

		// How long the part has been up; how much of the voice has been heard, and of how much.
		double shown{0.0};
		double at{0.0};
		double length{0.0};
		bool playing{false};

		// No longer on the screen, though its sound may play on.
		bool over{false};
		std::optional<glm::dvec3> place;
	};

	struct Film
	{
		std::string path;
		std::string language;
		std::vector<FilmLine> lines;
	};

	void Hear(const SubtitledSound &sound);

	void Advance(Line &line, double seconds);

	Film ReadFilm(std::string_view path) const;

	const Vfs::FileSystem &m_files;
	const StringTable &m_strings;
	bool m_speech{true};
	bool m_captions{false};
	std::vector<Line> m_heard;
	std::map<std::uint64_t, Film> m_films;
	std::vector<Subtitle> m_lines;
	std::set<std::string, std::less<>> m_missing;
};
} // namespace Jettison::Ui
