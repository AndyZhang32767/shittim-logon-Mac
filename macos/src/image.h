// shittim-logon / macos / image.h
//
// PNG load and save through ImageIO + CoreGraphics, Apple's equivalents of the WIC
// path the Windows build uses.
//
// The atlas pages are straight-alpha RGBA masters, and the whole point of the
// Windows version's explicit 32bppRGBA request carries over: this asks CoreGraphics
// for kCGImageAlphaLast (straight) in an RGBA byte order and refuses to guess.
// Premultiplied input would darken every semi-transparent edge -- hair, ribbons,
// the halos -- exactly as it did the first time on Windows.

#pragma once

#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace sl {

struct Image {
	int width = 0;
	int height = 0;
	std::vector<uint8_t> rgba;   // straight alpha, 4 bytes per pixel, row-major

	const uint8_t *pixel(int x, int y) const { return &rgba[(size_t(y) * width + x) * 4]; }
	uint8_t *pixel(int x, int y) { return &rgba[(size_t(y) * width + x) * 4]; }
};

namespace detail {

struct CGSourceOwner {
	CGImageSourceRef s = nullptr;
	explicit CGSourceOwner(CGImageSourceRef v) : s(v) {}
	~CGSourceOwner() { if (s) CFRelease(s); }
};

struct CGImageOwner {
	CGImageRef i = nullptr;
	explicit CGImageOwner(CGImageRef v) : i(v) {}
	~CGImageOwner() { if (i) CGImageRelease(i); }
};

// A URL from a UTF-8 path. CFURLGetFileSystemRepresentation is not involved: a
// file:// URL built from a UTF-8 string round-trips through CFString intact, which
// is the equivalent of the Windows side's "a narrow string is UTF-8" rule.
inline CFURLRef urlFromUtf8(const std::string &path) {
	CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, path.c_str(),
	                                          kCFStringEncodingUTF8);
	if (!s) return nullptr;
	CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, s,
	                                             kCFURLPOSIXPathStyle, false);
	CFRelease(s);
	return url;
}

// Decoding is in two stages, because an 8-bit premultiplied context cannot carry a
// straight-alpha master: at alpha 1/255 it has 8 bits to hold what may be a full-range
// colour, so colour is quantized by alpha and is gone entirely at alpha 0. raster.h
// samples straight values, so that loss showed up as dark halos on every sprite edge.
//
// Stage one draws the image into a **float32 premultiplied** context in extended sRGB.
// Floats preserve the colour through the multiply, so unpremultiplying recovers the
// master's straight value exactly (verified: master (64,85,129,34) decodes back to
// 0.248,0.331,0.504 — the source divided by 255, to float precision). Extended sRGB,
// not linear: the masters are sRGB-encoded and raster.h blends in that space, so a
// linear decode would shift every edge colour.
//
// Stage two deals with alpha == 0. A premultiplied pixel at alpha 0 contains no colour
// at all — the master's padding texels were (255,216,237,0) and the decoded value is
// (0,0,0,0). Bilinear filtering across a sprite edge then pulls that black in and the
// edge darkens. So padding is filled with the nearest opaque-ish neighbour's colour
// (a small dilation pass), which is what an editor's "bleed" does and what the idle
// fill of the Windows masters effectively is.
inline void unpremultiplyFloatToStraight(const float *src, uint8_t *dst, size_t count) {
	for (size_t i = 0; i < count; i++) {
		const float a = src[i * 4 + 3];
		const size_t o = i * 4;
		if (a <= 0.0f) {
			dst[o] = dst[o + 1] = dst[o + 2] = dst[o + 3] = 0;
			continue;
		}
		for (int c = 0; c < 3; c++) {
			float v = src[i * 4 + c] / a;
			v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
			dst[o + c] = (uint8_t)(v * 255.0f + 0.5f);
		}
		dst[o + 3] = (uint8_t)(a > 1.0f ? 255.0f : (a < 0.0f ? 0.0f : a * 255.0f + 0.5f));
	}
}

// Fill fully transparent RGB from the nearest pixels that carry colour, so bilinear
// sampling across an edge never picks up black. One dilation pass per call; a few are
// enough for the one-pixel padding these atlases have.
inline void bleedTransparent(std::vector<uint8_t> &rgba, int w, int h) {
	std::vector<uint8_t> src = rgba;
	auto hasColor = [&](int x, int y) { return src[((size_t)y * w + x) * 4 + 3] != 0; };
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			const size_t o = ((size_t)y * w + x) * 4;
			if (src[o + 3] != 0) continue;
			int sum[3] = {0, 0, 0}, n = 0;
			for (int dy = -1; dy <= 1; dy++) {
				for (int dx = -1; dx <= 1; dx++) {
					const int nx = x + dx, ny = y + dy;
					if (nx < 0 || ny < 0 || nx >= w || ny >= h || !hasColor(nx, ny)) continue;
					const size_t no = ((size_t)ny * w + nx) * 4;
					sum[0] += src[no]; sum[1] += src[no + 1]; sum[2] += src[no + 2];
					n++;
				}
			}
			if (n) {
				rgba[o] = (uint8_t)(sum[0] / n);
				rgba[o + 1] = (uint8_t)(sum[1] / n);
				rgba[o + 2] = (uint8_t)(sum[2] / n);
				// Alpha stays 0: this colour is filler for the sampler, not visible ink.
			}
		}
	}
}

