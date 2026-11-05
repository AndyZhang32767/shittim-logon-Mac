// shittim-logon / macos / tools / saver_test.mm
//
// Hosts ShittimLogonSaverView in a plain window and runs its frame loop, so the saver
// can be exercised without locking the machine. ScreenSaverView is an NSView and needs
// only a window and a timer; this drives both the way ScreenSaverEngine does.
//
// Usage: saver_test [seconds] [out.png]

#import <AppKit/AppKit.h>
#import <ScreenSaver/ScreenSaver.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>

#include <cstdio>
#include <cstdlib>

@interface TestWindow : NSWindow
@end
@implementation TestWindow
- (BOOL)canBecomeKeyWindow { return YES; }
@end

int main(int argc, const char *argv[]) {
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];

		const double seconds = argc > 1 ? std::atof(argv[1]) : 3.0;
		const char *outPath = argc > 2 ? argv[2] : nullptr;

		NSRect frame = NSMakeRect(0, 0, 960, 540);
		TestWindow *win = [[TestWindow alloc] initWithContentRect:frame
		                                               styleMask:NSWindowStyleMaskBorderless
		                                                 backing:NSBackingStoreBuffered
		                                                   defer:NO];
		[win setReleasedWhenClosed:NO];

		NSString *saverPath = [@"~/Library/Screen Savers/ShittimLogon.saver" stringByExpandingTildeInPath];
		NSBundle *bundle = [NSBundle bundleWithPath:saverPath];
		if (!bundle) { std::printf("saver bundle not found\n"); return 1; }
		if (![bundle load]) { std::printf("bundle load failed: %s\n", [[bundle description] UTF8String]); return 1; }

		Class cls = [bundle principalClass];
		if (!cls) { std::printf("no principal class\n"); return 1; }
		std::printf("principal class: %s\n", class_getName(cls));

		id view = [[cls alloc] initWithFrame:frame isPreview:NO];
		if (!view) { std::printf("view init failed\n"); return 1; }
		[win setContentView:view];
		[win makeKeyAndOrderFront:nil];
		[win orderFrontRegardless];

		[view startAnimation];
		const NSDate *start = [NSDate date];
		const NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
		int frames = 0;
		while ([end timeIntervalSinceNow] > 0) {
			@autoreleasepool {
				NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny
				                                untilDate:[NSDate dateWithTimeIntervalSinceNow:0.016]
				                                   inMode:NSDefaultRunLoopMode
				                                  dequeue:YES];
				if (e) [NSApp sendEvent:e];
				[view animateOneFrame];
				[view displayIfNeeded];
				[NSApp updateWindows];
				frames++;
			}
		}
		const double elapsed = -[start timeIntervalSinceNow];
		std::printf("frames %d in %.2fs = %.1f fps\n", frames, elapsed, frames / elapsed);

		if (outPath) {
			NSView *content = [win contentView];
			NSBitmapImageRep *rep = [content bitmapImageRepForCachingDisplayInRect:content.bounds];
			[content cacheDisplayInRect:content.bounds toBitmapImageRep:rep];
			NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
			[png writeToFile:[NSString stringWithUTF8String:outPath] atomically:YES];
			std::printf("wrote %s\n", outPath);
		}
		[view stopAnimation];
		std::printf("OK\n");
	}
	return 0;
}
