// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

//! C interface to DeepFilterNet3 with the model built in. See include/mumble_deepfilter.h.

use df::tract::{DfParams, DfTract, RuntimeParams};
use ndarray::{ArrayView2, ArrayViewMut2};
use std::panic::{catch_unwind, AssertUnwindSafe};

pub struct MumbleDf {
    model: DfTract,
    /// State of the generator for the quiet noise that stands in for silence
    noise_seed: u32,
    noise: Vec<f32>,
    scratch: Vec<f32>,
}

/// DfTract::process skips frames whose mean square is below this, without updating its buffers. The
/// audio from before such frames would then come out once the input is louder again.
const SILENCE_THRESHOLD: f32 = 1e-7;

/// The STFT window and the look-ahead of DeepFilterNet3 span less than this many frames
const FLUSH_FRAMES: usize = 4;

impl MumbleDf {
    /// Fills self.noise with noise uniform in [-2e-3, 2e-3] (about -60 dBFS), which is loud enough
    /// to be processed and far too quiet to be heard
    fn generate_noise(&mut self) {
        for x in self.noise.iter_mut() {
            self.noise_seed = self.noise_seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            *x = ((self.noise_seed >> 8) as f32 / (1u32 << 24) as f32 - 0.5) * 4e-3;
        }
    }

    /// Processes the generated noise instead of silence and discards the result
    fn process_noise(&mut self) -> bool {
        self.generate_noise();
        let n = self.noise.len();
        let input = ArrayView2::from_shape((1, n), &self.noise[..]).unwrap();
        let output = ArrayViewMut2::from_shape((1, n), &mut self.scratch[..]).unwrap();
        self.model.process(input, output).is_ok()
    }
}

#[no_mangle]
pub extern "C" fn mumble_df_create(atten_lim_db: f32) -> *mut MumbleDf {
    let result = catch_unwind(|| {
        let runtime = RuntimeParams::default_with_ch(1).with_atten_lim(atten_lim_db);
        DfTract::new(DfParams::default(), &runtime).ok()
    });
    match result {
        Ok(Some(model)) => {
            let n = model.hop_size;
            Box::into_raw(Box::new(MumbleDf {
                model,
                noise_seed: 1,
                noise: vec![0.0; n],
                scratch: vec![0.0; n],
            }))
        }
        _ => std::ptr::null_mut(),
    }
}

#[no_mangle]
pub extern "C" fn mumble_df_frame_size(st: *const MumbleDf) -> usize {
    unsafe { st.as_ref() }.map_or(0, |s| s.model.hop_size)
}

#[no_mangle]
pub extern "C" fn mumble_df_set_atten_lim(st: *mut MumbleDf, atten_lim_db: f32) {
    if let Some(s) = unsafe { st.as_mut() } {
        s.model.set_atten_lim(atten_lim_db);
    }
}

/// Pushes the audio that was processed so far out of the model's buffers.
#[no_mangle]
pub extern "C" fn mumble_df_flush(st: *mut MumbleDf) {
    let Some(s) = (unsafe { st.as_mut() }) else {
        return;
    };
    let _ = catch_unwind(AssertUnwindSafe(|| {
        for _ in 0..FLUSH_FRAMES {
            s.process_noise();
        }
    }));
}

#[no_mangle]
pub extern "C" fn mumble_df_process(st: *mut MumbleDf, input: *const f32, output: *mut f32) -> i32 {
    let Some(s) = (unsafe { st.as_mut() }) else {
        return -1;
    };
    let n = s.model.hop_size;
    let input = unsafe { ArrayView2::from_shape_ptr((1, n), input) };
    let mut output = unsafe { ArrayViewMut2::from_shape_ptr((1, n), output) };
    let result = catch_unwind(AssertUnwindSafe(|| {
        let mean_square = input.iter().map(|x| x * x).sum::<f32>() / n as f32;
        if mean_square < SILENCE_THRESHOLD {
            // Keep the buffers moving, so that the audio from before the silence doesn't come out after it
            output.fill(0.0);
            s.process_noise()
        } else {
            s.model.process(input, output).is_ok()
        }
    }));
    match result {
        Ok(true) => 0,
        _ => -1,
    }
}

#[no_mangle]
pub extern "C" fn mumble_df_free(st: *mut MumbleDf) {
    if !st.is_null() {
        drop(unsafe { Box::from_raw(st) });
    }
}
