// shittim-logon / macos / lockscreen / tools / preview_main.mm
//
// Runs the same ShittimScenePresenter the extension uses, full screen (or in a window),
// so the lock-screen rendering path can be exercised without locking and without
// touching the wallpaper store. It is the extension's check the way saver_test was the
// .saver's: same presenter, same Metal path, same camera and clock.
//
// Usage: preview [scene] [--window WxH] [--seconds N] [--out png]

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>

#include "ScenePresenter.h"
#include "portable/scenes.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

@interface PreviewWindow : NSWindow
@end
@implementation PreviewWindow
- (BOOL)canBecomeKeyWindow { return YES; }
@end

int main(int argc, const char *argv[]) {
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

		std::string scene = "night_3";
		std::string assets = "/Users/andyzhang123/Documents/work/ShittimLogon/assets";
		std::string out;
		double seconds = 0;
		CGSize size = CGSizeMake(1280, 720);
		for (int i = 1; i < argc; i++) {
			if (!std::strcmp(argv[i], "--window") && i + 1 < argc) {
				int w = 0, h = 0;
				std::sscanf(argv[++i], "%dx%d", &w, &h);
				if (w > 0 && h > 0) size = CGSizeMake(w, h);
			} else if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) {
				seconds = std::atof(argv[++i]);
			} else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) {
				out = argv[++i];
			} else if (!std::strcmp(argv[i], "--assets") && i + 1 < argc) {
				assets = argv[++i];
			} else if (argv[i][0] != '-') {
				scene = argv[i];
			}
		}
		if (scenes::Resolve(scene).ok == false) {
			std::printf("unknown scene %s\n", scene.c_str());
			return 1;
		}

		NSRect frame = NSMakeRect(0, 0, size.width, size.height);
		PreviewWindow *win = [[PreviewWindow alloc] initWithContentRect:frame
		                                                     styleMask:NSWindowStyleMaskBorderless
		                                                       backing:NSBackingStoreBuffered
		                                                         defer:NO];
		[win setReleasedWhenClosed:NO];
		[win setLevel:NSFloatingWindowLevel];
		NSView *view = [[NSView alloc] initWithFrame:frame];
		view.wantsLayer = YES;
		CAMetalLayer *metal = [CAMetalLayer layer];
		metal.frame = view.bounds;
		view.layer = metal;
		[win setContentView:view];
		[win makeKeyAndOrderFront:nil];

		const CGFloat scale = win.backingScaleFactor;
		NSError *err = nil;
		ShittimScenePresenter *presenter = [[ShittimScenePresenter alloc]
		    initWithAssets:[NSString stringWithUTF8String:assets.c_str()]
		         sceneName:[NSString stringWithUTF8String:scene.c_str()]
		             layer:metal size:size scale:scale error:&err];
		if (!presenter) {
			std::printf("presenter: %s\n", err ? err.localizedDescription.UTF8String : "nil");
			return 1;
		}
		__block bool first = false;
		presenter.firstFrameHandler = ^{ first = true; };

		const NSDate *start = [NSDate date];
		int frames = 0;
		while (true) {
			@autoreleasepool {
				NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny
				                                untilDate:[NSDate dateWithTimeIntervalSinceNow:0.008]
				                                   inMode:NSDefaultRunLoopMode dequeue:YES];
				if (e) [NSApp sendEvent:e];
				if ([presenter renderFrame]) frames++;
				[NSApp updateWindows];
			}
			const double elapsed = -[start timeIntervalSinceNow];
			if (seconds > 0 && elapsed >= seconds) break;
			if (seconds == 0 && first && elapsed > 1.5) break;   // one-shot check
		}
		const double elapsed = -[start timeIntervalSinceNow];
		std::printf("first frame=%s frames=%d %.1fs (%.1f fps)\n", first ? "yes" : "no", frames,
		            elapsed, frames / elapsed);

		if (!out.empty()) {
			int W = 0, H = 0;
			NSData *rgba = [presenter renderOffscreenRGBAWithWidth:&W height:&H];
			if (rgba && W > 0 && H > 0) {
				NSBitmapImageRep *rep =
				    [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
				                                            pixelsWide:W pixelsHigh:H
				                                         bitsPerSample:8 samplesPerPixel:4
				                                                hasAlpha:YES isPlanar:NO
				                                          colorSpaceName:NSDeviceRGBColorSpace
				                                             bytesPerRow:W * 4 bitsPerPixel:32];
				memcpy(rep.bitmapData, rgba.bytes, (size_t)W * H * 4);
				NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
				[png writeToFile:[NSString stringWithUTF8String:out.c_str()] atomically:YES];
				std::printf("wrote %s (%dx%d)\n", out.c_str(), W, H);
			}
		}
		[presenter stop];
	}
	return 0;
}
