#include <jettison/audio/AudioSystem.h>

#include <miniaudio.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "Fuzz.h"

using namespace Jettison;

namespace
{
constexpr std::size_t kFrames = 4096;
} // namespace


extern "C" int LLVMFuzzerInitialize(int * /*argc*/, char *** /*argv*/)
{
	Fuzz::Quiet();
	return 0;
}


// An Ogg file as a game that decodes by the engine's miniaudio has one, no check of ours before it,
// then as the engine plays it. The one target of an imported library's code: a player's own music may
// be anyone's file, and stb_vorbis has had many faults with hostile ones.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *pData, std::size_t size)
{
	static const Fuzz::Scratch scratch{"vorbis"};
	static Audio::AudioSystem audio{scratch.Files(), {.output = Audio::Output::None}};
	static std::vector<float> samples(std::size_t{kFrames} * MA_MAX_CHANNELS);

	ma_decoder decoder;
	ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
	config.encodingFormat = ma_encoding_format_vorbis;
	if (ma_decoder_init_memory(pData, size, &config, &decoder) != MA_SUCCESS)
		return 0;
	ma_uint64 length = 0;
	ma_uint64 read = 0;
	ma_decoder_get_length_in_pcm_frames(&decoder, &length);
	for (const ma_uint64 from :
	     std::to_array<ma_uint64>({0, 1000, length / 2, length - 1, length, length + 5, 17}))
	{
		ma_decoder_seek_to_pcm_frame(&decoder, from);
		for (int count = 0; count < 3; ++count)
		{
			ma_decoder_read_pcm_frames(&decoder, samples.data(), kFrames, &read);

			// Who believes a count past what was asked for reads past their own buffer.
			if (read > kFrames)
				std::abort();
		}
	}
	ma_decoder_uninit(&decoder);

	(void)scratch.Put("fuzz.ogg", Fuzz::Bytes(pData, size));
	const Audio::SourceHandle sound = audio.PlayMusic("fuzz.ogg");
	audio.Mix(std::span{samples}.first(std::size_t{2} * kFrames));
	audio.Stop(sound);
	audio.Update();
	return 0;
}
