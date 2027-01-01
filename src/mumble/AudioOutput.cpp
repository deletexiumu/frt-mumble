// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "AudioOutput.h"

#include "AudioInput.h"
#include "AudioOutputSample.h"
#include "AudioOutputSpeech.h"
#include "Channel.h"
#include "ChannelListenerManager.h"
#include "DebugLog.h"
#include "Log.h"
#include "ServerHandler.h"
#include "Timer.h"
#include "User.h"
#include "Utils.h"
#include "VoiceProblemDetector.h"
#include "VoiceRecorder.h"
#include "Global.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <memory>

using namespace mumble;

// Remember that we cannot use static member classes that are not pointers, as the constructor
// for AudioOutputRegistrar() might be called before they are initialized, as the constructor
// is called from global initialization.
// Hence, we allocate upon first call.

QMap< QString, AudioOutputRegistrar * > *AudioOutputRegistrar::qmNew;
QString AudioOutputRegistrar::current = QString();

AudioOutputRegistrar::AudioOutputRegistrar(const QString &n, int p) : name(n), priority(p) {
	qRegisterMetaType< const void * >("const void *");

	if (!qmNew)
		qmNew = new QMap< QString, AudioOutputRegistrar * >();
	qmNew->insert(name, this);
}

AudioOutputRegistrar::~AudioOutputRegistrar() {
	qmNew->remove(name);
}

AudioOutputPtr AudioOutputRegistrar::newFromChoice(QString choice) {
	if (!qmNew)
		return AudioOutputPtr();

	if (!choice.isEmpty() && qmNew->contains(choice)) {
		Global::get().s.qsAudioOutput = choice;
		current                       = choice;
		return AudioOutputPtr(qmNew->value(choice)->create());
	}
	choice = Global::get().s.qsAudioOutput;
	if (qmNew->contains(choice)) {
		current = choice;
		return AudioOutputPtr(qmNew->value(choice)->create());
	}

	AudioOutputRegistrar *r = nullptr;
	for (AudioOutputRegistrar *aor : *qmNew)
		if (!r || (aor->priority > r->priority))
			r = aor;
	if (r) {
		current = r->name;
		return AudioOutputPtr(r->create());
	}
	return AudioOutputPtr();
}

bool AudioOutputRegistrar::canMuteOthers() const {
	return false;
}

bool AudioOutputRegistrar::usesOutputDelay() const {
	return true;
}

bool AudioOutputRegistrar::canExclusive() const {
	return false;
}

AudioOutput::AudioOutput() {
	QObject::connect(this, &AudioOutput::bufferInvalidated, this, [this](const void *buffer) { removeBuffer(buffer); });
}

AudioOutput::~AudioOutput() {
	bRunning = false;
	wait();
	wipe();

	delete[] fSpeakers;
	delete[] fSpeakerVolume;
	delete[] fStereoPanningFactor;
}

void AudioOutput::wipe() {
	QWriteLocker locker(&qrwlOutputs);

	for (AudioOutputBuffer *buffer : qmOutputs) {
		delete buffer;
	}

	qmOutputs.clear();
}

void AudioOutput::addFrameToBuffer(ClientUser *sender, const Protocol::AudioData &audioData) {
	addFrame(sender, audioData, false);
}

void AudioOutput::addFrameFromServer(ClientUser *sender, const Protocol::AudioData &audioData) {
	addFrame(sender, audioData, true);
}

void AudioOutput::addFrame(ClientUser *sender, const Protocol::AudioData &audioData, bool fromServer) {
	if (iChannels == 0) {
		return;
	}

	AudioOutputSpeech *speech = nullptr;
	bool createNew            = false;
	{
		QReadLocker lock(&qrwlOutputs);

		// qmOutputs is a map of users and their AudioOutputSpeech objects, which will be created when audio from that
		// user is received. It also contains AudioOutputSample objects with various other non-speech sounds. This map
		// will be iterated in mix(). After the speech or sample audio is finished, the AudioOutputBuffer object will be
		// removed from this map and deleted.
		//
		// If there is a buffer for the sender, the sender is still alive: users are only deleted after their buffer
		// was removed, which requires the write lock (see removeUser()).
		speech = qobject_cast< AudioOutputSpeech * >(qmOutputs.value(sender));

		createNew = !speech || (speech->m_codec != audioData.usedCodec);

		if (!createNew) {
			speech->addFrameToBuffer(audioData);
		}
	}

	if (createNew) {
		while ((iMixerFreq == 0) && isAlive()) {
			QThread::yieldCurrentThread();
		}

		if (!iMixerFreq) {
			return;
		}

		QWriteLocker lock(&qrwlOutputs);

		if (fromServer && ClientUser::get(audioData.senderSession) != sender) {
			// The user has been removed since the packet arrived and is about to be deleted (or already is). The
			// buffer created here would outlive the user and the audio thread would access the deleted user (which
			// used to crash the client when a user left while talking). Note that only the pointer is compared, the
			// object it points to might be gone already.
			//
			// While we hold the write lock, the main thread can't remove the buffer of the user. If the user is still
			// registered here, ClientUser::remove() hasn't been called yet (it unregisters the user before it removes
			// the buffer) and will remove the buffer created below before the user is deleted.
			return;
		}

		if (speech) {
			removeBuffer(speech, false);
		}

		speech = new AudioOutputSpeech(sender, iMixerFreq, audioData.usedCodec, iBufferSize);
		qmOutputs.replace(sender, speech);

		speech->addFrameToBuffer(audioData);
	}
}

