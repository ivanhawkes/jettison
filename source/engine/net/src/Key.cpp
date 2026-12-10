#include <jettison/net/Key.h>

#include "Seal.h"

namespace Jettison::Net
{
ServerKey GenerateServerKey()
{
	const Seal::KeyPair pair;
	return {Vfs::PackKeyText(pair.publicKey), Vfs::PackKeyText(pair.secretKey)};
}


std::string PublicKeyOf(std::string_view secretKey)
{
	return Vfs::PackKeyText(Seal::KeyPair{secretKey}.publicKey);
}
} // namespace Jettison::Net
