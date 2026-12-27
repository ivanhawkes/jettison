#include <jettison/cues/CueQueue.h>

#include <algorithm>

#include <jettison/core/Assert.h>
#include <jettison/core/Log.h>
#include <jettison/cues/Tags.h>

namespace Jettison::Cues
{
namespace
{
constexpr Core::Category kCues{"cues"};
}


void Cue::Add(std::string_view valueName, Value value)
{
	JETTISON_ASSERT(count < kMaxCueValues);
	if (count < kMaxCueValues)
		values[count++] = {valueName, value};
}


void CueQueue::Send(const Cue &cue, std::string_view prefix)
{
	if (m_delivering && ++m_answerCues > kMaxAnswerCues)
	{
		if (!m_dropLogged)
			Core::Log(
			    Core::Severity::Warning, kCues,
			    "Answers sent over {} cues in a frame, and '{}{}' and what follows are dropped: an "
			    "answer that sends what it answers?",
			    kMaxAnswerCues, prefix, cue.name);
		m_dropLogged = true;
		return;
	}
	Cue &kept = m_waiting.emplace_back(cue);
	kept.name = Keep(cue.name, prefix);
	for (std::size_t index = 0; index < kept.count; ++index)
	{
		auto &[name, value] = kept.values[index];
		name = Keep(name);
		if (auto *pText = std::get_if<std::string_view>(&value))
			*pText = Keep(*pText);
	}
}


std::string_view CueQueue::Keep(std::string_view text, std::string_view prefix)
{
	const std::size_t size = prefix.size() + text.size();
	if (size == 0)
		return {};
	auto *pText = static_cast<char *>(m_text.allocate(size, alignof(char)));
	std::ranges::copy(text, std::ranges::copy(prefix, pText).out);
	return {pText, size};
}


void CueQueue::Listen(std::string name, Answer answer)
{
	JETTISON_ASSERT(IsName(name));
	JETTISON_ASSERT(!m_delivering);
	m_listeners.push_back({std::move(name), std::move(answer)});
}


void CueQueue::Deliver()
{
	JETTISON_ASSERT(!m_delivering);
	if (m_waiting.empty())
		return;
	m_delivering = true;
	m_answerCues = 0;
	for (std::size_t index = 0; index < m_waiting.size(); ++index)
	{
		// A copy: an answer that sends moves the ones waiting.
		const Cue cue = m_waiting[index];
		bool answered = false;
		for (Listener &listener : m_listeners)
			if (IsUnder(cue.name, listener.name))
			{
				answered = listener.heard = true;
				listener.answer(cue);
			}
		if (answered)
			continue;
		if (const auto found = m_unanswered.find(cue.name); found != m_unanswered.end())
			++found->second;
		else
			m_unanswered.emplace(cue.name, 1);
	}
	m_waiting.clear();
	m_text.release();
	m_delivering = false;
}


std::vector<std::string_view> CueQueue::Unsent() const
{
	std::vector<std::string_view> names;
	for (const Listener &listener : m_listeners)
		if (!listener.heard)
			names.emplace_back(listener.name);
	std::ranges::sort(names);
	names.erase(std::ranges::unique(names).begin(), names.end());
	return names;
}
} // namespace Jettison::Cues
