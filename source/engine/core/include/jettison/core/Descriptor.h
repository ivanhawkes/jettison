#pragma once

#include <cerrno>
#include <cstddef>
#include <string>

namespace Jettison::Core
{
// A file descriptor, closed when this goes; -1 holds none.
class UniqueDescriptor
{
  public:
	UniqueDescriptor() = default;

	explicit UniqueDescriptor(int descriptor) noexcept;

	~UniqueDescriptor();

	UniqueDescriptor(UniqueDescriptor &&other) noexcept;

	UniqueDescriptor &operator=(UniqueDescriptor &&other) noexcept;

	UniqueDescriptor(const UniqueDescriptor &) = delete;

	UniqueDescriptor &operator=(const UniqueDescriptor &) = delete;

	[[nodiscard]] int Get() const noexcept;

	// Gives the descriptor up unclosed, for a caller that closes it itself to learn whether the close
	// failed: on some file systems a write's failure is reported only there.
	[[nodiscard]] int Release() noexcept;

  private:
	int m_descriptor{-1};
};

// What an error number means, errno's by default, as "No such file or directory". Thread safe.
std::string ErrnoText(int error = errno);

// Writes the bytes whole, going on after a short write or a signal (EINTR), and stops at any other
// failure, which it does not report. Async-signal-safe, so a crash handler writes with it.
void WriteAll(int descriptor, const char *bytes, std::size_t count) noexcept;
} // namespace Jettison::Core
