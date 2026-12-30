// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_HEARINGPROTECTION_H_
#define MUMBLE_MUMBLE_HEARINGPROTECTION_H_

/// Keeps sudden loud sounds from reaching the ears at full strength while they happen, without adding delay.
///
/// Both classes are peak limiters without look-ahead: the level follower jumps to a louder sample at once, so the gain
/// is already lowered for the very sample that is too loud, and it recovers slowly afterwards.
namespace HearingProtection {

/// Level and gain follower shared by both limiters.
class PeakFollower {
public:
	/// Returns the gain that brings the given peak down to @p limit (1 if it is below).
	float gain(float peak, float limit);
	void setSampleRate(unsigned int sampleRate);
	void reset();

private:
	float m_envelope           = 0.0f;
	unsigned int m_holdLeft    = 0;
	unsigned int m_holdSamples = 480;
	float m_release            = 0.0f;
	unsigned int m_sampleRate  = 0;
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

	/// Processes interleaved samples in place.
	void process(float *samples, unsigned int frames, unsigned int channels, unsigned int sampleRate);
	void reset();

	/// The peak level the speaker usually reaches, in dBFS.
	float usualPeakDb() const { return m_usualPeak.db(); }
	/// The loudness the speaker usually reaches, in dBFS.
	float usualLoudnessDb() const { return m_usualLoudness.db(); }
	/// The gain applied to the last sample.
	float lastGain() const { return m_lastGain; }

private:
	PeakFollower m_follower;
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
	/// Processes interleaved samples in place; no sample leaves above @p ceiling (linear, 0 to 1).
	void process(float *samples, unsigned int frames, unsigned int channels, unsigned int sampleRate, float ceiling);
	void reset();
	float lastGain() const { return m_lastGain; }

private:
	PeakFollower m_follower;
	float m_lastGain = 1.0f;
};

} // namespace HearingProtection

#endif // MUMBLE_MUMBLE_HEARINGPROTECTION_H_
