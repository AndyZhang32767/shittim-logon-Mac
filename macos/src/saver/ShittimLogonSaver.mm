// shittim-logon / macos / saver / ShittimLogonSaver.mm
//
// The macOS lock-screen scene as a screen saver bundle.
//
// Why a screen saver and not a window over the logon screen: macOS does not let a
// third-party process draw on the login window's secure surface, and the login window
// itself loads a screen saver when the screen locks (the same agent that shows the
// clock on the lock screen). A .saver is the only supported place to put animated
// content in front of the lock screen, so the port's live target is one.
//
// The drawing is the same Spine scene the stills bake -- engine.h, metal_renderer.h,
// and the portable classification/camera code -- so what the lock screen shows is what
// `render_still` produced.

#import <ScreenSaver/ScreenSaver.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include "engine.h"
#include "metal_renderer.h"
#include "spine_io.h"
#include "clock.h"
#include "sprite_renderer.h"

#include <memory>
#include <string>
#include <vector>

// Every binary that links spine defines this; see spine_io.h.
spine::SpineExtension *spine::getDefaultExtension() {
	return new sl::FileExtension();
}

static NSString *AssetsDirectory(void) {
	// 1. beside the .saver, in Contents/Resources/assets (how the build stages it)
	NSString *res = [[NSBundle bundleForClass:NSClassFromString(@"ShittimLogonSaverView")] resourcePath];
	NSString *inBundle = [res stringByAppendingPathComponent:@"assets"];
	if ([[NSFileManager defaultManager] fileExistsAtPath:inBundle]) return inBundle;

	// 2. a user override, for trying new assets without rebuilding the bundle
	NSString *support = [@"~/Library/Application Support/ShittimLogon/assets" stringByExpandingTildeInPath];
	if ([[NSFileManager defaultManager] fileExistsAtPath:support]) return support;

	// 3. the source tree, when run from a build directory
	NSString *dev = [@"~/Documents/work/ShittimLogon/assets" stringByExpandingTildeInPath];
	if ([[NSFileManager defaultManager] fileExistsAtPath:dev]) return dev;

	return inBundle;
}

@interface ShittimLogonSaverView : ScreenSaverView {
	BOOL _ready;
	std::unique_ptr<engine::Scene> _scene;
	std::unique_ptr<mr::Renderer> _renderer;
	std::unique_ptr<sprite::Renderer> _sprite;
	id<MTLDevice> _device;
	CAMetalLayer *_metalLayer;
	CFTimeInterval _lastTime;
	// The scene this instance plays, and the time-of-day rule that chose it.
	std::string _sceneName;
	// The clock, rasterised with CoreText and re-rasterised only when the minute or
	// the day changes -- not every frame.
	int _clockMinute;
	int _clockDay;
	int _clockHeight;
	clockui::Raster _clockRaster;
	clockui::Raster _dateRaster;
	id<MTLTexture> _clockTex;
	id<MTLTexture> _dateTex;
	std::string _fontPath;
}
@end

@implementation ShittimLogonSaverView

- (instancetype)initWithFrame:(NSRect)frame isPreview:(BOOL)isPreview {
	self = [super initWithFrame:frame isPreview:isPreview];
	if (!self) return nil;

	// The screen saver framework makes `self.layer` a backing layer it manages; taking
	// it over for CAMetalLayer is what puts Metal content on the screen instead of the
	// black the base class paints. `framebufferOnly` stays NO so a check tool can read
	// the drawn frame back (saver_shot.mm), which the Windows build's readback did too.
	self.wantsLayer = YES;
	self.layer = [CAMetalLayer layer];
	_metalLayer = (CAMetalLayer *)self.layer;

	_device = MTLCreateSystemDefaultDevice();
	if (_device) {
		_metalLayer.device = _device;
		_metalLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
		_metalLayer.framebufferOnly = NO;
		_metalLayer.opaque = YES;
		_sprite = std::make_unique<sprite::Renderer>(_device);
	}

	self.animationTimeInterval = 1.0 / 60.0;
	_ready = NO;
	_clockMinute = -1;
	_clockHeight = -1;
	_clockDay = -1;
	_lastTime = CACurrentMediaTime();
	return self;
}

- (void)setFrameSize:(NSSize)newSize {
	[super setFrameSize:newSize];
	[self updateDrawableSize];
}

// The backing scale can change without a frame-size change (moving the window to another
// display, or a Retina switch), and the pixel size of the drawable follows the scale, not
// just the points. Recompute on both events.
- (void)viewDidChangeBackingProperties {
	[super viewDidChangeBackingProperties];
	[self updateDrawableSize];
}

