#include "Texture.h"

// Never run: what it links is the code that makes a picture's KTX 2, whose hash the cook's record names
// (CMakeLists.txt).
int main()
{
	return Jettison::Cook::EncodeTexture({}, {}, {}, {}).empty() ? 1 : 0;
}
