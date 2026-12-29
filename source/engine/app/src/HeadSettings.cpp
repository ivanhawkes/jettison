#include <jettison/app/HeadSettings.h>

#include <algorithm>
#include <cmath>

#include <jettison/core/Config.h>

namespace Jettison::App
{
namespace
{
constexpr std::string_view kHeadSetting = "audio.head";
constexpr std::string_view kSizeSetting = "audio.head_size";
constexpr std::string_view kShadowSetting = "audio.head_shadow";
constexpr double kPercent = 100.0;


float Share(const Core::Config &settings, std::string_view key)
{
	return static_cast<float>(settings.GetNumber(key).value_or(kPercent) / kPercent);
}
} // namespace


Audio::Head SavedHead(const Core::Config &settings)
{
	Audio::Head head;
	if (const std::optional<std::string> name = settings.GetString(kHeadSetting);
	    name && std::ranges::find(Audio::kHeads, *name) != Audio::kHeads.end())
		head.name = *name;
	head.fit = {Share(settings, kSizeSetting), Share(settings, kShadowSetting)};
	return head;
}


void KeepHead(Core::Config &settings, const Audio::Head &head)
{
	settings.Set(kHeadSetting, head.name);
	settings.SetNumber(kSizeSetting, std::round(double{head.fit.size} * kPercent));
	settings.SetNumber(kShadowSetting, std::round(double{head.fit.shadow} * kPercent));
}
} // namespace Jettison::App
