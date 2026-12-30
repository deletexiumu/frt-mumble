// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayFrameRate.h"

#import <CoreMedia/CoreMedia.h>
#import <QuartzCore/QuartzCore.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <QtCore/QDebug>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

#if !__has_feature(objc_arc)
#	error "This file has to be compiled with automatic reference counting"
#endif

/// The time over which the frames are counted, in seconds
static constexpr CFTimeInterval PERIOD = 1.0;
/// The time to wait after a failure before trying again, in seconds
static constexpr CFTimeInterval RETRY_DELAY = 5.0;
/// The longer side of the recorded pictures in pixels. They have to be large enough for noticing small movements.
static constexpr CGFloat PICTURE_SIZE = 640;
/// The system delivers the same picture up to about three times. If there are more repetitions than that, the game isn't
/// slow but shows a still picture.
static constexpr unsigned int MAXIMUM_REPETITIONS = 4;

static bool isSamePicture(CVPixelBufferRef a, CVPixelBufferRef b) {
	const size_t height = CVPixelBufferGetHeight(a);
	const size_t width  = CVPixelBufferGetWidth(a);
	if (CVPixelBufferGetHeight(b) != height || CVPixelBufferGetWidth(b) != width) {
		return false;
	}

	CVPixelBufferLockBaseAddress(a, kCVPixelBufferLock_ReadOnly);
	CVPixelBufferLockBaseAddress(b, kCVPixelBufferLock_ReadOnly);

	const auto *rowA = static_cast< const std::uint8_t * >(CVPixelBufferGetBaseAddress(a));
	const auto *rowB = static_cast< const std::uint8_t * >(CVPixelBufferGetBaseAddress(b));

	bool isSame = rowA && rowB;
	for (size_t y = 0; isSame && y < height; ++y) {
		// There are four bytes per pixel. The padding at the end of the rows is undefined.
		isSame = std::memcmp(rowA, rowB, width * 4) == 0;
		rowA += CVPixelBufferGetBytesPerRow(a);
		rowB += CVPixelBufferGetBytesPerRow(b);
	}

	CVPixelBufferUnlockBaseAddress(b, kCVPixelBufferLock_ReadOnly);
	CVPixelBufferUnlockBaseAddress(a, kCVPixelBufferLock_ReadOnly);

	return isSame;
}

/// Counts the frames that the system delivers when recording a window. All methods have to be called on the main thread,
/// except for the one that receives the frames.
@interface MUFrameCounter : NSObject < SCStreamOutput, SCStreamDelegate >
- (void)measureWindow:(CGWindowID)window;
- (void)stop;
/// @returns The frame rate or a negative value if it isn't known
- (double)update;
@end

@implementation MUFrameCounter {
	/// All delivered frames. Depending on the game, the system delivers each of its frames more than once.
	std::atomic< unsigned int > m_frames;
	/// The delivered frames that differ from the one before
	std::atomic< unsigned int > m_pictures;
	/// Only used on m_queue
	id m_previousPicture;
	dispatch_queue_t m_queue;
	SCStream *m_stream;
	/// The window to measure or kCGNullWindowID
	CGWindowID m_window;
	/// Whether the frames that are being counted belong to m_window
	BOOL m_isCounting;
	BOOL m_wasStoppedByUser;
	CFTimeInterval m_periodStart;
	CFTimeInterval m_nextAttempt;
	double m_frameRate;
}

- (instancetype)init {
	if ((self = [super init])) {
		m_queue     = dispatch_queue_create("OverlayFrameRate", DISPATCH_QUEUE_SERIAL);
		m_window    = kCGNullWindowID;
		m_frameRate = -1;
	}
	return self;
}

- (void)measureWindow:(CGWindowID)window {
	// The user can end any recording in the menu bar. Respect that until the overlay is shown anew.
	if (window == m_window || m_wasStoppedByUser || CACurrentMediaTime() < m_nextAttempt) {
		return;
	}

	if (!OverlayFrameRate::isPermitted()) {
		OverlayFrameRate::requestPermission();
		m_nextAttempt = CACurrentMediaTime() + RETRY_DELAY;
		return;
	}

	m_window     = window;
	m_isCounting = NO;

	[SCShareableContent
		getShareableContentExcludingDesktopWindows:YES
							   onScreenWindowsOnly:YES
								 completionHandler:^(SCShareableContent *content, NSError *error) {
									 dispatch_async(dispatch_get_main_queue(), ^{
										 [self recordWindow:window from:content error:error];
									 });
								 }];
}