- (void)updateDrawableSize {
	const CGFloat scale = self.window ? self.window.backingScaleFactor : 2.0;
	_metalLayer.drawableSize = NSMakeSize(self.bounds.size.width * scale,
	                                      self.bounds.size.height * scale);
}

- (NSString *)pickScene {
	// A pinned scene wins, so `shittim-settings scene night_3` shows exactly that.
	// `dev.shittim.logon.saver` is the bundle's identifier, and the settings script
	// writes there; the standard domain would be the saving engine's, not ours.
	NSUserDefaults *ours = [[NSUserDefaults alloc] initWithSuiteName:@"dev.shittim.logon.saver"];
	NSString *pinned = [ours stringForKey:@"pinnedScene"];
	if (pinned.length) return pinned;

	// Otherwise follow_time_of_day's rule: day between 06:00 and 18:00, night outside
	// it. macOS has no scenes.txt rotation yet -- see README.
	const NSInteger hour = [[NSCalendar currentCalendar] component:NSCalendarUnitHour fromDate:[NSDate date]];
	const BOOL wantDay = (hour >= 6 && hour < 18);

	std::vector<std::string> day, night;
	for (const scenes::Entryv &e : scenes::Table()) {
		(e.when == scenes::TimeOfDay::Day ? day : night).push_back(e.name);
	}
	const std::vector<std::string> &pool = wantDay ? day : night;
	if (pool.empty()) return @"";
	return [NSString stringWithUTF8String:pool[random() % pool.size()].c_str()];
}

- (BOOL)loadSceneIfNeeded {
	if (_scene || !_device) return _scene != nullptr;
	// A load that already failed is not retried every frame: a missing asset or a bad
	// pinned scene would otherwise re-read ~50 MB and log once per frame, forever. The
	// next lock creates a new view, which tries again.
	if (_ready) return NO;

	if (!_renderer) {
		try { _renderer = std::make_unique<mr::Renderer>(_device); }
		catch (const std::exception &e) {
			NSLog(@"Shittim Logon: renderer failed: %s", e.what());
			_ready = YES;
			return NO;
		}
	}
	if (_sceneName.empty()) _sceneName = [[self pickScene] UTF8String] ?: "";

	const scenes::Resolved r = scenes::Resolve(_sceneName);
	if (!r.ok) {
		NSLog(@"Shittim Logon: unknown scene '%s'", _sceneName.c_str());
		_ready = YES;
		return NO;
	}

	const CGFloat scale = self.window ? self.window.backingScaleFactor : 2.0;
	const int w = (int)(self.bounds.size.width * scale);
	const int h = (int)(self.bounds.size.height * scale);
	if (w <= 0 || h <= 0) return NO;

	NSString *assets = AssetsDirectory();
	try {
		_scene = std::make_unique<engine::Scene>([assets UTF8String], r, 1.0f, w, h);
		// The shipped clock face, so the time reads in the artwork's own typeface. Absent
		// only when the assets folder was not staged, in which case the system font is the
		// documented fallback.
		NSString *font = [assets stringByAppendingPathComponent:@"LINESeedKR-Bd.ttf"];
		if ([[NSFileManager defaultManager] fileExistsAtPath:font]) _fontPath = font.UTF8String;
	} catch (const std::exception &e) {
		NSLog(@"Shittim Logon: scene '%s' failed to load: %s", _sceneName.c_str(), e.what());
		_scene.reset();
		_ready = YES;
		return NO;
	}
	return YES;
}

- (void)drawRect:(NSRect)rect {
	[super drawRect:rect];
	[self renderFrame];
}

- (void)animateOneFrame {
	[self renderFrame];
}

