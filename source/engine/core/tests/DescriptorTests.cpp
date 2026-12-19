#include <jettison/core/Descriptor.h>

#include <doctest/doctest.h>

#include <fcntl.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <string>
#include <utility>

using namespace Jettison::Core;

namespace
{
bool IsOpen(int descriptor)
{
	return ::fcntl(descriptor, F_GETFD) != -1;
}
} // namespace


TEST_CASE("Descriptor: one is closed when its owner goes, or given up unclosed, and moves")
{
	std::array<int, 2> ends{};
	REQUIRE(::pipe(ends.data()) == 0);
	{
		const UniqueDescriptor reader{ends[0]};
		CHECK(reader.Get() == ends[0]);
	}
	CHECK_FALSE(IsOpen(ends[0]));

	UniqueDescriptor writer{ends[1]};
	UniqueDescriptor moved{std::move(writer)};
	CHECK(moved.Get() == ends[1]);
	const int released = moved.Release();
	CHECK(released == ends[1]);
	CHECK(moved.Get() == -1);
	CHECK(IsOpen(released));
	::close(released);

	CHECK(UniqueDescriptor{}.Get() == -1);
}


TEST_CASE("Descriptor: an error number reads as its text, errno's by default")
{
	CHECK(ErrnoText(ENOENT) == "No such file or directory");
	errno = EACCES;
	CHECK(ErrnoText() == "Permission denied");
}


TEST_CASE("Descriptor: WriteAll writes every byte, and says when it could not")
{
	std::array<int, 2> ends{};
	REQUIRE(::pipe(ends.data()) == 0);
	const UniqueDescriptor reader{ends[0]};
	{
		const UniqueDescriptor writer{ends[1]};
		const std::string text = "the whole of it";
		CHECK(WriteAll(writer.Get(), text.data(), text.size()));
	}
	std::array<char, 64> read{};
	const ssize_t count = ::read(reader.Get(), read.data(), read.size());
	CHECK(std::string(read.data(), static_cast<std::size_t>(count)) == "the whole of it");

	CHECK_FALSE(WriteAll(-1, "lost", 4));
}
