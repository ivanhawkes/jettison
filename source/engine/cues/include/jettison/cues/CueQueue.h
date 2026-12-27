#pragma once

#include <entt/entt.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory_resource>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Jettison::Cues
{
// The most values a cue carries.
inline constexpr std::size_t kMaxCueValues = 12;

// A moment, for whoever answers (docs/cues.md): what happened, by a dotted name (foot.left), perhaps
// whom it happened to, the presentation registry's entity, or where, in the frame; and a few named
// values, each a number, a name, or an entity of the simulation's, as a simulation event's field is.
// Held inline, its texts elsewhere: whoever sends one keeps them for the call, and the queue for the
// answers', so an answer that keeps a text copies it.
struct Cue
{
	using Value = std::variant<double, std::string_view, entt::entity>;

	std::string_view name;
	entt::entity entity{entt::null};
	std::optional<glm::dvec3> place{};

	// Adds a value; one past kMaxCueValues is a programming error, and is left out.
	void Add(std::string_view valueName, Value value);

	// The value of that name if it is of that type, or null.
	template <typename T> const T *Get(std::string_view valueName) const
	{
		for (std::size_t index = 0; index < count; ++index)
			if (values[index].first == valueName)
				return std::get_if<T>(&values[index].second);
		return nullptr;
	}

	std::array<std::pair<std::string_view, Value>, kMaxCueValues> values{};
	std::size_t count{0};
};

// The most cues the answers of one Deliver send: past any chain that ends, and soon reached by one that
// does not.
inline constexpr std::size_t kMaxAnswerCues = 1024;

// The cues sent and not yet answered, and who answers them. Main thread only, presentation's alone:
// nothing of it is saved, hashed or sent.
class CueQueue
{
  public:
	using Answer = std::function<void(const Cue &)>;

	CueQueue() = default;

	CueQueue(const CueQueue &) = delete;

	CueQueue &operator=(const CueQueue &) = delete;

	// Copies the cue for the next Deliver, or for this one from an answer; its name is the prefix and
	// its own.
	void Send(const Cue &cue, std::string_view prefix = {});

	// Answers every cue of that name (IsName) or beneath it, as long as the queue lives. Not from an
	// answer.
	void Listen(std::string name, Answer answer);

	// Answers the cues in the order sent, each by its listeners in the order they listened, and then
	// those the answers sent, until none is left or the answers have sent kMaxAnswerCues: the rest are
	// dropped, and the first time is logged. The shell's, once a frame. Not from an answer.
	void Deliver();

	// Each name delivered that nothing listened for, and how many times: a wrong letter, or a moment
	// nobody has answered yet.
	const std::map<std::string, std::uint64_t, std::less<>> &Unanswered() const
	{
		return m_unanswered;
	}

	// Each name listened for that no cue has come under yet, in the order of their names.
	std::vector<std::string_view> Unsent() const;

  private:
	struct Listener
	{
		std::string name;
		Answer answer;
		bool heard{false};
	};

	std::string_view Keep(std::string_view text, std::string_view prefix = {});

	// Room for a frame's names and texts with no allocation; past it, the heap's until the frame ends.
	static constexpr std::size_t kTextBytes = 4096;
	std::array<std::byte, kTextBytes> m_textBytes{};
	std::pmr::monotonic_buffer_resource m_text{m_textBytes.data(), m_textBytes.size()};

	std::vector<Cue> m_waiting;
	std::vector<Listener> m_listeners;
	std::map<std::string, std::uint64_t, std::less<>> m_unanswered;
	std::size_t m_answerCues{0};
	bool m_delivering{false};
	bool m_dropLogged{false};
};
} // namespace Jettison::Cues
