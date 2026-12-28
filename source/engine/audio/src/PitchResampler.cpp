#include "PitchResampler.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace Jettison::Audio
{
namespace
{
// miniaudio's resampler, and what it allocates after it in the same block, at the most any type needs.
constexpr std::size_t kStateBytes = (sizeof(ma_linear_resampler) + alignof(std::max_align_t) - 1) /
                                    alignof(std::max_align_t) * alignof(std::max_align_t);


ma_linear_resampler_config LinearOf(const ma_resampler_config &config)
{
	ma_linear_resampler_config linear = ma_linear_resampler_config_init(
	    config.format, config.channels, config.sampleRateIn, config.sampleRateOut);
	linear.lpfOrder = 0;
	return linear;
}


ma_linear_resampler &Of(ma_resampling_backend *pBackend)
{
	return *static_cast<ma_linear_resampler *>(pBackend);
}


const ma_linear_resampler &Of(const ma_resampling_backend *pBackend)
{
	return *static_cast<const ma_linear_resampler *>(pBackend);
}


ma_result OnHeapSize(void * /*unused*/, const ma_resampler_config *pConfig, std::size_t *pBytes)
{
	const ma_linear_resampler_config linear = LinearOf(*pConfig);
	const ma_result result = ma_linear_resampler_get_heap_size(&linear, pBytes);
	*pBytes += kStateBytes;
	return result;
}


ma_result OnInit(
    void * /*unused*/, const ma_resampler_config *pConfig, void *pHeap,
    ma_resampling_backend **ppBackend)
{
	const ma_linear_resampler_config linear = LinearOf(*pConfig);
	*ppBackend = pHeap;
	return ma_linear_resampler_init_preallocated(
	    &linear, static_cast<std::byte *>(pHeap) + kStateBytes,
	    static_cast<ma_linear_resampler *>(pHeap));
}


void OnUninit(
    void * /*unused*/, ma_resampling_backend *pBackend, const ma_allocation_callbacks *pAllocation)
{
	ma_linear_resampler_uninit(&Of(pBackend), pAllocation);
}


// The frames that follow the last two it was given, which are frames -2 and -1.
template <std::size_t kChannels> struct Input
{
	const float *pFrames;
	const float *pBefore;
	const float *pLast;


	const float *At(std::int64_t frame) const
	{
		return frame >= 0 ? pFrames + frame * static_cast<std::int64_t>(kChannels)
		                  : (frame == -1 ? pLast : pBefore);
	}
};


template <std::size_t kChannels>
void Process(
    ma_linear_resampler &state, const float *pIn, ma_uint64 &framesIn, float *pOut,
    ma_uint64 &framesOut)
{
	const Input<kChannels> in{pIn, state.x0.f32, state.x1.f32};
	const ma_uint64 capacity = framesOut;
	const ma_uint32 whole = state.config.sampleRateOut;
	ma_uint64 made = 0;

	// How many frames it has to have been given for the next it makes, and for the last it made.
	ma_uint64 needed = state.inTimeInt;
	ma_uint64 used = 0;
	ma_uint32 past = state.inTimeFrac;
	if (whole == state.config.sampleRateIn && needed == 1 && past == 0)
	{
		// As many out as in, each the one before.
		made = used = std::min(framesIn, capacity);
		if (made > 0)
		{
			std::copy_n(in.pLast, kChannels, pOut);
			std::copy_n(pIn, (made - 1) * kChannels, pOut + kChannels);
			needed = made + 1;
		}
	}
	while (made < capacity && needed <= framesIn)
	{
		const float *pFrom = in.At(static_cast<std::int64_t>(needed) - 2);
		const float *pTo = in.At(static_cast<std::int64_t>(needed) - 1);
		const float share = static_cast<float>(past) / static_cast<float>(whole);
		for (std::size_t channel = 0; channel < kChannels; ++channel)
			pOut[made * kChannels + channel] = pFrom[channel] + (pTo[channel] - pFrom[channel]) * share;
		++made;
		used = needed;
		needed += state.inAdvanceInt;
		past += state.inAdvanceFrac;
		if (past >= whole)
		{
			past -= whole;
			++needed;
		}
	}

	// Stopped short by its input, it has taken all of it towards the next.
	if (made < capacity)
		used = framesIn;
	if (used > 0)
	{
		const float *pLast = in.At(static_cast<std::int64_t>(used) - 1);
		if (used == 1)
			std::copy_n(state.x1.f32, kChannels, state.x0.f32);
		else
			std::copy_n(in.At(static_cast<std::int64_t>(used) - 2), kChannels, state.x0.f32);
		std::copy_n(pLast, kChannels, state.x1.f32);
	}
	state.inTimeInt = static_cast<ma_uint32>(needed - used);
	state.inTimeFrac = past;
	framesIn = used;
	framesOut = made;
}


ma_result OnProcess(
    void * /*unused*/, ma_resampling_backend *pBackend, const void *pIn, ma_uint64 *pFramesIn,
    void *pOut, ma_uint64 *pFramesOut)
{
	ma_linear_resampler &state = Of(pBackend);
	constexpr ma_uint32 kStereo = 2;
	if (state.config.format != ma_format_f32 || state.config.channels > kStereo || pIn == nullptr ||
	    pOut == nullptr || pFramesIn == nullptr || pFramesOut == nullptr)
		return ma_linear_resampler_process_pcm_frames(&state, pIn, pFramesIn, pOut, pFramesOut);
	const auto process = state.config.channels == 1 ? Process<1> : Process<kStereo>;
	process(
	    state, static_cast<const float *>(pIn), *pFramesIn, static_cast<float *>(pOut), *pFramesOut);
	return MA_SUCCESS;
}


ma_result OnSetRate(
    void * /*unused*/, ma_resampling_backend *pBackend, ma_uint32 rateIn, ma_uint32 rateOut)
{
	return ma_linear_resampler_set_rate(&Of(pBackend), rateIn, rateOut);
}


ma_uint64 OnInputLatency(void * /*unused*/, const ma_resampling_backend *pBackend)
{
	return ma_linear_resampler_get_input_latency(&Of(pBackend));
}


ma_uint64 OnOutputLatency(void * /*unused*/, const ma_resampling_backend *pBackend)
{
	return ma_linear_resampler_get_output_latency(&Of(pBackend));
}


ma_result OnRequiredInput(
    void * /*unused*/, const ma_resampling_backend *pBackend, ma_uint64 framesOut, ma_uint64 *pFramesIn)
{
	return ma_linear_resampler_get_required_input_frame_count(&Of(pBackend), framesOut, pFramesIn);
}


ma_result OnExpectedOutput(
    void * /*unused*/, const ma_resampling_backend *pBackend, ma_uint64 framesIn, ma_uint64 *pFramesOut)
{
	return ma_linear_resampler_get_expected_output_frame_count(&Of(pBackend), framesIn, pFramesOut);
}


ma_result OnReset(void * /*unused*/, ma_resampling_backend *pBackend)
{
	return ma_linear_resampler_reset(&Of(pBackend));
}
} // namespace


ma_resampler_config PitchResampler()
{
	// miniaudio takes it by a pointer to what may change, and changes nothing.
	static ma_resampling_backend_vtable table{
	    OnHeapSize,     OnInit,          OnUninit,        OnProcess,        OnSetRate,
	    OnInputLatency, OnOutputLatency, OnRequiredInput, OnExpectedOutput, OnReset};

	// miniaudio fills in the channels and the rates of each sound.
	ma_resampler_config config =
	    ma_resampler_config_init(ma_format_f32, 0, 0, 0, ma_resample_algorithm_custom);
	config.pBackendVTable = &table;
	return config;
}
} // namespace Jettison::Audio
