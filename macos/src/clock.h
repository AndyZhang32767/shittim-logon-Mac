// shittim-logon / macos / clock.h
//
// The clock and date the scene draws, as CoreText on a raster surface and then as a
// Metal texture over the room. The Windows build draws these with DirectWrite; the
// port keeps the same geometry policy (a fraction of the screen's height, so the clock
// scales with the room) and the same 24-hour default.
//
// The scene's own UI font ships as assets/LINESeedKR-Bd.ttf; falling back to the
// system font is deliberate, because a missing font should not lose the time.

#pragma once

#import <CoreText/CoreText.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <cmath>
#include <string>
#include <vector>

namespace clockui {

// Fractions of the screen's height, from the Windows build's ui.h: the clock is
// H * 0.120, the date H * 0.0278.
inline constexpr float kClockHeightFrac = 0.120f;
inline constexpr float kDateHeightFrac = 0.0278f;
// Clock over the character by default, matching Settings::clockOverCharacter = false
// meaning "behind her". The port draws it behind the scene's own alpha, so this is
// only where the digits sit, not whether they are cut by her.
inline constexpr float kClockCenterYFrac = 0.28f;

struct Raster {
	int width = 0, height = 0;
	std::vector<uint8_t> bgra;   // premultiplied BGRA, what a CGContext writes

	bool empty() const { return width <= 0 || height <= 0; }
};

// Loads a font file once. Returns a font sized to `px`, or null so the caller can
// fall back to the system face.
inline CTFontRef loadFont(const std::string &path, CGFloat px) {
	// Contract is "null so the caller falls back to the system font", so an unusable path
	// has to return null and not raise. +stringWithUTF8String: returning nil would make
	// fileURLWithPath: throw on a non-UTF-8 path, which a config file can produce.
	NSString *nsPath = [NSString stringWithUTF8String:path.c_str()];
	if (!nsPath) return nullptr;
	NSURL *url = [NSURL fileURLWithPath:nsPath];
	if (!url) return nullptr;
	CGDataProviderRef provider = CGDataProviderCreateWithURL((__bridge CFURLRef)url);
	if (!provider) return nullptr;
	CGFontRef cgFont = CGFontCreateWithDataProvider(provider);
	CGDataProviderRelease(provider);
	if (!cgFont) return nullptr;
	CTFontRef font = CTFontCreateWithGraphicsFont(cgFont, px, nullptr, nullptr);
	CGFontRelease(cgFont);
	return font;
}

// Renders `text` into a premultiplied-BGRA raster sized to fit it. `rightAlign` lays
// the text out right-to-left from the raster's right edge, which is what the
// composition asks for on Windows too.
inline Raster drawText(const std::string &text, CGFloat px, CGFloat tracking,
                       CGFloat r, CGFloat g, CGFloat b, CGFloat a,
                       const std::string &fontPath) {
	Raster out;
	CTFontRef font = fontPath.empty() ? nullptr : loadFont(fontPath, px);
	if (!font) font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, px, nullptr);
	if (!font) return out;

	CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, text.c_str(),
	                                          kCFStringEncodingUTF8);
	if (!s) { CFRelease(font); return out; }

	const void *keys[] = {kCTFontAttributeName, kCTForegroundColorFromContextAttributeName};
	CGColorRef color = CGColorCreateGenericRGB(r, g, b, a);
	const void *values[] = {font, kCFBooleanTrue};
	CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2,
	                                           &kCFTypeDictionaryKeyCallBacks,
	                                           &kCFTypeDictionaryValueCallBacks);
	CFAttributedStringRef as = CFAttributedStringCreate(kCFAllocatorDefault, s, attrs);

	CTLineRef line = CTLineCreateWithAttributedString(as);
	const CGFloat ascent = CTFontGetAscent(font);
	const CGFloat descent = CTFontGetDescent(font);
	const CGFloat leading = CTFontGetLeading(font);
	const double widthD = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);

	const int W = (int)std::ceil(widthD) + 8;
	const int H = (int)std::ceil(ascent + descent + leading) + 6;
	if (W <= 0 || H <= 0) {
		CFRelease(line); CFRelease(as); CFRelease(attrs); CGColorRelease(color);
		CFRelease(s); CFRelease(font);
		return out;
	}

	out.width = W;
	out.height = H;
	out.bgra.assign((size_t)W * H * 4, 0);

	CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
	CGContextRef ctx = CGBitmapContextCreate(out.bgra.data(), W, H, 8, (size_t)W * 4, cs,
	                                         kCGImageAlphaPremultipliedFirst |
	                                             kCGBitmapByteOrder32Little);
	CGColorSpaceRelease(cs);
	if (ctx) {
		CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
		CGContextSetTextPosition(ctx, 4, descent + 3);
		CGContextSetFillColorWithColor(ctx, color);
		CTLineDraw(line, ctx);
		CGContextRelease(ctx);
	}

	CFRelease(line); CFRelease(as); CFRelease(attrs); CGColorRelease(color);
	CFRelease(s); CFRelease(font);
	return out;
}

// What the lock screen should say, in stepped seconds' worth of wall time.
struct Now {
	int hour24 = 0, minute = 0;
	int year = 0, month = 0, day = 0, weekday = 0;  // weekday 0 = Sunday
};

inline Now current() {
	NSCalendar *cal = [NSCalendar currentCalendar];
	NSDateComponents *c = [cal components:(NSCalendarUnitHour | NSCalendarUnitMinute |
	                                      NSCalendarUnitYear | NSCalendarUnitMonth |
	                                      NSCalendarUnitDay | NSCalendarUnitWeekday)
	                             fromDate:[NSDate date]];
	Now n;
	n.hour24 = (int)[c hour];
	n.minute = (int)[c minute];
	n.year = (int)[c year];
	n.month = (int)[c month];
	n.day = (int)[c day];
	n.weekday = (int)[c weekday] - 1;  // NSWeekdayCalendarUnit is 1..7, Sunday = 1
	if (n.weekday < 0) n.weekday = 0;
	return n;
}

inline std::string clockText(const Now &n, bool force24) {
	char buf[32];
	int h = n.hour24;
	const char *suffix = "";
	if (!force24) {
		suffix = h < 12 ? " AM" : " PM";
		h = h % 12;
		if (h == 0) h = 12;
	}
	if (force24) std::snprintf(buf, sizeof(buf), "%02d:%02d", n.hour24, n.minute);
	else std::snprintf(buf, sizeof(buf), "%d:%02d%s", h, n.minute, suffix);
	return buf;
}

inline std::string dateText(const Now &n) {
	static const char *wk[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
	char buf[96];
	std::snprintf(buf, sizeof(buf), "%d月%d日%s", n.month, n.day, wk[n.weekday]);
	return buf;
}

} // namespace clockui
