#include <jettison/net/Token.h>

#include <sodium.h>

#include <stdexcept>

#include <jettison/vfs/Pack.h>

namespace Jettison::Net
{
namespace
{
// A token and its digest are 32 bytes, written as a key is (Vfs::PackKeyText).
static_assert(crypto_generichash_BYTES == Vfs::kPackKeyBytes);
} // namespace


std::string GenerateToken()
{
	if (sodium_init() < 0)
		throw std::runtime_error("net: libsodium did not initialise");
	Vfs::PackKey bytes{};
	randombytes_buf(bytes.data(), bytes.size());
	std::string token = Vfs::PackKeyText(bytes);
	sodium_memzero(bytes.data(), bytes.size());
	return token;
}


std::string DigestToken(std::string_view token)
{
	if (sodium_init() < 0)
		throw std::runtime_error("net: libsodium did not initialise");
	Vfs::PackKey digest{};
	crypto_generichash(
	    reinterpret_cast<unsigned char *>(digest.data()), digest.size(),
	    reinterpret_cast<const unsigned char *>(token.data()), token.size(), nullptr, 0);
	return Vfs::PackKeyText(digest);
}


bool TokenMatches(std::string_view token, std::string_view digest)
{
	const std::string mine = DigestToken(token);
	return digest.size() == mine.size() && sodium_memcmp(mine.data(), digest.data(), mine.size()) == 0;
}
} // namespace Jettison::Net
