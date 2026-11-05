// shittim-logon / macos / tools / saver_shot.mm
//
// Runs ShittimLogonSaverView in an offscreen window and captures what it draws,
// through its own layer contents rather than the window server. `cacheDisplay` cannot
// see a CAMetalLayer drawable (it is not in the window's backing store), and while
// ScreenSaverEngine holds the screen a window-server screenshot shows only the lock
// screen. Reading the layer is the check that works in both cases, the same answer the
// Windows build reached when the console thumbnail channel returned stale frames: ask
// the renderer, not the screen.
//
// Usage: saver_shot <out.png> [seconds]

#import <AppKit/AppKit.h>
#import <ScreenSaver/ScreenSaver.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>

#include "image.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

@interface ShotWindow : NSWindow
@end
@implementation ShotWindow
- (BOOL)canBecomeKeyWindow { return YES; }
@end

int main(int argc, const char *argv[]) {
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];

		const char *outPath = argc > 1 ? argv[1] : "/tmp/saver_shot.png";
		const double seconds = argc > 2 ? std::atof(argv[2]) : 2.0;

		const NSRect frame = NSMakeRect(0, 0, 960, 540);
		ShotWindow *win = [[ShotWindow alloc] initWithContentRect:frame
		                                               styleMask:NSWindowStyleMaskBorderless
		                                                 backing:NSBackingStoreBuffered
		                                                   defer:NO];
		[win setReleasedWhenClosed:NO];

		NSString *path = [@"~/Library/Screen Savers/ShittimLogon.saver" stringByExpandingTildeInPath];
		NSBundle *bundle = [NSBundle bundleWithPath:path];
		if (!bundle || !![bundle load]) { /* loaded below */ }
		NSError *err = nil;
		if (![bundle loadAndReturnError:&err]) {
			std::printf("bundle load failed: %s\n", [[err description] UTF8String]);
			return 1;
		}
		Class cls = [bundle principalClass];
		id view = [[cls alloc] initWithFrame:frame isPreview:NO];
		[win setContentView:view];
		[win makeKeyAndOrderFront:nil];

		[view startAnimation];
		const NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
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
			}
		}

		// Pull the last drawable out of the CAMetalLayer and read it back. The layer
		// is the view's own layer, and its drawable's texture is the frame the saver
		// drew last.
		CALayer *layer = [(NSView *)view layer];
		std::printf("layer: %s\n", class_getName([layer class]));

		bool wrote = false;
		if ([layer isKindOfClass:[CAMetalLayer class]]) {
			CAMetalLayer *ml = (CAMetalLayer *)layer;
			// Draw one more frame synchronously, then read the texture the drawable
			// holds. nextDrawable is what the saver's renderFrame already drew into.
			id<CAMetalDrawable> d = [ml nextDrawable];
			if (d) {
				const int W = (int)d.texture.width, H = (int)d.texture.height;
				std::vector<uint8_t> bgra((size_t)W * H * 4);
				[d.texture getBytes:bgra.data() bytesPerRow:(NSUInteger)W * 4
				        fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
				sl::Image img;
				img.width = W; img.height = H; img.rgba.resize((size_t)W * H * 4);
				for (size_t i = 0; i < img.rgba.size(); i += 4) {
					const unsigned a = bgra[i + 3];
					for (int c = 0; c < 3; c++) {
						const int src = c == 0 ? bgra[i + 2] : c == 1 ? bgra[i + 1] : bgra[i + 0];
						const int over = a ? (int)src * 255 / (int)a : 0;
						img.rgba[i + c] = (uint8_t)(over > 255 ? 255 : over);
					}
					img.rgba[i + 3] = (uint8_t)a;
				}
				sl::savePng(img, outPath);
				std::printf("wrote %s (%dx%d)\n", outPath, W, H);
				wrote = true;
			}
		}

		[view stopAnimation];
		if (!wrote) { std::printf("could not read a drawable\n"); return 1; }
	}
	return 0;
}
