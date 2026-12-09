#pragma once

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <jettison/core/Log.h>

namespace Jettison::Test
{
// A record the log gave, its views copied.
struct CapturedRecord
{
	Core::Severity severity;
	std::string category;
	std::string message;
	std::string function;
	unsigned line;
};

// The log's records while it lives, through a log callback: every one, or a category's alone, at the
// severity given or above. Any thread may log into it.
class LogCapture
{
  public:
	explicit LogCapture(std::string_view category = {}, Core::Severity least = Core::Severity::Trace);

	~LogCapture();

	LogCapture(const LogCapture &) = delete;

	LogCapture &operator=(const LogCapture &) = delete;

	std::vector<CapturedRecord> Records() const;

	std::vector<std::string> Messages() const;

	// Whether a message so far holds the text.
	bool Contains(std::string_view text) const;

	// Forgets what it has, and keeps capturing.
	void Clear();

  private:
	std::string m_category;
	Core::Severity m_least;
	mutable std::mutex m_mutex;
	std::vector<CapturedRecord> m_records;
	Core::LogCallbackId m_id;
};
} // namespace Jettison::Test