- (void)recordWindow:(CGWindowID)window from:(SCShareableContent *)content error:(NSError *)error {
	if (window != m_window) {
		return;
	}

	SCWindow *target = nil;
	for (SCWindow *candidate in content.windows) {
		if (candidate.windowID == window) {
			target = candidate;
			break;
		}
	}
	if (!target) {
		[self failWithError:error];
		return;
	}

	SCContentFilter *filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:target];

	void (^completion)(NSError *) = ^(NSError *startError) {
		dispatch_async(dispatch_get_main_queue(), ^{
			if (window != self->m_window) {
				return;
			}
			if (startError) {
				[self failWithError:startError];
				return;
			}
			self->m_frames      = 0;
			self->m_pictures    = 0;
			self->m_periodStart = CACurrentMediaTime();
			self->m_isCounting  = YES;
		});
	};

	if (m_stream) {
		[m_stream updateContentFilter:filter completionHandler:completion];
		return;
	}

	// The pictures are only compared with each other, so make them as cheap as possible
	const CGSize size   = target.frame.size;
	const CGFloat scale = PICTURE_SIZE / std::max({ size.width, size.height, 1.0 });

	SCStreamConfiguration *configuration = [[SCStreamConfiguration alloc] init];
	configuration.width                  = static_cast< size_t >(std::max(1L, std::lround(size.width * scale)));
	configuration.height                 = static_cast< size_t >(std::max(1L, std::lround(size.height * scale)));
	configuration.pixelFormat            = kCVPixelFormatType_32BGRA;
	configuration.showsCursor            = NO;
	// One of the pictures is kept for comparing it with the next one
	configuration.queueDepth = 5;
	// Don't limit the frame rate
	configuration.minimumFrameInterval = kCMTimeZero;

	m_stream = [[SCStream alloc] initWithFilter:filter configuration:configuration delegate:self];

	NSError *outputError = nil;
	if (![m_stream addStreamOutput:self
							  type:SCStreamOutputTypeScreen
				sampleHandlerQueue:m_queue
							 error:&outputError]) {
		[self failWithError:outputError];
		return;
	}
	[m_stream startCaptureWithCompletionHandler:completion];
}

- (void)failWithError:(NSError *)error {
	qWarning("OverlayFrameRate: Unable to measure the frame rate: %s",
			 error ? error.localizedDescription.UTF8String : "The window doesn't exist");

	const BOOL wasStoppedByUser = error.code == SCStreamErrorUserStopped;
	[self stop];
	m_wasStoppedByUser = wasStoppedByUser;
	m_nextAttempt      = CACurrentMediaTime() + RETRY_DELAY;
}

- (void)stop {
	SCStream *stream   = m_stream;
	m_stream           = nil;
	m_window           = kCGNullWindowID;
	m_isCounting       = NO;
	m_wasStoppedByUser = NO;
	m_frameRate        = -1;

	[stream stopCaptureWithCompletionHandler:nil];
}

- (double)update {
	const CFTimeInterval elapsed = CACurrentMediaTime() - m_periodStart;
	if (m_isCounting && elapsed >= PERIOD) {
		const unsigned int frames   = m_frames.exchange(0);
		const unsigned int pictures = m_pictures.exchange(0);
		m_periodStart += elapsed;

		// It's impossible to tell how often a still picture is drawn, so stick to the last known frame rate meanwhile
		if (frames <= pictures * MAXIMUM_REPETITIONS) {
			m_frameRate = pictures / elapsed;
		}
	}

	return m_frameRate;
}

- (void)stream:(SCStream *)stream
	didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
				   ofType:(SCStreamOutputType)type {
	NSArray *attachments   = (__bridge NSArray *) CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, false);
	NSNumber *status       = [attachments.firstObject objectForKey:SCStreamFrameInfoStatus];

	// The system also tells when nothing has changed
	CVImageBufferRef picture = CMSampleBufferGetImageBuffer(sampleBuffer);
	if (!picture || !status || status.integerValue != SCFrameStatusComplete) {
		return;
	}

	++m_frames;
	if (!m_previousPicture || !isSamePicture((__bridge CVImageBufferRef) m_previousPicture, picture)) {
		++m_pictures;
	}
	m_previousPicture = (__bridge id) picture;
}

- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error {
	dispatch_async(dispatch_get_main_queue(), ^{
		if (stream == self->m_stream) {
			self->m_stream = nil;
			[self failWithError:error];
		}
	});
}

@end

struct OverlayFrameRate::Private {
	MUFrameCounter *counter = [[MUFrameCounter alloc] init];
};

OverlayFrameRate::OverlayFrameRate() : d(std::make_unique< Private >()) {
}

OverlayFrameRate::~OverlayFrameRate() {
	stop();
}

bool OverlayFrameRate::isPermitted() {
	return CGPreflightScreenCaptureAccess();
}

void OverlayFrameRate::requestPermission() {
	CGRequestScreenCaptureAccess();
}

std::optional< int > OverlayFrameRate::measure(quint32 window) {
	[d->counter measureWindow:window];

	const double frameRate = [d->counter update];

	return frameRate < 0 ? std::nullopt : std::make_optional(static_cast< int >(std::lround(frameRate)));
}

void OverlayFrameRate::stop() {
	[d->counter stop];
}
