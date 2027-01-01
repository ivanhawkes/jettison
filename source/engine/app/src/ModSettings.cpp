#include "ModSettings.h"

#include <cstddef>
#include <exception>
#include <optional>
#include <utility>
#include <vector>

#include <jettison/core/File.h>
#include <jettison/core/Log.h>
#include <jettison/script/ScriptHost.h>

#include "Settings.h"

namespace Jettison::App
{
namespace
{
constexpr Core::Category kModSettings{"settings"};
} // namespace


ModSettings::ModSettings(std::filesystem::path file, Script::ScriptHost &scripts)
    : m_file{std::move(file)}, m_scripts{scripts}, m_written{scripts.SettingsRevision()}
{
	try
	{
		if (const std::optional<std::vector<std::byte>> bytes = Core::TryReadFile(m_file))
			m_scripts.SetSettings(Script::ReadSettings(*bytes));
	}
	catch (const std::exception &error)
	{
		Core::Log(
		    Core::Severity::Warning, kModSettings,
		    "What the mods keep for the player was not read from {}, and they start without it: {}",
		    m_file.string(), error.what());
		m_unread = true;
	}
}


void ModSettings::Update(double seconds)
{
	if (m_scripts.SettingsRevision() == m_written || seconds < m_next)
		return;
	m_next = seconds + kModSettingsWriteSeconds;
	Write();
}


void ModSettings::Write()
{
	const std::uint64_t revision = m_scripts.SettingsRevision();
	if (revision == m_written)
		return;
	try
	{
		if (m_unread)
			KeepUnread(m_file);
		m_unread = false;
		Core::WriteFileDurably(m_file, Script::WriteSettings(m_scripts.Settings()));
		m_written = revision;
		m_toldFailed = false;
	}
	catch (const std::exception &error)
	{
		if (!std::exchange(m_toldFailed, true))
			Core::Log(
			    Core::Severity::Warning, kModSettings,
			    "What the mods keep for the player is not written, and is tried again: {}",
			    error.what());
	}
}
} // namespace Jettison::App