void AudioOutput::removeBuffer(const void *buffer, bool acquireWriteLock) {
	if (!buffer) {
		return;
	}

	// Either this function is asked to obtain a write lock, or
	// the calling scope already holds a **write** lock (which means
	// that attempting to lock for read access will fail, whereas it
	// would work if the calling scope only held a read lock).
	assert(acquireWriteLock || !qrwlOutputs.tryLockForRead(0));
	QWriteLocker locker(acquireWriteLock ? &qrwlOutputs : nullptr);

	for (auto iter = qmOutputs.begin(); iter != qmOutputs.end(); ++iter) {
		if (iter.value() == buffer) {
			delete iter.value();
			qmOutputs.erase(iter);

			break;
		}
	}
}

void AudioOutput::invalidateBuffer(const void *buffer) {
	if (!buffer) {
		return;
	}

	emit bufferInvalidated(buffer);
}

void AudioOutput::removeUser(const ClientUser *user) {
	// Look the buffer up and remove it under the same lock. Otherwise another thread could replace the buffer in
	// between (see addFrame()) and the new one would keep pointing to the user after it has been deleted.
	QWriteLocker locker(&qrwlOutputs);

	auto iter = qmOutputs.find(user);
	while (iter != qmOutputs.end() && iter.key() == user) {
		delete iter.value();
		iter = qmOutputs.erase(iter);
	}
}

void AudioOutput::invalidateToken(const AudioOutputToken &token) {
	invalidateBuffer(token.m_buffer);
}

AudioOutputToken AudioOutput::playSample(const QString &filename, float volume, bool loop) {
	SoundFile *handle = AudioOutputSample::loadSndfile(filename);
	if (!handle)
		return AudioOutputToken();

	Timer t;

	while (!t.isElapsed(std::chrono::seconds(1)) && (iMixerFreq == 0) && isAlive()) {
		QThread::yieldCurrentThread();
	}

	// If we've waited for more than one second, we declare timeout.
	if (t.isElapsed(std::chrono::seconds(1))) {
		qWarning("AudioOutput: playSample() timed out after 1 second: device not ready");
		return AudioOutputToken();
	}

	if (!iMixerFreq)
		return AudioOutputToken();

	QWriteLocker locker(&qrwlOutputs);
	AudioOutputSample *sample = new AudioOutputSample(handle, volume, loop, iMixerFreq, iBufferSize);
	qmOutputs.insert(nullptr, sample);

	return AudioOutputToken(sample);
}

