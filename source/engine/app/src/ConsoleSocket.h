#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <sys/types.h>
#include <unistd.h>

#include <jettison/core/Descriptor.h>

namespace Jettison::App
{
// The socket's name in the state directory.
constexpr const char *kConsoleSocketFile = "console.sock";

// The way in to a running game for another program of the same user's: a Unix socket that takes one
// console line a connection, gives back what the line printed and closes. Development builds alone have
// it (Application::Init), and only a run asked to (--listen).
//
// Who may use it is held twice over. The file is its owner's alone to open, in the state directory,
// which is too; and whoever connects is asked of the kernel, and let go unanswered unless it is the
// same user.
class ConsoleSocket
{
  public:
	// What a line printed, for whoever sent it.
	using Answer = std::function<std::string(const std::string &line)>;

	// Throws std::runtime_error where another run listens at the path or it cannot be made; what a run
	// that crashed left there is replaced. The user it answers is this process's own but in a test.
	explicit ConsoleSocket(std::filesystem::path path, uid_t user = geteuid());

	~ConsoleSocket();

	ConsoleSocket(const ConsoleSocket &) = delete;

	ConsoleSocket &operator=(const ConsoleSocket &) = delete;

	// Takes what has come and sends what can go, never waiting: once a frame.
	void Serve(const Answer &answer);

  private:
	struct Caller
	{
		Core::UniqueDescriptor descriptor;
		std::string text;
		bool answered{false};
	};

	void Accept();

	// Whether there is more to do for them.
	bool ServeOne(Caller &caller, const Answer &answer) const;

	std::filesystem::path m_path;
	uid_t m_user;
	Core::UniqueDescriptor m_listener;
	std::vector<Caller> m_callers;
};
} // namespace Jettison::App
