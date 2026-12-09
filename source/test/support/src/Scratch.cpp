#include <jettison/test/Scratch.h>

#include <unistd.h>

#include <format>
#include <fstream>
#include <ios>
#include <stdexcept>
#include <string>
#include <system_error>

#include <jettison/core/Bytes.h>

namespace Jettison::Test
{
Scratch::Scratch(std::string_view name)
    : m_directory{
          std::filesystem::temp_directory_path() / std::format("jettison-{}-{}", name, ::getpid())}
{
	std::filesystem::remove_all(m_directory);
	std::filesystem::create_directories(m_directory);
}


Scratch::~Scratch()
{
	std::error_code error;
	std::filesystem::remove_all(m_directory, error);
}


const std::filesystem::path &Scratch::Directory() const
{
	return m_directory;
}


std::filesystem::path Scratch::Path(const std::filesystem::path &relative) const
{
	return m_directory / relative;
}


std::filesystem::path Scratch::Put(
    const std::filesystem::path &relative, std::string_view contents) const
{
	return Put(relative, Core::AsBytes(contents));
}


std::filesystem::path Scratch::Put(
    const std::filesystem::path &relative, std::span<const std::byte> bytes) const
{
	const std::filesystem::path file = m_directory / relative;
	std::filesystem::create_directories(file.parent_path());
	std::ofstream out{file, std::ios::binary | std::ios::trunc};
	out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	if (!out.flush())
		throw std::runtime_error{std::format("{} could not be written", file.string())};
	return file;
}


void Scratch::Remove(const std::filesystem::path &relative) const
{
	std::filesystem::remove(m_directory / relative);
}
} // namespace Jettison::Test