void AudioOutput::initializeMixer(const unsigned int *chanmasks) {
	delete[] fSpeakers;
	delete[] fSpeakerVolume;
	delete[] fStereoPanningFactor;

	fSpeakers            = new float[iChannels * 3];
	fSpeakerVolume       = new float[iChannels];
	fStereoPanningFactor = new float[iChannels * 2];

	memset(fSpeakers, 0, sizeof(float) * iChannels * 3);

	for (unsigned int i = 0; i < iChannels; ++i)
		fSpeakerVolume[i] = 1.0f;

	if (iChannels > 1) {
		for (unsigned int i = 0; i < iChannels; i++) {
			float *s = &fSpeakers[3 * i];

			switch (chanmasks[i]) {
				case SPEAKER_FRONT_LEFT:
					s[0] = -0.5f;
					s[2] = 1.0f;
					break;
				case SPEAKER_FRONT_RIGHT:
					s[0] = 0.5f;
					s[2] = 1.0f;
					break;
				case SPEAKER_FRONT_CENTER:
					s[2] = 1.0f;
					break;
				case SPEAKER_LOW_FREQUENCY:
					break;
				case SPEAKER_BACK_LEFT:
					s[0] = -0.5f;
					s[2] = -1.0f;
					break;
				case SPEAKER_BACK_RIGHT:
					s[0] = 0.5f;
					s[2] = -1.0f;
					break;
				case SPEAKER_FRONT_LEFT_OF_CENTER:
					s[0] = -0.25;
					s[2] = 1.0f;
					break;
				case SPEAKER_FRONT_RIGHT_OF_CENTER:
					s[0] = 0.25;
					s[2] = 1.0f;
					break;
				case SPEAKER_BACK_CENTER:
					s[2] = -1.0f;
					break;
				case SPEAKER_SIDE_LEFT:
					s[0] = -1.0f;
					break;
				case SPEAKER_SIDE_RIGHT:
					s[0] = 1.0f;
					break;
				case SPEAKER_TOP_CENTER:
					s[1] = 1.0f;
					s[2] = 1.0f;
					break;
				case SPEAKER_TOP_FRONT_LEFT:
					s[0] = -0.5f;
					s[1] = 1.0f;
					s[2] = 1.0f;
					break;
				case SPEAKER_TOP_FRONT_CENTER:
					s[1] = 1.0f;
					s[2] = 1.0f;
					break;
				case SPEAKER_TOP_FRONT_RIGHT:
					s[0] = 0.5f;
					s[1] = 1.0f;
					s[2] = 1.0f;
					break;
				case SPEAKER_TOP_BACK_LEFT:
					s[0] = -0.5f;
					s[1] = 1.0f;
					s[2] = -1.0f;
					break;
				case SPEAKER_TOP_BACK_CENTER:
					s[1] = 1.0f;
					s[2] = -1.0f;
					break;
				case SPEAKER_TOP_BACK_RIGHT:
					s[0] = 0.5f;
					s[1] = 1.0f;
					s[2] = -1.0f;
					break;
				default:
					fSpeakerVolume[i] = 0.0f;
					qWarning("AudioOutput: Unknown speaker %d: %08x", i, chanmasks[i]);
					break;
			}
		}
		for (unsigned int i = 0; i < iChannels; i++) {
			float d = sqrtf(fSpeakers[3 * i + 0] * fSpeakers[3 * i + 0] + fSpeakers[3 * i + 1] * fSpeakers[3 * i + 1]
							+ fSpeakers[3 * i + 2] * fSpeakers[3 * i + 2]);
			if (d > 0.0f) {
				fSpeakers[3 * i + 0] /= d;
				fSpeakers[3 * i + 1] /= d;
				fSpeakers[3 * i + 2] /= d;
			}
			float *spf = &fStereoPanningFactor[2 * i];
			spf[0]     = (1.0f - fSpeakers[i * 3 + 0]) / 2.0f;
			spf[1]     = (1.0f + fSpeakers[i * 3 + 0]) / 2.0f;
		}
	} else if (iChannels == 1) {
		fStereoPanningFactor[0] = 0.5;
		fStereoPanningFactor[1] = 0.5;
	}
	iSampleSize =
		static_cast< unsigned int >(iChannels * ((eSampleFormat == SampleFloat) ? sizeof(float) : sizeof(short)));
	qWarning("AudioOutput: Initialized %d channel %d hz mixer", iChannels, iMixerFreq);
}

