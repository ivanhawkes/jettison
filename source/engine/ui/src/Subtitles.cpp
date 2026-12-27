#include <jettison/ui/Subtitles.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

#include <jettison/core/Bytes.h>
#include <jettison/core/Log.h>
#include <jettison/ui/StringTable.h>
#include <jettison/vfs/FileSystem.h>

namespace Jettison::Ui
{
namespace
{
constexpr Core::Category kSubtitles{"subtitles"};
constexpr std::string_view kSpeakerKeys = "speakers.";

// How near its end a voice last heard must have been to have ended, rather than been cut short: more
// than a slow frame of it.
constexpr double kEndSeconds = 0.25;

// As near as this it is said by the player, or beside them, and from no way.
constexpr double kBesideMetres = 0.5;


// When each part begins: at the voice's own marks, one for each part after the first where it has as
// many, else each at the mark nearest its share of the text; with none, at that share.
std::vector<double> Starts(
    std::span<const SubtitlePart> parts, double length, std::span<const double> marks)
{
	std::vector<double> starts;
	for (std::size_t index = 0; index < parts.size(); ++index)
	{
		double start = parts[index].from * length;
		if (index > 0 && marks.size() == parts.size() - 1)
			start = marks[index - 1];
		else if (index > 0)
		{
			const auto after = std::ranges::upper_bound(marks, starts.back());
			const auto nearest = std::ranges::min_element(
			    after, marks.end(), {}, [start](double mark) { return std::abs(mark - start); });
			if (nearest != marks.end())
				start = *nearest;
		}
		starts.push_back(start);
	}
	return starts;
}


std::optional<glm::vec3> Towards(const std::optional<glm::dvec3> &place, const SubtitleView &view)
{
	if (!place)
		return std::nullopt;
	const glm::dvec3 from = glm::inverse(view.orientation) * (*place - view.position);
	const double distance = glm::length(from);
	const double ahead = -from.z;
	const bool seen = ahead > 0.0 && std::abs(from.x) <= ahead * view.reach.x &&
	                  std::abs(from.y) <= ahead * view.reach.y;
	if (seen || !(distance > kBesideMetres))
		return std::nullopt;
	return glm::vec3{from / distance};
}
} // namespace


std::string VoiceTextKey(std::string_view sound)
{
	return "voice." + std::filesystem::path{sound}.stem().string();
}


Subtitles::Subtitles(const Vfs::FileSystem &files, const StringTable &strings)
    : m_files{files}, m_strings{strings}
{
}


void Subtitles::Show(bool speech, bool captions)
{
	m_speech = speech;
	m_captions = captions;
}


void Subtitles::Clear()
{
	m_heard.clear();
	m_films.clear();
	m_lines.clear();
}


void Subtitles::Hear(const SubtitledSound &sound)
{
	const auto known = std::ranges::find(m_heard, sound.id, &Line::id);
	if (known != m_heard.end())
	{
		known->playing = true;
		known->at = sound.at;
		known->place = sound.place;
		return;
	}
	const std::optional<std::string_view> text = m_strings.Find(sound.key);
	if (!text)
	{
		if (m_missing.insert(sound.key).second)
			Core::Log(Core::Severity::Warning, kSubtitles, "No table has the text '{}'", sound.key);
		return;
	}
	Line line;
	line.id = sound.id;
	line.key = sound.key;
	line.caption = sound.caption;
	line.at = sound.at;
	line.length = sound.length;
	line.playing = true;
	line.place = sound.place;
	try
	{
		line.parts = CutSubtitle(*text);
	}
	catch (const std::runtime_error &error)
	{
		if (m_missing.insert(sound.key).second)
			Core::Log(
			    Core::Severity::Warning, kSubtitles, "The text '{}' is refused: {}", sound.key,
			    error.what());
	}
	if (const auto speaker = m_strings.Find(sound.speaker))
		line.speaker = *speaker;
	else if (!sound.speaker.starts_with(kSpeakerKeys))
		line.speaker = sound.speaker;

	// A loop has no end to keep to, and is over once its name is read.
	if (sound.loops)
		line.length = 0.0;

	// One first heard part of the way through begins there.
	line.starts = Starts(line.parts, line.length, sound.marks);
	while (line.length > 0.0 && line.part + 1 < line.parts.size() &&
	       line.at >= line.starts[line.part + 1])
		++line.part;

	// One said again takes the place of the last, as a step does.
	line.over = line.parts.empty();
	for (Line &last : m_heard)
		last.over = last.over || (last.key == line.key && last.speaker == line.speaker);
	m_heard.push_back(std::move(line));
}


void Subtitles::Advance(Line &line, double seconds)
{
	if (line.over)
		return;
	const bool untimed = line.length <= 0.0;
	if (!line.playing && !untimed && line.at + kEndSeconds >= line.length)
		line.at = std::numeric_limits<double>::infinity();
	line.shown += seconds;
	if (line.shown < line.parts[line.part].readSeconds)
		return;
	const bool last = line.part + 1 == line.parts.size();
	if (!last && (untimed || line.at >= line.starts[line.part + 1]))
	{
		++line.part;
		line.shown = 0.0;
	}
	else
		line.over = !line.playing || (last && untimed);
}


Subtitles::Film Subtitles::ReadFilm(std::string_view path) const
{
	Film film{std::string{path}, m_strings.Language(), {}};
	const std::string stem = std::filesystem::path{path}.replace_extension().generic_string();
	const std::string &language = film.language;
	for (const std::string_view tag :
	     {std::string_view{language}, std::string_view{language}.substr(0, language.find('-')),
	      StringTable::kBaseLanguage})
	{
		const std::string file = std::format("{}.{}.srt", stem, tag);
		const std::optional<Vfs::FileInfo> found = m_files.Find(file);
		if (!found)
			continue;
		try
		{
			// Past the limit it is refused by its size, and no more of it is read than says so.
			const auto bytes = m_files.ReadRangeOf(
			    *found, file, 0, std::min<std::uint64_t>(found->size, kMaxFilmTextBytes + 1));
			if (bytes)
				film.lines = ReadFilmText(file, Core::AsText(*bytes));
		}
		catch (const std::exception &error)
		{
			Core::Log(Core::Severity::Warning, kSubtitles, "{}", error.what());
		}
		break;
	}
	return film;
}


void Subtitles::Update(
    std::span<const SubtitledSound> sounds, std::span<const SubtitledFilm> films,
    const SubtitleView &view, double seconds)
{
	for (Line &line : m_heard)
		line.playing = false;
	for (const SubtitledSound &sound : sounds)
		Hear(sound);
	for (Line &line : m_heard)
		Advance(line, seconds);
	std::erase_if(m_heard, [](const Line &line) { return line.over && !line.playing; });

	m_lines.clear();
	for (const Line &line : m_heard)
		if (!line.over && (line.caption ? m_captions : m_speech))
			m_lines.push_back(
			    {line.speaker, line.parts[line.part].rows, line.caption, Towards(line.place, view)});

	std::erase_if(
	    m_films, [&](const auto &film)
	    { return std::ranges::find(films, film.first, &SubtitledFilm::id) == films.end(); });
	for (const SubtitledFilm &film : films)
	{
		Film &read = m_films[film.id];
		if (read.path != film.path || read.language != m_strings.Language())
			read = ReadFilm(film.path);
		for (const FilmLine &line : read.lines)
		{
			if (!m_speech || film.at < line.from || film.at >= line.to || line.parts.empty())
				continue;
			const double share = (film.at - line.from) / (line.to - line.from);
			const auto next = std::ranges::upper_bound(line.parts, share, {}, &SubtitlePart::from);
			m_lines.push_back({{}, std::prev(next)->rows, false, Towards(film.place, view)});
		}
	}
}
} // namespace Jettison::Ui
