// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_LIVETRANSLATE_AUDIOTAP_H_
#define MUMBLE_MUMBLE_LIVETRANSLATE_AUDIOTAP_H_

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace LiveTranslate {

/// Lock-free queue that carries the decoded audio of every speaker from the audio thread to the main thread. There
/// must be only one producer and one consumer at a time. If the consumer falls behind, new blocks are dropped.
class AudioTap {
public:
	struct Block {
		std::uint32_t session    = 0;
		std::uint32_t sampleRate = 0;
		std::vector< float > samples;
	};

	AudioTap() : m_samples(std::make_unique< std::array< float, CAPACITY > >()) {}

	/// Called on the audio thread. Neither allocates nor blocks.
	///
	/// @param scale Factor that converts the samples to the range from -1 to 1
	template< typename Sample >
	void push(std::uint32_t session, std::uint32_t sampleRate, const Sample *pcm, std::uint32_t frames,
			  std::uint32_t channels, float scale = 1.0f) {
		const std::size_t head = m_headHeader.load(std::memory_order_relaxed);
		if (head - m_tailHeader.load(std::memory_order_acquire) >= HEADERS
			|| m_headSample + frames - m_tailSample.load(std::memory_order_acquire) > CAPACITY) {
			return;
		}

		for (std::uint32_t i = 0; i < frames; ++i) {
			const float first  = static_cast< float >(pcm[i * channels]);
			const float sample = channels == 2 ? 0.5f * (first + static_cast< float >(pcm[i * channels + 1])) : first;
			(*m_samples)[(m_headSample + i) % CAPACITY] = sample * scale;
		}
		m_headSample += frames;

		m_headers[head % HEADERS] = { session, sampleRate, frames };
		m_headHeader.store(head + 1, std::memory_order_release);
	}

	/// Called on the main thread.
	///
	/// @returns Whether a block was available
	bool pop(Block &block) {
		const std::size_t tail = m_tailHeader.load(std::memory_order_relaxed);
		if (tail == m_headHeader.load(std::memory_order_acquire)) {
			return false;
		}

		const Header header = m_headers[tail % HEADERS];
		block.session       = header.session;
		block.sampleRate    = header.sampleRate;
		block.samples.resize(header.frames);

		const std::size_t begin = m_tailSample.load(std::memory_order_relaxed);
		for (std::size_t i = 0; i < header.frames; ++i) {
			block.samples[i] = (*m_samples)[(begin + i) % CAPACITY];
		}

		m_tailSample.store(begin + header.frames, std::memory_order_release);
		m_tailHeader.store(tail + 1, std::memory_order_release);
		return true;
	}

private:
	struct Header {
		std::uint32_t session    = 0;
		std::uint32_t sampleRate = 0;
		std::uint32_t frames     = 0;
	};

	/// About 11 seconds of a single speaker at 48 kHz
	static constexpr std::size_t CAPACITY = 1 << 19;
	static constexpr std::size_t HEADERS  = 1 << 12;

	std::unique_ptr< std::array< float, CAPACITY > > m_samples;
	std::array< Header, HEADERS > m_headers;
	/// Only accessed by the producer
	std::size_t m_headSample = 0;
	std::atomic< std::size_t > m_tailSample{ 0 };
	std::atomic< std::size_t > m_headHeader{ 0 };
	std::atomic< std::size_t > m_tailHeader{ 0 };
};

} // namespace LiveTranslate

#endif // MUMBLE_MUMBLE_LIVETRANSLATE_AUDIOTAP_H_
