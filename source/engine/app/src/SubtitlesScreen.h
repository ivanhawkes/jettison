#pragma once

#include <string>
#include <string_view>
#include <vector>

#include <jettison/ui/Subtitles.h>

#include "DisplayControl.h"

namespace Jettison::Audio
{
class AudioSystem;
}
namespace Jettison::Render
{
struct CameraView;
}
namespace Jettison::Video
{
class Films;
}

namespace Jettison::App
{
// The document a content shows its subtitles by (docs/ui.md, "Subtitles"), over the "subtitles" model,
// which has a SubtitlesScreen as "screen". The engine has none of its own: how they look is a game's.
inline constexpr std::string_view kSubtitlesDocument = "ui/subtitles.rml";

struct SubtitleRow
{
	std::string speaker;

	// Which way it is said from while that is off the screen: left, right, above, below or behind;
	// empty for on it.
	std::string way;
	bool caption{false};
	std::vector<std::string> rows;

	bool operator==(const SubtitleRow &) const = default;
};
struct SubtitlesScreen
{
	std::vector<SubtitleRow> lines;

	// The player's (SubtitleSettings).
	double size{1.0};
	double backing{1.0};

	bool operator==(const SubtitlesScreen &) const = default;
};

void RegisterSubtitlesScreenTypes();

SubtitlesScreen BuildSubtitlesScreen(const Ui::Subtitles &subtitles, const SubtitleSettings &settings);

// The subtitles of what the mixer and the films, either of which may be none, play this frame, seen
// from the camera over a frame of that shape, its width to its height.
void UpdateSubtitles(
    Ui::Subtitles &subtitles, const Audio::AudioSystem *pAudio, const Video::Films *pFilms,
    const Render::CameraView &camera, double aspect, double seconds);
} // namespace Jettison::App
