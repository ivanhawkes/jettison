#pragma once

// While one is alive, a directory listing fails with EIO once it has given an entry, in every thread: a
// directory that cannot be listed to its end. One at a time.
class FailingDirectory
{
  public:
	FailingDirectory();

	~FailingDirectory();

	FailingDirectory(const FailingDirectory &) = delete;

	FailingDirectory &operator=(const FailingDirectory &) = delete;

	// Whether a listing has come as far as the entry after which it fails.
	[[nodiscard]] bool EntryGiven() const;
};