void AudioOutput::prepareOutputBuffers(unsigned int frameCount, QList< AudioOutputBuffer * > &qlMix,
									   QList< AudioOutputBuffer * > &qlDel) {
	const bool detectProblems = Global::get().s.detectVoiceProblems;
	const bool protectHearing = Global::get().s.hearingProtection;
	const std::int64_t nowUs  = detectProblems ? VoiceProblemDetector::now() : 0;
	const bool filterBursts   = Global::get().s.filterNoiseBursts;
	const NoiseBursts::Clock::time_point now =
		filterBursts ? NoiseBursts::Clock::now() : NoiseBursts::Clock::time_point();
	const unsigned int shortestSpeech =
		static_cast< unsigned int >(NoiseBursts::SHORTEST_SPEECH.count()) * SAMPLE_RATE / 1000;

	if (!protectHearing && m_spikeGuardsHoldAudio) {
		for (auto &entry : m_spikeGuards) {
			entry.second.endOfSpeech();
		}
		m_spikeGuardsHoldAudio = false;
	}

	// Get the users that are currently talking (and are thus serving as an audio source)
	auto it = qmOutputs.constBegin();
	for (int i = 0; i < qmOutputs.count(); i++) {
		const ClientUser *user    = it.key();
		bool isSample             = user == nullptr;
		AudioOutputBuffer *buffer = it.value();

		AudioOutputSpeech *speech = isSample ? nullptr : qobject_cast< AudioOutputSpeech * >(buffer);
		if (speech) {
			const auto tracker   = filterBursts ? m_noiseBursts.find(user->uiSession) : m_noiseBursts.end();
			const bool filtering = tracker != m_noiseBursts.end() && tracker->second.isFiltering(now);
			speech->setDropShorterThan(filtering ? shortestSpeech : 0);
		}

		if (!buffer->prepareSampleBuffer(frameCount)) {
			qlDel.append(buffer);
			if (!isSample) {
				const auto guard = m_spikeGuards.find(user->uiSession);
				if (guard != m_spikeGuards.end()) {
					guard->second.endOfSpeech();
				}
			}
			unsigned int length = 0;
			bool complete       = false;
			// The buffer is removed later on the main thread, until then it ends again in every call
			if (speech && filterBursts && speech->takeEnd(length, complete)) {
				NoiseBursts::Tracker &tracker = m_noiseBursts[user->uiSession];
				const bool wasFiltering       = tracker.isFiltering(now);
				tracker.addTransmission(std::chrono::milliseconds(length), complete, now);
				if (DebugLog::enabled() && speech->wasDropped()) {
					DebugLog::write("talk", QStringLiteral("%1[%2] dropped a burst of %3 ms")
												.arg(user->qsName)
												.arg(user->uiSession)
												.arg(length));
				} else if (DebugLog::enabled() && !wasFiltering && tracker.isFiltering(now)) {
					DebugLog::write("talk", QStringLiteral("%1[%2] sent a burst of %3 ms, dropping their bursts now")
												.arg(user->qsName)
												.arg(user->uiSession)
												.arg(length));
				}
			}
		} else if (isSample || !user->isSilenced()) {
			qlMix.append(buffer);
			const unsigned int channels = buffer->bStereo ? 2 : 1;
			if (detectProblems && !isSample) {
				Global::get().voiceProblemDetector.addAudio(user->uiSession, nowUs, buffer->pfBuffer, frameCount,
															channels, iMixerFreq);
			}
			if (protectHearing && !isSample) {
				// Each call consumes the first frameCount frames, so every sample passes the guard once.
				m_spikeGuards[user->uiSession].process(buffer->pfBuffer, frameCount, channels, iMixerFreq);
				m_spikeGuardsHoldAudio = true;
			}
		}

		++it;
	}
}

