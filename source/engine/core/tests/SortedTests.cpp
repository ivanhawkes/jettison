#include <jettison/core/Sorted.h>

#include <doctest/doctest.h>

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace Jettison::Core;

namespace
{
struct Entry
{
	std::string path;
	int value{0};
};
} // namespace


TEST_CASE("FindSorted: the element equal to the key, or null at either end and between")
{
	const std::vector<int> numbers{2, 4, 6, 8};
	REQUIRE(FindSorted(numbers, 6) != nullptr);
	CHECK(*FindSorted(numbers, 6) == 6);
	CHECK(FindSorted(numbers, 2) == numbers.data());
	CHECK(FindSorted(numbers, 8) == numbers.data() + 3);
	CHECK(FindSorted(numbers, 1) == nullptr);
	CHECK(FindSorted(numbers, 5) == nullptr);
	CHECK(FindSorted(numbers, 9) == nullptr);
	const std::vector<int> none;
	CHECK(FindSorted(none, 1) == nullptr);
}


TEST_CASE("FindSorted: a projection names the sorted field, and a key of another type compares to it")
{
	std::vector<Entry> entries{{"a/b", 1}, {"a/c", 2}, {"d", 3}};
	Entry *found = FindSorted(entries, std::string_view{"a/c"}, &Entry::path);
	REQUIRE(found != nullptr);
	CHECK(found == &entries[1]);
	CHECK(FindSorted(entries, std::string_view{"a"}, &Entry::path) == nullptr);

	// A lambda projection, and a span, which is a range of const elements.
	const std::span<const Entry> view{entries};
	const auto byValue = [](const Entry &entry) { return entry.value; };
	CHECK(FindSorted(view, 3, byValue) == &entries[2]);
}
