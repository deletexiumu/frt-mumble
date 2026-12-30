// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "OverlayWindow.h"

#include "OverlayExclusion.h"
#include "Global.h"

#import <AppKit/AppKit.h>

#include <libproc.h>
#include <unistd.h>

@interface NSWindow (OverlayWindow)
- (void)_setPreventsActivation:(BOOL)preventsActivation;
@end

/// Windows smaller than this (in device-independent pixels) are assumed to not be the main window of a game
static constexpr int MINIMUM_WIDTH  = 320;
static constexpr int MINIMUM_HEIGHT = 200;

static QString executablePath(pid_t pid) {
	char buffer[PROC_PIDPATHINFO_MAXSIZE];
	const int length = proc_pidpath(pid, buffer, sizeof(buffer));

	return length > 0 ? QString::fromUtf8(buffer, length) : QString();
}

/// @returns The bundle identifier or, for programs that are not part of an application bundle, the executable's path
static QString applicationIdentifier(pid_t pid) {
	NSString *identifier = [[NSRunningApplication runningApplicationWithProcessIdentifier:pid] bundleIdentifier];

	return identifier ? QString::fromNSString(identifier) : executablePath(pid);
}

static bool isGame(pid_t pid) {
	NSURL *url         = [[NSRunningApplication runningApplicationWithProcessIdentifier:pid] bundleURL];
	NSString *category = url ? [[NSBundle bundleWithURL:url] objectForInfoDictionaryKey:@"LSApplicationCategoryType"] : nil;

	// Besides the general category "public.app-category.games", there is one for each genre
	// (e.g. "public.app-category.action-games")
	return category && [category hasSuffix:@"games"];
}

static QStringList ancestorIdentifiers(pid_t pid) {
	QStringList identifiers;

	proc_bsdinfo info;
	while (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == static_cast< int >(sizeof(info))
		   && info.pbi_ppid > 1) {
		pid = static_cast< pid_t >(info.pbi_ppid);
		identifiers << applicationIdentifier(pid);
	}

	return identifiers;
}

static OverlayApplication applicationForProcess(pid_t pid) {
	OverlayApplication application;
	application.identifier = applicationIdentifier(pid);
	application.path       = executablePath(pid);
	application.ancestors  = ancestorIdentifiers(pid);
	application.isGame     = isGame(pid);

	return application;
}

std::optional< OverlayWindow::Target > OverlayWindow::findTarget() {
	@autoreleasepool {
		// The windows are sorted from front to back
		NSArray *windows = [(NSArray *) CGWindowListCopyWindowInfo(
			kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID) autorelease];

		for (NSDictionary *window in windows) {
			const pid_t pid = [[window objectForKey:(NSString *) kCGWindowOwnerPID] intValue];
			const int level = [[window objectForKey:(NSString *) kCGWindowLayer] intValue];

			CGRect bounds;
			if (pid == getpid() || level < 0
				|| !CGRectMakeWithDictionaryRepresentation(
					(CFDictionaryRef) [window objectForKey:(NSString *) kCGWindowBounds], &bounds)
				|| bounds.size.width < MINIMUM_WIDTH || bounds.size.height < MINIMUM_HEIGHT) {
				continue;
			}

			if (!isOverlayAllowed(Global::get().s.os, applicationForProcess(pid))) {
				continue;
			}

			Target target;
			target.geometry = QRectF::fromCGRect(bounds).toRect();
			target.id       = [[window objectForKey:(NSString *) kCGWindowNumber] unsignedIntValue];
			target.level    = level;
			// Don't compare it with the process identifier of the frontmost application. The system reports -1 as the
			// one of some games, for example EVE Online.
			target.isApplicationActive = [[NSRunningApplication runningApplicationWithProcessIdentifier:pid] isActive];

			return target;
		}
	}

	return std::nullopt;
}

void OverlayWindow::placeAbove(QWidget &widget, const Target &target) {
	NSWindow *window = [reinterpret_cast< NSView * >(widget.winId()) window];

	// Clicking into the window must not take the focus away from the game. The window server only gets to know the style
	// of panels that are created with it, which Qt doesn't support.
	[window setStyleMask:[window styleMask] | NSWindowStyleMaskNonactivatingPanel];
	if ([window respondsToSelector:@selector(_setPreventsActivation:)]) {
		[window _setPreventsActivation:YES];
	}

	// The button for moving the overlay is so small that every click would count as pulling at the border of its window
	[window setStyleMask:[window styleMask] & ~NSWindowStyleMaskResizable];

	// Required for being shown next to an application that is in fullscreen mode
	[window setCollectionBehavior:NSWindowCollectionBehaviorCanJoinAllSpaces
								  | NSWindowCollectionBehaviorFullScreenAuxiliary
								  | NSWindowCollectionBehaviorIgnoresCycle];

	if (target.isApplicationActive) {
		// Stay visible when the target window gets raised by clicking into it
		[window setLevel:target.level + 1];
	} else {
		// Windows covering the target window have to cover the overlay as well
		[window setLevel:target.level];
		[window orderWindow:NSWindowAbove relativeTo:static_cast< NSInteger >(target.id)];
	}
}
