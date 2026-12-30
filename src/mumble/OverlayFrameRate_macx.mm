// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayFrameRate.h"

#import <CoreMedia/CoreMedia.h>
#import <QuartzCore/QuartzCore.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <QtCore/QDebug>

#include <atomic>
#include <cmath>

#if !__has_feature(objc_arc)
#	error "This file has to be compiled with automatic reference counting"
#endif

/// The time over which the frames are counted, in seconds
static constexpr CFTimeInterval PERIOD = 1.0;
/// The time to wait after a failure before trying again, in seconds
static constexpr CFTimeInterval RETRY_DELAY = 5.0;

/// Counts the frames that the system delivers when recording a window. All methods have to be called on the main thread,
/// except for the one that receives the frames.
@interface MUFrameCounter : NSObject < SCStreamOutput, SCStreamDelegate >
- (void)measureWindow:(CGWindowID)window;
- (void)stop;
/// @returns The frame rate or a negative value if it isn't known
- (double)update;
@end

@implementation MUFrameCounter {
	std::atomic< unsigned int > m_frames;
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
			self->m_periodStart = CACurrentMediaTime();
			self->m_isCounting  = YES;
		});
	};

	if (m_stream) {
		[m_stream updateContentFilter:filter completionHandler:completion];
		return;
	}

	// Only the number of frames matters, so make them as cheap as possible
	SCStreamConfiguration *configuration = [[SCStreamConfiguration alloc] init];
	configuration.width                  = 16;
	configuration.height                 = 16;
	configuration.showsCursor            = NO;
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
		m_frameRate = m_frames.exchange(0) / elapsed;
		m_periodStart += elapsed;
	}

	return m_frameRate;
}

- (void)stream:(SCStream *)stream
	didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
				   ofType:(SCStreamOutputType)type {
	NSArray *attachments   = (__bridge NSArray *) CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, false);
	NSNumber *status       = [attachments.firstObject objectForKey:SCStreamFrameInfoStatus];

	// The system also tells when nothing has changed
	if (status && status.integerValue == SCFrameStatusComplete) {
		++m_frames;
	}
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
