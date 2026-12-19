#include "FailingDirectory.h"

#include <dirent.h>
#include <dlfcn.h>

#include <atomic>
#include <cerrno>

namespace
{
std::atomic<bool> g_failAfterEntry{false};
std::atomic<bool> g_entryGiven{false};
} // namespace


FailingDirectory::FailingDirectory()
{
	g_entryGiven = false;
	g_failAfterEntry = true;
}


FailingDirectory::~FailingDirectory()
{
	g_failAfterEntry = false;
}


bool FailingDirectory::EntryGiven() const
{
	return g_entryGiven;
}


// Stands in for the C library's, which it calls, so a directory listing can fail part-way.
extern "C" dirent *readdir(DIR *directory)
{
	using Readdir = dirent *(*)(DIR *);
	static const auto real = reinterpret_cast<Readdir>(dlsym(RTLD_NEXT, "readdir"));
	if (g_failAfterEntry && g_entryGiven)
	{
		errno = EIO;
		return nullptr;
	}
	dirent *entry = real(directory);
	if (g_failAfterEntry && entry != nullptr && entry->d_name[0] != '.')
		g_entryGiven = true;
	return entry;
}
