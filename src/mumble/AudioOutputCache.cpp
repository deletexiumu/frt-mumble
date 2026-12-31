// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "AudioOutputCache.h"

#include <cstring>
#include <span>

using namespace mumble;

AudioOutputCache::AudioOutputCache(std::size_t initialCapacity) {
	m_audioData.reserve(initialCapacity);
}

std::span< const Protocol::byte > AudioOutputCache::getAudioData() const {
	return m_audioData;
}

bool AudioOutputCache::isLastFrame() const {
	return m_isLastFrame;
}

float AudioOutputCache::getVolumeAdjustment() const {
	return m_volumeAdjustment;
}

Protocol::audio_context_t AudioOutputCache::getContext() const {
	return m_audioContext;
}

void AudioOutputCache::setCapacity(std::size_t capacity) {
	m_audioData.reserve(capacity);
}

void AudioOutputCache::loadFrom(const Protocol::AudioData &audioData) {
	// First copy audio data
	m_audioData.clear();
	m_audioData.resize(audioData.payload.size());
	std::memcpy(m_audioData.data(), audioData.payload.data(), audioData.payload.size());

	// Then copy remaining fields (that we care about)
	m_isLastFrame      = audioData.isLastFrame;
	m_volumeAdjustment = audioData.volumeAdjustment.factor;
	m_audioContext     = static_cast< Protocol::audio_context_t >(audioData.targetOrContext);
}

void AudioOutputCache::clear() {
	m_audioData.clear();
}

bool AudioOutputCache::isValid() const {
	return !m_audioData.empty();
}

AudioOutputCache::operator bool() const {
	return isValid();
}
