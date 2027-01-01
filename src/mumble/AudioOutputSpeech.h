// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_AUDIOOUTPUTSPEECH_H_
#define MUMBLE_MUMBLE_AUDIOOUTPUTSPEECH_H_

#include <speex/speex_jitter.h>
#include <speex/speex_resampler.h>

#include <QtCore/QMutex>

#include "AudioOutputBuffer.h"
#include "AudioOutputCache.h"
#include "MumbleProtocol.h"

#include <mutex>
#include <vector>

class ClientUser;
struct OpusDecoder;

class AudioOutputSpeech : public AudioOutputBuffer {
private:
	Q_OBJECT
	Q_DISABLE_COPY(AudioOutputSpeech)
protected:
	static std::mutex s_audioCachesMutex;
	static std::vector< AudioOutputCache > s_audioCaches;

	static void invalidateAudioOutputCache(void *maskedIndex);
	static std::size_t storeAudioOutputCache(const mumble::Protocol::AudioData &audioData);

	unsigned int iAudioBufferSize;
	unsigned int iBufferOffset;
	unsigned int iBufferFilled;
	unsigned int iOutputSize;
	unsigned int iLastConsume;
	unsigned int iFrameSize;
	unsigned int iFrameSizePerChannel;
	unsigned int iSampleRate;
	unsigned int iMixerFreq;
	bool bLastAlive;
	bool bHasTerminator;

	float *fFadeIn;
	float *fFadeOut;
	float *fResamplerBuffer;

	SpeexResamplerState *srs;

	QMutex qmJitter;
	JitterBuffer *jbJitter;
	int iMissCount;

	OpusDecoder *opusState;

	QList< QByteArray > qlFrames;

	/// Length of the audio received so far, in samples per channel at SAMPLE_RATE. Guarded by qmJitter.
	unsigned int m_receivedSamples = 0;
	/// Whether the last packet of the transmission was received. Guarded by qmJitter.
	bool m_receivedLast = false;
	/// Only used by the thread that mixes.
	unsigned int m_dropShorterThan = 0;
	unsigned int m_heldFrames      = 0;
	bool m_dropped                 = false;
	bool m_endTaken                = false;

public:
	mumble::Protocol::audio_context_t m_audioContext;
	mumble::Protocol::AudioCodec m_codec;
	int iMissedFrames;
	ClientUser *p;

	/// Fetch and decode frames from the jitter buffer. Called in mix().
	///
	/// @param frameCount Number of frames to decode. frame means a bundle of one sample from each channel.
	virtual bool prepareSampleBuffer(unsigned int frameCount) Q_DECL_OVERRIDE;

	void addFrameToBuffer(const mumble::Protocol::AudioData &audioData);

	/// Holds the start of the transmission back until @p samples per channel at SAMPLE_RATE have been received, and
	/// drops it if it ends with no more than that; 0 plays it at once. Only takes effect before the first packet is
	/// played.
	void setDropShorterThan(unsigned int samples) { m_dropShorterThan = samples; }
	/// Whether the transmission was dropped for being too short.
	bool wasDropped() const { return m_dropped; }
	/// Once the transmission has ended, gives the length of the audio received, in milliseconds, and whether its last
	/// packet arrived. Returns false if it was already taken.
	bool takeEnd(unsigned int &milliseconds, bool &complete);

	/// @param systemMaxBufferSize maximum number of samples the system audio play back may request each time
	AudioOutputSpeech(ClientUser *, unsigned int freq, mumble::Protocol::AudioCodec codec,
					  unsigned int systemMaxBufferSize);
	~AudioOutputSpeech() Q_DECL_OVERRIDE;
};

#endif // AUDIOOUTPUTSPEECH_H_
