#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <jettison/app/AppArguments.h>
#include <jettison/render/Camera.h>
#include <jettison/render/IRenderer.h>

#include "StepThread.h"

namespace Jettison::Render
{
struct Screenshot;
}

namespace Jettison::App
{
// A tick of a recorded run.
struct RecordTick
{
	// The run's time, in seconds, which its clocks are moved on to.
	double time{0.0};

	// The whole frame it is of, the run's first being 1, which times the --run lines given a frame.
	std::uint64_t frame{1};

	// The frame drawn, for a tick that draws one.
	std::optional<Render::FrameSample> sample;

	// Whether it is before anything is drawn, so that the renderer's own clocks alone move on.
	bool skipped{false};

	// Whether its time is a whole number of steps: a sample within the shutter's is not.
	bool whole{true};

	// Whether the sound of the time up to it is recorded, and whether the recording ends with it.
	bool sounds{false};
	bool last{false};
};

// The ticks of a recorded run in turn (docs/recording.md): whole frames from the run's start, undrawn
// until shortly before the recording, whose picture n is of the time from + n steps. One that is the
// mean of many samples has a tick at that time that draws nothing, and then one a sample, so that what
// falls on a frame, a console line or a cut, is never between two samples of one picture. The times are
// counted and not summed, so a run begun anywhere has them the same.
class RecordTimeline
{
  public:
	// The step in seconds, a frame of the video.
	RecordTimeline(const RecordArguments &recording, double step);

	RecordTick Next();

	std::uint64_t Pictures() const
	{
		return m_end - m_first;
	}

  private:
	double m_step;
	double m_shutter;
	std::uint32_t m_samples;
	bool m_draws;
	std::uint64_t m_first;
	std::uint64_t m_end;

	// The first drawn, before the first recorded.
	std::uint64_t m_lead;
	std::uint64_t m_next{0};

	// The picture whose samples are being drawn, m_next's before, and the next of them; none past the
	// last.
	std::uint32_t m_sample{0};
};

// Writes a run's pictures and sound from one time to another, as they are made: the pictures raw, one
// after another, to a file or a pipe, whose reader the run waits for; the sound to a WAV file of 32-bit
// floats. Each tick, Advance says where the run is to be; a picture drawn before all it shows was in is
// drawn again at the same time, so none is written coarse, left out or written twice.
//
// Throws std::runtime_error for anything not written: a full disk, a pipe closed. What it
// wrote until then is no recording, which the run's failure says.
class Recorder
{
  public:
	Recorder(const RecordArguments &recording, double step);

	// The next tick, or the same again: with nothing drawn while something is loading, or drawn again
	// where the last picture was not kept. A frame that a line of `pending` is due at comes as two: one
	// takes the run to the frame's time and draws nothing, for the lines to run at, and the next, at
	// the same time, is the frame as it would have been. So what a line does is in its own frame's
	// picture however many samples that has, and begins at that frame's time.
	void Advance(bool loading, std::span<const RunCommand> pending = {});

	const RecordTick &Tick() const
	{
		return m_tick;
	}

	// Whether a console line due may run before the next tick: none does while a picture's time stands
	// or between its samples.
	bool TakesLines() const
	{
		return m_kept && m_tick.whole;
	}

	// The run's time to judge a line's by.
	double LinesTime() const;

	// The seconds the tick moves the run on.
	double Seconds() const
	{
		return m_seconds;
	}

	// The frames of sound the tick is of, at the mixer's rate: none lost over the run to rounding.
	std::size_t SoundFrames() const;

	// The tick's sound, SoundFrames of it, interleaved.
	void TakeSound(std::span<const float> interleaved);

	// The view of the tick, whose cuts within the recording are logged, "Cut at <seconds> s", for a
	// script to join its stretches at (docs/recording.md, "In stretches"). One may be told of that is a
	// fast turn. Returns whether one was.
	bool See(const Render::CameraView &view);

	// Whether the tick's sample is waited for as it is drawn, and drawn again for whatever it lacks: in
	// the lead, the first recorded and the first after a cut, which ask for much at once, one drawn
	// again, and every one of a recording told to be careful. Any other is known to have lacked pages
	// of meshes only once it is taken.
	bool Careful() const;

	// Whether the picture drawn is to be kept: whole, wanting nothing, or, with nothing on its way, as
	// whole as it will be. One that was found wanting is told of in the log as it is kept, with what it
	// wanted, and Finish says how many there were.
	bool Keep(std::span<const std::string_view> wants, bool loading);

	// A sample kept, now drawn: its picture is written, if it has one. Throws std::runtime_error for
	// one that wanted pages of meshes after all, before the picture it is in is written: a recording
	// that is careful has none.
	void Take(const Render::TakenSample &taken);

	// Hands the picture to a thread that writes it, taking its pixels and giving back the last one's
	// room: one is written while the next is drawn, and the run waits for that and for no more. What
	// could not be written is thrown by the next call, or by Finish.
	void Write(Render::Screenshot &picture);

	// The files whole and closed. Throws where the run ended before the recording did.
	void Finish();

  private:
	struct Close
	{
		void operator()(std::FILE *pFile) const
		{
			std::fclose(pFile);
		}
	};
	using File = std::unique_ptr<std::FILE, Close>;

	static File Open(const std::filesystem::path &path);

	static void Put(
	    File &file, const std::filesystem::path &path, const void *pData, std::size_t bytes);

	static void Finish(File &file, const std::filesystem::path &path);

	// The samples kept of a part of the recording, those found wanting before they were, how often they
	// were drawn for nothing, and the pictures they are of.
	struct Found
	{
		std::uint64_t samples{0};
		std::uint64_t wanting{0};
		std::uint64_t again{0};
		std::uint64_t pictures{0};
	};

	void Count(bool whole);

	RecordArguments m_recording;
	RecordTimeline m_timeline;
	RecordTick m_tick;
	double m_seconds{0.0};
	bool m_kept{true};

	// The frame whose lines are to run first.
	std::optional<RecordTick> m_held;

	// Whether the tick is the one a whole frame's view is judged at: once its lines have run, and not
	// again as it waits or is drawn again.
	bool m_sees{false};
	int m_tries{0};

	// Of the sample being drawn: how often it was, and what it wanted.
	std::uint64_t m_draws{0};

	// The first of the recording, or after a cut, is still to be kept.
	bool m_afterCut{true};
	std::vector<std::string_view> m_wanted;
	Found m_foundInLead;
	Found m_foundAfter;
	std::optional<std::uint64_t> m_lastWanting;
	File m_pictures;
	File m_sound;
	std::uint64_t m_picturesKept{0};
	std::uint64_t m_picturesWritten{0};
	std::uint64_t m_soundFrames{0};
	std::optional<Render::CameraView> m_seen;
	std::uint32_t m_width{0};
	std::uint32_t m_height{0};

	// The pixels being written, and the thread that writes them, last so that it has ended before the
	// file closes; none for a recording of the sound alone.
	std::vector<std::uint8_t> m_writing;
	std::optional<StepThread> m_writer;
};
} // namespace Jettison::App
