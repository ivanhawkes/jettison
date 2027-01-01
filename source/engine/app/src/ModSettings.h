#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace Jettison::Script
{
class ScriptHost;
}

namespace Jettison::App
{
// The file of what the mods' scripts keep for the player, beside settings.yaml and the mod list. Apart
// from the settings, which a player may edit by hand and send to another: this holds each script's
// bytes.
inline constexpr std::string_view kModSettingsFile = "mod-settings.bin";

// How long what a script changes may wait for the disk, in seconds: a mod that keeps something every
// frame costs one write in that time, and a crash loses no more than it.
inline constexpr double kModSettingsWriteSeconds = 5.0;

// What the mods' scripts keep for the player (Script::ScriptHost::Settings), read from the file as it
// is made and written to it as it changes, whole and durably (Core::WriteFileDurably), so a crash
// leaves the file before it. A file that does not read is reported, and kept aside by the first write,
// as the settings' is.
class ModSettings
{
  public:
	// The host outlives it, and has called no script yet.
	ModSettings(std::filesystem::path file, Script::ScriptHost &scripts);

	// Once a frame, with presentation's seconds: writes what has changed, kModSettingsWriteSeconds
	// after the write before at the soonest.
	void Update(double seconds);

	// Writes what has changed, now: as the run ends. A write that fails is logged, once until one does
	// not, and tried again at the next.
	void Write();

  private:
	std::filesystem::path m_file;
	Script::ScriptHost &m_scripts;
	std::uint64_t m_written{0};
	double m_next{0.0};
	bool m_unread{false};
	bool m_toldFailed{false};
};
} // namespace Jettison::App
