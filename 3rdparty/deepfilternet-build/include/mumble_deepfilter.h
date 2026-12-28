// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_DEEPFILTER_H_
#define MUMBLE_DEEPFILTER_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/// A DeepFilterNet3 denoiser for 48 kHz mono audio, with the model built in
typedef struct MumbleDf MumbleDf;

/// Creates a denoiser that attenuates noise by at most the given amount. Returns NULL on failure.
MumbleDf *mumble_df_create(float atten_lim_db);
/// The number of samples that mumble_df_process() takes and returns
size_t mumble_df_frame_size(const MumbleDf *st);
void mumble_df_set_atten_lim(MumbleDf *st, float atten_lim_db);
/// Processes one frame of samples in the range [-1, 1]. input and output must not overlap. Returns 0 on success.
int mumble_df_process(MumbleDf *st, const float *input, float *output);
/// Pushes the audio processed so far out of the denoiser, so that none of it reaches the output any more
void mumble_df_flush(MumbleDf *st);
void mumble_df_free(MumbleDf *st);

#ifdef __cplusplus
}
#endif

#endif // MUMBLE_DEEPFILTER_H_
