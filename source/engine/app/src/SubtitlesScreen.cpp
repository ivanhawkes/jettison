#include "SubtitlesScreen.h"

#include <cmath>
#include <cstdint>
#include <optional>

#include <jettison/audio/AudioSystem.h>
#include <jettison/reflect/Reflect.h>
#include <jettison/render/Camera.h>
#include <jettison/video/Films.h>

namespace Jettison::App
{
namespace
{
// A handle as one number, its generation above its index.
template <typename Handle> std::uint64_t IdOf(Handle handle)
{
	constexpr unsigned kIndexBits = 32;
	return (std::uint64_t{handle.generation} << kIndexBits) | handle.index;
}


std::string_view WayOf(const std::optional<glm::vec3> &towards)
{
	if (!towards)
		return {};
	const float side = std::abs(towards->x);
	const float up = std::abs(towards->y);
	if (towards->z > side && towards->z > up)
		return "behind";
	if (side >= up)
		return towards->x < 0.0f ? "left" : "right";
	return towards->y < 0.0f ? "below" : "above";
}
} // namespace


void RegisterSubtitlesScreenTypes()
{
	static const bool registered = []
	{
		Reflect::RegisterType<SubtitleRow>("Shell.SubtitleRow")
		    .Field<&SubtitleRow::speaker>("speaker")
		    .Field<&SubtitleRow::way>("way")
		    .Field<&SubtitleRow::caption>("caption")
		    .Field<&SubtitleRow::rows>("rows");
		Reflect::RegisterType<SubtitlesScreen>("Shell.SubtitlesScreen")
		    .Field<&SubtitlesScreen::lines>("lines")
		    .Field<&SubtitlesScreen::size>("size")
		    .Field<&SubtitlesScreen::backing>("backing");
		return true;
	}();
	(void)registered;
}


SubtitlesScreen BuildSubtitlesScreen(const Ui::Subtitles &subtitles, const SubtitleSettings &settings)
{
	SubtitlesScreen screen;
	screen.size = settings.size;
	screen.backing = settings.backing;
	for (const Ui::Subtitle &line : subtitles.Lines())
		screen.lines.push_back(
		    {line.speaker, std::string{WayOf(line.towards)}, line.caption, line.rows});
	return screen;
}


void UpdateSubtitles(
    Ui::Subtitles &subtitles, const Audio::AudioSystem *pAudio, const Video::Films *pFilms,
    const Render::CameraView &camera, double aspect, double seconds)
{
	std::vector<Ui::SubtitledSound> sounds;
	const std::vector<Audio::WordedSound> worded =
	    pAudio != nullptr ? pAudio->Worded() : std::vector<Audio::WordedSound>{};
	sounds.reserve(worded.size());
	for (const Audio::WordedSound &sound : worded)
	{
		const std::string &caption = sound.pWords->caption;
		sounds.push_back(
		    {IdOf(sound.source), caption.empty() ? Ui::VoiceTextKey(sound.path) : caption,
		     sound.pWords->speaker, !caption.empty(), sound.loops, sound.at, sound.length, sound.marks,
		     sound.position});
	}
	std::vector<Ui::SubtitledFilm> films;
	const std::vector<Video::FollowedFilm> followed =
	    pFilms != nullptr ? pFilms->Followed() : std::vector<Video::FollowedFilm>{};
	films.reserve(followed.size());
	for (const Video::FollowedFilm &film : followed)
		films.push_back({IdOf(film.film), film.path, film.at, film.position});
	const double extent = Render::TanHalfFov(camera);
	subtitles.Update(
	    sounds, films, {camera.position, camera.orientation, {extent * aspect, extent}}, seconds);
}
} // namespace Jettison::App
