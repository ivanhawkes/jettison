#include <jettison/core/Descriptor.h>

#include <unistd.h>

#include <system_error>
#include <utility>

namespace Jettison::Core
{
UniqueDescriptor::UniqueDescriptor(int descriptor) noexcept : m_descriptor{descriptor}
{
}


UniqueDescriptor::~UniqueDescriptor()
{
	// The close's failure is not looked at: what it can report is a write's that failed late, and a
	// caller that wrote through the descriptor and must know closes it itself (Release). Linux frees
	// the descriptor even when close fails, so there is nothing to try again.
	if (m_descriptor >= 0)
		(void)::close(m_descriptor);
}


UniqueDescriptor::UniqueDescriptor(UniqueDescriptor &&other) noexcept
    : m_descriptor{std::exchange(other.m_descriptor, -1)}
{
}


UniqueDescriptor &UniqueDescriptor::operator=(UniqueDescriptor &&other) noexcept
{
	std::swap(m_descriptor, other.m_descriptor);
	return *this;
}


int UniqueDescriptor::Get() const noexcept
{
	return m_descriptor;
}


int UniqueDescriptor::Release() noexcept
{
	return std::exchange(m_descriptor, -1);
}


std::string ErrnoText(int error)
{
	return std::generic_category().message(error);
}


bool WriteAll(int descriptor, const char *bytes, std::size_t count) noexcept
{
	while (count > 0)
	{
		const ssize_t wrote = ::write(descriptor, bytes, count);
		if (wrote < 0 && errno == EINTR)
			continue;
		if (wrote <= 0)
			return false;
		bytes += wrote;
		count -= static_cast<std::size_t>(wrote);
	}
	return true;
}
} // namespace Jettison::Core