- (void)renderFrame {
	if (![self loadSceneIfNeeded]) return;
	if (!_metalLayer) return;

	const CFTimeInterval now = CACurrentMediaTime();
	float dt = (float)(now - _lastTime);
	_lastTime = now;
	if (dt <= 0.0f || dt > 0.25f) dt = 1.0f / 60.0f;

	_scene->advance(dt);
	_scene->render();

	id<CAMetalDrawable> drawable = [_metalLayer nextDrawable];
	if (!drawable) return;

	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = drawable.texture;
	pass.colorAttachments[0].loadAction = MTLLoadActionClear;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 1.0);

	id<MTLCommandBuffer> cb = [_renderer->queue() commandBuffer];
	id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];

	const int w = (int)_metalLayer.drawableSize.width;
	const int h = (int)_metalLayer.drawableSize.height;

	// The camera is a function of the drawing size, not of the size the scene was
	// loaded at. ScreenSaverEngine loads the view at a preview size and then resizes it
	// to the screen, and a display change does the same at runtime; taking the viewport
	// from load time leaves the room cropped to the wrong aspect at every one of those.
	// Recomputed here, per frame, exactly as render_still does.
	_scene->vp = scene::roomViewport(w, h);

	// The renderer owns the uploaded textures (keyed by the atlas page's Image
	// pointer), so this just forwards to it.
	mr::Renderer *renderer = _renderer.get();
	auto uploader = [renderer](const sl::Image *img) -> id<MTLTexture> {
		return renderer->textureFor(img);
	};
	_renderer->draw(enc, _scene->commands, _scene->vp, w, h, uploader);

	[self drawClockInto:enc width:w height:h];

	[enc endEncoding];
	[cb presentDrawable:drawable];
	[cb commit];
}

// The clock and date, centred horizontally near the top of the scene. `force24` is the
// Windows build's default (Settings::force24Hour = true): the video people asked for
// has a 24-hour clock and a PM at that size reads badly in this typeface.
- (void)drawClockInto:(id<MTLRenderCommandEncoder>)enc width:(int)w height:(int)h {
	if (!_sprite) return;

	const clockui::Now now = clockui::current();
	// Re-rasterise when the time changes *or the drawing height does*: the font size is
	// a fraction of the height, so a view that was previewed small and then resized to
	// the screen would otherwise keep the preview's type size until the next minute.
	if (now.minute != _clockMinute || now.day != _clockDay || h != _clockHeight) {
		_clockMinute = now.minute;
		_clockDay = now.day;
		_clockHeight = h;

		NSUserDefaults *ours = [[NSUserDefaults alloc] initWithSuiteName:@"dev.shittim.logon.saver"];
		const bool force24 = [ours objectForKey:@"force24Hour"] ? [ours boolForKey:@"force24Hour"] : true;
		const std::string clock = clockui::clockText(now, force24);
		const std::string date = clockui::dateText(now);
		const CGFloat clockPx = (CGFloat)h * clockui::kClockHeightFrac;
		const CGFloat datePx = (CGFloat)h * clockui::kDateHeightFrac;

		_clockRaster = clockui::drawText(clock, clockPx, 0.0, 1.0, 1.0, 1.0, 0.92, _fontPath);
		_dateRaster = clockui::drawText(date, datePx, 0.0, 0.92, 0.96, 1.0, 0.85, _fontPath);
		if (!_clockTex || (int)_clockTex.width != _clockRaster.width ||
		    (int)_clockTex.height != _clockRaster.height) {
			_clockTex = _sprite->makeTexture(_clockRaster.width, _clockRaster.height);
		}
		if (!_dateTex || (int)_dateTex.width != _dateRaster.width ||
		    (int)_dateTex.height != _dateRaster.height) {
			_dateTex = _sprite->makeTexture(_dateRaster.width, _dateRaster.height);
		}
	}

	[self blitAndDrawRaster:_clockRaster tex:&_clockTex enc:enc screenW:w screenH:h
	             centerYFrac:clockui::kClockCenterYFrac];
	[self blitAndDrawRaster:_dateRaster tex:&_dateTex enc:enc screenW:w screenH:h
	             centerYFrac:clockui::kClockCenterYFrac - 0.11f];
}

- (void)blitAndDrawRaster:(const clockui::Raster &)r tex:(id<MTLTexture> __strong *)texp
                      enc:(id<MTLRenderCommandEncoder>)enc screenW:(int)w screenH:(int)h
               centerYFrac:(float)yFrac {
	if (r.empty() || !_sprite) return;
	id<MTLTexture> tex = *texp;
	if (!tex) return;
	_sprite->upload(tex, r.bgra.data(), r.width, r.height);

	const float cx = (float)w * 0.5f;
	const float cy = (float)h * yFrac;
	sprite::Quad q;
	q.x0 = cx - (float)r.width * 0.5f;
	q.y0 = cy - (float)r.height * 0.5f;
	q.x1 = q.x0 + (float)r.width;
	q.y1 = q.y0 + (float)r.height;
	_sprite->draw(enc, tex, q, w, h);
}

- (BOOL)hasConfigureSheet { return NO; }
- (NSWindow *)configureSheet { return nil; }

@end