// Kept for the readback paths (saver_shot, render_clock) that still upload straight
// bytes to a premultiplied consumer. loadPng/savePng no longer use it.
inline void premultiply(uint8_t *p, size_t count) {
	for (size_t i = 0; i < count; i += 4) {
		const unsigned a = p[i + 3];
		for (int c = 0; c < 3; c++) {
			p[i + c] = (uint8_t)(((unsigned)p[i + c] * a + 127u) / 255u);
		}
	}
}

} // namespace detail

inline Image loadPng(const std::string &path) {
	using namespace detail;
	CFURLRef url = urlFromUtf8(path);
	if (!url) throw std::runtime_error("could not open " + path);
	CGSourceOwner src(CGImageSourceCreateWithURL(url, nullptr));
	CFRelease(url);
	if (!src.s) throw std::runtime_error("could not open " + path);

	CGImageOwner image(CGImageSourceCreateImageAtIndex(src.s, 0, nullptr));
	if (!image.i) throw std::runtime_error("no frame 0 in " + path);

	const size_t w = CGImageGetWidth(image.i), h = CGImageGetHeight(image.i);
	Image img;
	img.width = (int)w;
	img.height = (int)h;
	img.rgba.resize(w * h * 4);

	// Float32 premultiplied, extended sRGB — see the note above detail::
	// unpremultiplyFloatToStraight for why this is not an 8-bit context.
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
	if (!cs) throw std::runtime_error("could not create a colour space for " + path);
	std::vector<float> premul(w * h * 4);
	CGContextRef ctx = CGBitmapContextCreate(premul.data(), w, h, 32, w * 4 * sizeof(float), cs,
	                                         kCGBitmapFloatComponents | kCGImageAlphaPremultipliedLast |
	                                             kCGBitmapByteOrder32Little);
	CGColorSpaceRelease(cs);
	if (!ctx) throw std::runtime_error("could not create a bitmap context for " + path);
	CGContextSetBlendMode(ctx, kCGBlendModeCopy);
	CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), image.i);
	CGContextRelease(ctx);

	detail::unpremultiplyFloatToStraight(premul.data(), img.rgba.data(), w * h);
	// Three dilation passes cover the one-pixel padding these atlases carry.
	for (int pass = 0; pass < 3; pass++) detail::bleedTransparent(img.rgba, (int)w, (int)h);

	return img;
}

inline void savePng(const Image &img, const std::string &path) {
	using namespace detail;
	CFURLRef url = urlFromUtf8(path);
	if (!url) throw std::runtime_error("could not open " + path + " for writing");

	// A CGImage marked kCGImageAlphaLast carries straight-alpha bytes, and ImageIO
	// writes them verbatim. A bitmap *context* would not: it is always premultiplied,
	// and getting straight bytes out of one loses colour below alpha 255 (and zeroes
	// RGB at alpha 0). So the bytes go straight into a CGImage through a data provider,
	// with no context in between.
	CFDataRef data = CFDataCreate(kCFAllocatorDefault, img.rgba.data(),
	                              (CFIndex)img.rgba.size());
	if (!data) { CFRelease(url); throw std::runtime_error("could not copy pixels for " + path); }
	CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
	CFRelease(data);
	CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
	CGBitmapInfo info = (CGBitmapInfo)kCGImageAlphaLast | kCGBitmapByteOrderDefault;
	CGImageRef out = provider ? CGImageCreate((size_t)img.width, (size_t)img.height, 8, 32,
	                                          (size_t)img.width * 4, cs, info, provider,
	                                          nullptr, false, kCGRenderingIntentDefault)
	                          : nullptr;
	CGColorSpaceRelease(cs);
	if (provider) CGDataProviderRelease(provider);
	if (!out) { CFRelease(url); throw std::runtime_error("could not snapshot the image"); }
	struct ImgOwner { CGImageRef i; ~ImgOwner() { CGImageRelease(i); } } imgOwner{out};

	CGImageDestinationRef dest = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, nullptr);
	CFRelease(url);
	if (!dest) throw std::runtime_error("could not create a PNG encoder for " + path);
	CGImageDestinationAddImage(dest, out, nullptr);
	const bool ok = CGImageDestinationFinalize(dest);
	CFRelease(dest);
	if (!ok) throw std::runtime_error("could not write pixels to " + path);
}

} // namespace sl
