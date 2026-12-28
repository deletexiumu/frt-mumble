// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_SPEECHSTREAM_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_SPEECHSTREAM_H_

#include <QtCore/QByteArray>
#include <QtCore/QtGlobal>

#include <deque>
#include <vector>

#include <speex/speex_resampler.h>

namespace LiveTranslate {

/// Cuts the audio of a single speaker into utterances, so that silence is neither transmitted nor paid for.
class SpeechStream {
public:
	struct Result {
		/// An utterance began. Its audio includes a short lead-in, so that the first syllable isn't cut off.
		bool started = false;
		/// The utterance ended after pcm
		bool ended = false;
		/// 16-bit mono audio at the output rate
		QByteArray pcm;
	};

	/// @param outputRate The sample rate of the produced audio in Hz
	/// @param threshold The RMS above which audio is regarded as speech
	/// @param maxUtteranceMs The duration after which an utterance is cut, even without a pause. 0 for no limit.
	SpeechStream(unsigned int outputRate, float threshold, int maxUtteranceMs);
	~SpeechStream();

	SpeechStream(const SpeechStream &) = delete;
	SpeechStream &operator=(const SpeechStream &) = delete;

	Result push(const std::vector< float > &samples, unsigned int sampleRate, qint64 nowMs);
	/// Ends the current utterance if no audio arrived for a while, because the speaker stopped transmitting
	Result poll(qint64 nowMs);

	bool isSpeaking() const;
	qint64 lastAudio() const;

private:
	void processFrame(const float *frame, Result &result);
	void finish(Result &result);

	const unsigned int m_outputRate;
	const float m_threshold;
	const int m_maxUtteranceMs;
	const std::size_t m_frameSize;

	unsigned int m_inputRate         = 0;
	SpeexResamplerState *m_resampler = nullptr;
	std::vector< float > m_pending;
	std::deque< QByteArray > m_leadIn;

	bool m_speaking    = false;
	int m_voicedMs     = 0;
	int m_silentMs     = 0;
	int m_utteranceMs  = 0;
	qint64 m_lastAudio = 0;
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_SPEECHSTREAM_H_
