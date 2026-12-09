#include <jettison/test/LogCapture.h>

#include <jettison/test/Checks.h>

namespace Jettison::Test
{
LogCapture::LogCapture(std::string_view category, Core::Severity least)
    : m_category{category}, m_least{least},
      m_id{Core::AddLogCallback(
          [this](const Core::LogRecord &record)
          {
	          if ((!m_category.empty() && record.category != m_category) || record.severity < m_least)
		          return;
	          const std::scoped_lock lock{m_mutex};
	          m_records.push_back(
	              {record.severity, std::string{record.category}, std::string{record.message},
	               record.location.function_name(), static_cast<unsigned>(record.location.line())});
          })}
{
}


LogCapture::~LogCapture()
{
	Core::RemoveLogCallback(m_id);
}


std::vector<CapturedRecord> LogCapture::Records() const
{
	const std::scoped_lock lock{m_mutex};
	return m_records;
}


std::vector<std::string> LogCapture::Messages() const
{
	const std::scoped_lock lock{m_mutex};
	std::vector<std::string> messages;
	messages.reserve(m_records.size());
	for (const CapturedRecord &record : m_records)
		messages.push_back(record.message);
	return messages;
}


bool LogCapture::Contains(std::string_view text) const
{
	return Test::Contains(Messages(), text);
}


void LogCapture::Clear()
{
	const std::scoped_lock lock{m_mutex};
	m_records.clear();
}
} // namespace Jettison::Test
