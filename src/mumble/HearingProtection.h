// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_HEARINGPROTECTION_H_
#define MUMBLE_MUMBLE_HEARINGPROTECTION_H_

#include <cstddef>
#include <cstdint>
#include <vector>

/// Keeps sudden loud sounds from reaching the ears at full strength while they happen.
///
/// Both classes are peak limiters with a look-ahead of LOOKAHEAD_SECONDS: the audio leaves that much later, so that the
/// gain can be lowered smoothly before a loud sample is played instead of within its wave, which would distort the
/// sound.
namespace HearingProtection {

/// How much later the audio leaves the limiters.
constexpr float LOOKAHEAD_SECONDS = 0.002f;

/// Delays interleaved audio by LOOKAHEAD_SECONDS and applies a gain that is never above the one each sample needs and
/// changes smoothly. Shared by both limiters.
class LookAheadGain {
public:
	/// Stores @p frame, whose samples need a gain of at most @p needed, and replaces it with the frame from
	/// LOOKAHEAD_SECONDS earlier, multiplied by its gain. Returns that gain.
	float process(float *frame, float needed);
	/// Prepares for the given format; a change drops the delayed audio.
	void setFormat(unsigned int sampleRate, unsigned int channels);
	/// Drops the delayed audio and the current gain reduction.
	void reset();
	/// The delay in frames.
	unsigned int delayFrames() const { return m_delayFrames; }

private:
	/// Returns the lowest gain needed by the last m_delayFrames + 1 frames, including @p needed of the newest one.
	float windowMinimum(float needed);

	unsigned int m_sampleRate  = 0;
	unsigned int m_channels    = 0;
	unsigned int m_delayFrames = 0;
	unsigned int m_holdSamples = 0;
	float m_release            = 0.0f;

	/// The lowest gain needed by the frames from the delayed to the newest one, as a queue of rising gains with the
	/// times they were needed.
	std::vector< float > m_minGains;
	std::vector< std::uint64_t > m_minTimes;
	std::size_t m_minFront = 0;
	std::size_t m_minCount = 0;
	std::uint64_t m_time   = 0;

	/// The gain the newest frames need, held and then released slowly.
	float m_held            = 1.0f;
	unsigned int m_holdLeft = 0;
	/// The last m_delayFrames held gains and their sum, whose mean is the applied gain.
	std::vector< float > m_gains;
	double m_gainSum = 0.0;
	std::vector< float > m_frames;
	unsigned int m_position = 0;
};

/// Follows the level a speaker usually reaches: the value that 80 % of the levels while they speak stay below.
class UsualLevel {
public:
	explicit UsualLevel(float initialDb) : m_initialDb(initialDb), m_db(initialDb) {}

	/// Takes the level of the last 10 ms; levels more than @p marginDb above the usual one move it only a little, so
	/// that a loud noise of some seconds hardly changes it.
	void update(float levelDb, float marginDb);
	void reset() { m_db = m_initialDb; }
	float db() const { return m_db; }

private:
	float m_initialDb;
	float m_db;
};

/// Limits the audio of one speaker to a little above the level they usually speak at, so that a knock on their
/// microphone, a shout, clipping or feedback is pressed down to the level of their speech.
///
/// Both the peaks and the loudness (RMS over about 50 ms) are limited: the peaks catch short knocks at once, the
/// loudness catches sounds whose peaks are no higher than those of speech but which are much louder, like feedback
/// or clipping.
class SpikeGuard {
public:
	/// How far above their usual peaks a speaker may get, in dB.
	static constexpr float PEAK_MARGIN_DB = 7.0f;
	/// How far above their usual loudness a speaker may get, in dB.
	static constexpr float LOUDNESS_MARGIN_DB = 5.0f;
	/// The usual levels assumed for a speaker that hasn't been heard yet, in dBFS.
	static constexpr float INITIAL_PEAK_DB     = -12.0f;
	static constexpr float INITIAL_LOUDNESS_DB = -18.0f;

	/// Processes interleaved samples in place; they come out delayed by LOOKAHEAD_SECONDS.
	void process(float *samples, unsigned int frames, unsigned int channels, unsigned int sampleRate);
	/// Drops the delayed audio when the speaker stops, but keeps their usual levels.
	void endOfSpeech();
	void reset();

	/// The peak level the speaker usually reaches, in dBFS.
	float usualPeakDb() const { return m_usualPeak.db(); }
	/// The loudness the speaker usually reaches, in dBFS.
	float usualLoudnessDb() const { return m_usualLoudness.db(); }
	/// The gain applied to the last sample.
	float lastGain() const { return m_lastGain; }
	/// The delay in frames at the current sample rate.
	unsigned int delayFrames() const { return m_gain.delayFrames(); }

private:
	LookAheadGain m_gain;
	UsualLevel m_usualPeak     = UsualLevel(INITIAL_PEAK_DB);
	UsualLevel m_usualLoudness = UsualLevel(INITIAL_LOUDNESS_DB);
	float m_meanSquare         = 0.0f;
	float m_blockPeak          = 0.0f;
	unsigned int m_blockFilled = 0;
	float m_lastGain           = 1.0f;
};

/// Keeps the mixed output below a fixed level.
class OutputLimiter {
public:
	/// Processes interleaved samples in place; no sample leaves above @p ceiling (linear, 0 to 1). They come out
	/// delayed by LOOKAHEAD_SECONDS.
	void process(float *samples, unsigned int frames, unsigned int channels, unsigned int sampleRate, float ceiling);
	void reset();
	float lastGain() const { return m_lastGain; }
	/// The delay in frames at the current sample rate.
	unsigned int delayFrames() const { return m_gain.delayFrames(); }

private:
	LookAheadGain m_gain;
	float m_lastGain = 1.0f;
};

} // namespace HearingProtection

#endif // MUMBLE_MUMBLE_HEARINGPROTECTION_H_