bool AudioOutput::mix(void *outbuff, unsigned int frameCount) {
	// A list of buffers that no longer have any audio to play and can thus be deleted
	QList< AudioOutputBuffer * > qlDel;

	bool haveAudio = false;

	{
		QReadLocker lock(&qrwlOutputs);

		// A list of buffers that have audio to contribute
		QList< AudioOutputBuffer * > qlMix;

		const float adjustFactor = std::pow(10.f, -18.f / 20);
		const float mul          = Global::get().s.fVolume;
		const unsigned int nchan = iChannels;
		ServerHandlerPtr sh      = Global::get().sh;
		VoiceRecorderPtr recorder;
		if (sh) {
			recorder = Global::get().sh->recorder;
		}

		bool prioritySpeakerActive = false;

		// Detect whether priority speaker is active.
		for (auto it = qmOutputs.constBegin(); it != qmOutputs.constEnd(); ++it) {
			const ClientUser *user = it.key();
			if (user && user->bPrioritySpeaker && !user->isSilenced()) {
				prioritySpeakerActive = true;
				break;
			}
		}

		prepareOutputBuffers(frameCount, qlMix, qlDel);
		haveAudio = !qlMix.empty();

		if (Global::get().prioritySpeakerActiveOverride) {
			prioritySpeakerActive = true;
		}

		// If the audio backend uses a float-array we can sample and mix the audio sources directly into the output.
		// Otherwise we'll have to use an intermediate buffer which we will convert to an array of shorts later
		static std::vector< float > fOutput;
		fOutput.resize(iChannels * frameCount);
		float *output = (eSampleFormat == SampleFloat) ? reinterpret_cast< float * >(outbuff) : fOutput.data();
		memset(output, 0, sizeof(float) * frameCount * iChannels);

		if (haveAudio) {
			// There are audio sources available -> mix those sources together and feed them into the audio backend
			static std::vector< float > svol;
			svol.resize(iChannels);

			// Initialize recorder if recording is enabled
			std::shared_ptr< float[] > recbuff;
			if (recorder) {
				recbuff = std::make_shared< float[] >(frameCount);
				memset(recbuff.get(), 0, sizeof(float) * frameCount);
				recorder->prepareBufferAdds();
			}

			for (unsigned int i = 0; i < iChannels; ++i)
				svol[i] = mul * fSpeakerVolume[i];

			bool applyListenerAttenuation = Global::get().s.alwaysAttenuateListeners;
			if (!applyListenerAttenuation && Global::get().s.listenerAttenuationFactor != 1) {
				unsigned int selfSession   = Global::get().uiSession;
				const Channel *selfChannel = nullptr;
				bool haveSelf              = false;
				{
					// The main thread deletes the own user when the connection ends
					QReadLocker usersLock(&ClientUser::c_qrwlUsers);
					if (const ClientUser *self = ClientUser::c_qmUsers.value(selfSession)) {
						haveSelf    = true;
						selfChannel = self->cChannel;
					}
				}
				if (haveSelf) {
					// Check if there is at least one user that is currently talking inside the local user's channel. We
					// iterate the static list of talking users rather than iterating users in the current channel as
					// the former is lock-protected and thus none of the accessed user pointers will get deleted while
					// we iterate over them.
					// Note that what we are looking for here are users we are hearing without the aid of a channel
					// listener. The current logic treats audio from linked channels the same as audio from listeners
					// because we don't have a quick (and thread-safe) way of checking whether the given user is in a
					// channel linked to the channel of the current user.
					QReadLocker locker(&ClientUser::c_qrwlTalking);

					auto it = std::find_if(
						ClientUser::c_qlTalking.begin(), ClientUser::c_qlTalking.end(), [&](const ClientUser *user) {
							return user->uiSession != selfSession
								   && (user->tsState == Settings::Whispering || user->tsState == Settings::Shouting
									   || user->cChannel == selfChannel);
						});
					applyListenerAttenuation = it != ClientUser::c_qlTalking.end();
				}
			}

			for (AudioOutputBuffer *buffer : qlMix) {
				// Iterate through all audio sources and mix them together into the output (or the intermediate array)
				float *RESTRICT pfBuffer = buffer->pfBuffer;
				float volumeAdjustment   = 1;

				// Check if the audio source is a user speaking or a sample playback and apply potential volume
				// adjustments
				AudioOutputSpeech *speech = qobject_cast< AudioOutputSpeech * >(buffer);
				AudioOutputSample *sample = qobject_cast< AudioOutputSample * >(buffer);
				ClientUser *user          = nullptr;
				if (speech) {
					user = speech->p;

					volumeAdjustment *= user->getLocalVolumeAdjustments();

					const bool receivingViaListener = speech->m_audioContext == Protocol::AudioContext::LISTEN;

					if (sh && sh->m_version >= Protocol::PROTOBUF_INTRODUCTION_VERSION) {
						// The new protocol supports sending volume adjustments which is used to figure out the correct
						// volume adjustment for listeners on the server. Thus, we only have to apply that here.
						volumeAdjustment *= speech->m_suggestedVolumeAdjustment;
					} else if (user->cChannel
							   && Global::get().channelListenerManager->isListening(Global::get().uiSession,
																					user->cChannel->iId)
							   && (speech->m_audioContext == Protocol::AudioContext::LISTEN)) {
						// We are receiving this audio packet only because we are listening to the channel
						// the speaking user is in. Thus we receive the audio via our "listener proxy".
						// Thus we'll apply the volume adjustment for our listener proxy as well
						volumeAdjustment *=
							Global::get()
								.channelListenerManager
								->getListenerVolumeAdjustment(Global::get().uiSession, user->cChannel->iId)
								.factor;
					}

					if (applyListenerAttenuation && receivingViaListener) {
						volumeAdjustment *= Global::get().s.listenerAttenuationFactor;
					}

					if (prioritySpeakerActive) {
						if (user->tsState != Settings::Whispering && !user->bPrioritySpeaker) {
							volumeAdjustment *= adjustFactor;
						}
					}
				} else if (sample) {
					volumeAdjustment *= sample->getVolume();
				}

				// As the events may cause the output PCM to change, the connection has to be direct in any case
				const int channels = (speech && speech->bStereo) ? 2 : 1;
				// If user != nullptr, then the current audio is considered speech
				assert(channels >= 0);
				emit audioSourceFetched(pfBuffer, frameCount, static_cast< unsigned int >(channels), SAMPLE_RATE,
										static_cast< bool >(user), user);

				// If recording is enabled add the current audio source to the recording buffer
				if (recorder) {
					if (speech) {
						if (speech->bStereo) {
							// Mix down stereo to mono. TODO: stereo record support
							// frame: for a stereo stream, the [LR] pair inside ...[LR]LRLRLR.... is a frame
							for (std::size_t i = 0; i < frameCount; ++i) {
								recbuff.get()[i] +=
									(pfBuffer[2 * i] / 2.0f + pfBuffer[2 * i + 1] / 2.0f) * volumeAdjustment;
							}
						} else {
							for (std::size_t i = 0; i < frameCount; ++i) {
								recbuff.get()[i] += pfBuffer[i] * volumeAdjustment;
							}
						}

						if (!recorder->isInMixDownMode()) {
							recorder->addBuffer(speech->p, recbuff, static_cast< int >(frameCount));
							recbuff = std::make_shared< float[] >(frameCount);
							memset(recbuff.get(), 0, sizeof(float) * frameCount);
						}

						// Don't add the local audio to the real output
						if (qobject_cast< RecordUser * >(speech->p)) {
							continue;
						}
					}
				}

				float maxVolume = 0.0f;

				// Mix the current audio source into the output by adding it to the elements of the output buffer
				// after having applied a volume adjustment
				for (unsigned int s = 0; s < nchan; ++s) {
					const float channelVol = svol[s] * volumeAdjustment;
					maxVolume              = std::max(maxVolume, channelVol);
					float *RESTRICT o      = output + s;
					if (buffer->bStereo) {
						// Linear-panning stereo stream according to the projection of fSpeaker vector on left-right
						// direction.
						// frame: for a stereo stream, the [LR] pair inside ...[LR]LRLRLR.... is a frame
						for (unsigned int i = 0; i < frameCount; ++i)
							o[i * nchan] += (pfBuffer[2 * i] * fStereoPanningFactor[2 * s + 0]
											 + pfBuffer[2 * i + 1] * fStereoPanningFactor[2 * s + 1])
											* channelVol;
					} else {
						for (unsigned int i = 0; i < frameCount; ++i)
							o[i * nchan] += pfBuffer[i] * channelVol;
					}
				}

				if (user) {
					user->volumeMute = maxVolume < 0.01f;
				}
			}

			if (recorder && recorder->isInMixDownMode()) {
				recorder->addBuffer(nullptr, recbuff, static_cast< int >(frameCount));
			}
		}

		if (haveAudio && Global::get().s.hearingProtection) {
			const float limitDb = static_cast< float >(std::clamp(Global::get().s.hearingProtectionLimit, -30, 0));
			m_outputLimiter.process(output, frameCount, nchan, iMixerFreq, std::pow(10.0f, limitDb / 20.0f));
		} else {
			// Otherwise the delayed end of the last sound would be played before the next one
			m_outputLimiter.reset();
		}

		if (haveAudio) {
			// Clip the output audio
			if (eSampleFormat == SampleFloat)
				for (unsigned int i = 0; i < frameCount * iChannels; i++)
					output[i] = qBound(-1.0f, output[i], 1.0f);
			else
				// Also convert the intermediate float array into an array of shorts before writing it to the outbuff
				for (unsigned int i = 0; i < frameCount * iChannels; i++)
					reinterpret_cast< short * >(outbuff)[i] =
						static_cast< short >(qBound(-32768.f, (output[i] * 32768.f), 32767.f));
		}
	}

	// Delete all AudioOutputBuffer that no longer provide any new audio
	// Note: invalidateBuffer does not dereference the passed pointers, which is
	// why it is safe to pass these pointers around while no longer holding
	// the qrwlOutputs lock.
	for (AudioOutputBuffer *buffer : qlDel) {
		invalidateBuffer(buffer);
	}

	// Return whether data has been written to the outbuff
	return haveAudio;
}

bool AudioOutput::isAlive() const {
	return isRunning();
}

unsigned int AudioOutput::getMixerFreq() const {
	return iMixerFreq;
}

void AudioOutput::setBufferSize(unsigned int bufferSize) {
	iBufferSize = bufferSize;
}
