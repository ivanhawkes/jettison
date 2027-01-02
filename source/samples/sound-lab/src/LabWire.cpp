#include "LabWire.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <stdexcept>

namespace Jettison::SoundLab
{
namespace
{
constexpr std::size_t kMostRows = 14;

// As many of a long message's bytes as a line has room for; its size says how many there are.
constexpr std::size_t kMostBytes = 32;
constexpr std::uint8_t kTick = 0xF8;
constexpr std::uint8_t kActiveSensing = 0xFE;
} // namespace


void LabWire::Show(bool on)
{
	m_on = on;
	m_first.reset();
	m_rows.clear();
}


void LabWire::Hear(const Input::MidiMessage &message, std::string_view port, bool sent)
{
	if (!m_on || message.bytes.empty() || message.bytes.front() == kTick ||
	    message.bytes.front() == kActiveSensing)
		return;
	if (!m_first)
		m_first = message.at;
	WireRow row{
	    .time = std::format("{:.3f}", std::chrono::duration<double>(message.at - *m_first).count()),
	    .sent = sent,
	    .port = std::string{port},
	    .size = std::to_string(message.bytes.size()),
	    .bytes = {}};
	for (std::size_t index = 0; index < std::min(message.bytes.size(), kMostBytes); ++index)
		row.bytes += std::format("{}{:02X}", index > 0 ? " " : "", message.bytes[index]);
	if (message.bytes.size() > kMostBytes)
		row.bytes += " ...";
	m_rows.push_front(std::move(row));
	if (m_rows.size() > kMostRows)
		m_rows.pop_back();
}


std::vector<std::uint8_t> BytesIn(std::span<const std::string> words)
{
	constexpr int kHexadecimal = 16;
	constexpr std::size_t kLetters = 2;
	std::vector<std::uint8_t> bytes;
	for (const std::string &word : words)
		for (std::size_t at = 0; at < word.size(); at += kLetters)
		{
			std::uint8_t value = 0;
			const char *const pBegin = word.data() + at;
			const char *const pEnd = pBegin + std::min(kLetters, word.size() - at);
			if (pEnd != pBegin + kLetters ||
			    std::from_chars(pBegin, pEnd, value, kHexadecimal).ptr != pEnd)
				throw std::invalid_argument{"takes bytes in hexadecimal, such as F0 41 F7"};
			bytes.push_back(value);
		}
	return bytes;
}
} // namespace Jettison::SoundLab
