#ifndef NDEBUG

#include "ConsoleSocket.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <jettison/core/Log.h>

namespace Jettison::App
{
namespace
{
constexpr Core::Category kShell{"shell"};

// Its owner's to read and write, and no one else's.
constexpr mode_t kOwnerOnly = S_IRUSR | S_IWUSR;

// More than an agent and an editor would have open at once; the next waits in the kernel's queue.
constexpr std::size_t kMostCallers = 16;

// Longer than any line of the console's.
constexpr std::size_t kLongestLine = 4096;


[[noreturn]] void Refuse(const std::filesystem::path &path, std::string_view problem)
{
	throw std::runtime_error(std::format("--listen at {}: {}", path.string(), problem));
}


sockaddr_un AddressOf(const std::filesystem::path &path)
{
	sockaddr_un address{};
	address.sun_family = AF_UNIX;
	if (path.native().size() >= sizeof(address.sun_path))
		Refuse(
		    path, std::format(
		              "a socket's path is under {} bytes; give a nearer --user-dir",
		              sizeof(address.sun_path)));
	std::memcpy(address.sun_path, path.c_str(), path.native().size());
	return address;
}


Core::UniqueDescriptor MakeSocket()
{
	return Core::UniqueDescriptor{socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0)};
}


// Takes away the socket of a run that is gone. Nothing listens at one, so it refuses a connection.
void ClearStale(const std::filesystem::path &path, const sockaddr_un &address)
{
	struct stat there{};
	if (lstat(path.c_str(), &there) != 0)
		return;
	if (!S_ISSOCK(there.st_mode))
		Refuse(path, "there is a file there that is no socket");
	const Core::UniqueDescriptor probe = MakeSocket();
	if (connect(probe.Get(), reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0 ||
	    errno != ECONNREFUSED)
		Refuse(path, "another run listens there");
	unlink(path.c_str());
}
} // namespace


ConsoleSocket::ConsoleSocket(std::filesystem::path path, uid_t user)
    : m_path{std::move(path)}, m_user{user}
{
	const sockaddr_un address = AddressOf(m_path);
	ClearStale(m_path, address);
	m_listener = MakeSocket();

	// The mode before the name: Linux gives the file the socket's own, so there is no moment at which
	// another user could open it.
	if (m_listener.Get() < 0 || fchmod(m_listener.Get(), kOwnerOnly) != 0 ||
	    bind(m_listener.Get(), reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0)
		Refuse(m_path, Core::ErrnoText());
	if (listen(m_listener.Get(), static_cast<int>(kMostCallers)) != 0)
	{
		const std::string problem = Core::ErrnoText();
		unlink(m_path.c_str());
		Refuse(m_path, problem);
	}
	Core::Log(Core::Severity::Info, kShell, "Console lines are taken at {}", m_path.string());
}


ConsoleSocket::~ConsoleSocket()
{
	unlink(m_path.c_str());
}


void ConsoleSocket::Serve(const Answer &answer)
{
	Accept();
	std::erase_if(m_callers, [&](Caller &caller) { return !ServeOne(caller, answer); });
}


void ConsoleSocket::Accept()
{
	while (m_callers.size() < kMostCallers)
	{
		Core::UniqueDescriptor descriptor{
		    accept4(m_listener.Get(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC)};
		if (descriptor.Get() < 0)
			return;
		ucred who{};
		socklen_t size = sizeof(who);
		if (getsockopt(descriptor.Get(), SOL_SOCKET, SO_PEERCRED, &who, &size) != 0 ||
		    who.uid != m_user)
		{
			Core::Log(Core::Severity::Warning, kShell, "A console line from another user was refused");
			continue;
		}
		m_callers.push_back({std::move(descriptor), {}, false});
	}
}


bool ConsoleSocket::ServeOne(Caller &caller, const Answer &answer) const
{
	while (!caller.answered)
	{
		std::array<char, kLongestLine> bytes{};
		const ssize_t count = recv(caller.descriptor.Get(), bytes.data(), bytes.size(), 0);
		if (count < 0)
			return errno == EAGAIN || errno == EINTR;

		// Gone before it ended its line, which may be half of one.
		if (count == 0)
			return false;
		caller.text.append(bytes.data(), static_cast<std::size_t>(count));
		const std::size_t end = caller.text.find('\n');
		if (std::min(end, caller.text.size()) > kLongestLine)
			caller.text = std::format("error\na line is {} bytes at most\n", kLongestLine);
		else if (end != std::string::npos)
			caller.text = answer(caller.text.substr(0, end));
		else
			continue;
		caller.answered = true;
	}
	while (!caller.text.empty())
	{
		const ssize_t sent =
		    send(caller.descriptor.Get(), caller.text.data(), caller.text.size(), MSG_NOSIGNAL);
		if (sent < 0)
			return errno == EAGAIN || errno == EINTR;
		caller.text.erase(0, static_cast<std::size_t>(sent));
	}
	return false;
}
} // namespace Jettison::App

#endif
