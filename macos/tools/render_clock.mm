// shittim-logon / macos / tools / render_clock.mm
//
// Renders one full frame -- room, then clock and date -- to a PNG offscreen, using
// the same engine, Metal renderer and CoreText clock the saver uses. It is the check
// that does not need a lock: what comes out here is what the saver draws.
//
// Usage: render_clock <assets> <scene> <out.png> [width] [height]

#import <Metal/Metal.h>
#import <Foundation/Foundation.h>

#include "engine.h"
#include "metal_renderer.h"
#include "sprite_renderer.h"
#include "clock.h"
#include "spine_io.h"

#include <cstdio>
#include <cstdlib>

spine::SpineExtension *spine::getDefaultExtension() {
	return new sl::FileExtension();
}

int main(int argc, char **argv) {
	@autoreleasepool {
		const std::string assets = argc > 1 ? argv[1] : "../assets";
		const std::string sceneName = argc > 2 ? argv[2] : "night_1";
		const std::string out = argc > 3 ? argv[3] : "/tmp/frame.png";
		const int W = argc > 4 ? std::atoi(argv[4]) : 1920;
		const int H = argc > 5 ? std::atoi(argv[5]) : 1080;

		const scenes::Resolved r = scenes::Resolve(sceneName);
		if (!r.ok) { std::printf("unknown scene %s\n", sceneName.c_str()); return 1; }

		id<MTLDevice> device = MTLCreateSystemDefaultDevice();
		engine::Scene scene(assets, r, 1.0f, W, H);
		mr::Renderer renderer(device);
		sprite::Renderer sprites(device);

		scene.render();

		MTLTextureDescriptor *td =
		    [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
		                                                       width:W height:H mipmapped:NO];
		td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModeManaged;
		id<MTLTexture> target = [device newTextureWithDescriptor:td];

		MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = target;
		pass.colorAttachments[0].loadAction = MTLLoadActionClear;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;
		pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);

		id<MTLCommandBuffer> cb = [renderer.queue() commandBuffer];
		id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];

		auto uploader = [&renderer](const sl::Image *img) -> id<MTLTexture> {
			return renderer.textureFor(img);
		};
		renderer.draw(enc, scene.commands, scene.vp, W, H, uploader);

		// The clock, exactly as the saver places it.
		const clockui::Now now = clockui::current();
		clockui::Raster clock = clockui::drawText(clockui::clockText(now, true),
		                                          (CGFloat)H * clockui::kClockHeightFrac,
		                                          0.0, 1.0, 1.0, 1.0, 0.92, "");
		clockui::Raster date = clockui::drawText(clockui::dateText(now),
		                                         (CGFloat)H * clockui::kDateHeightFrac,
		                                         0.0, 0.92, 0.96, 1.0, 0.85, "");

		auto drawRaster = [&](const clockui::Raster &r, float yFrac) {
			if (r.empty()) return;
			id<MTLTexture> tex = sprites.makeTexture(r.width, r.height);
			sprites.upload(tex, r.bgra.data(), r.width, r.height);
			sprite::Quad q;
			q.x0 = (float)W * 0.5f - (float)r.width * 0.5f;
			q.y0 = (float)H * yFrac - (float)r.height * 0.5f;
			q.x1 = q.x0 + (float)r.width;
			q.y1 = q.y0 + (float)r.height;
			sprites.draw(enc, tex, q, W, H);
		};
		drawRaster(clock, clockui::kClockCenterYFrac);
		drawRaster(date, clockui::kClockCenterYFrac - 0.11f);

		[enc endEncoding];

		id<MTLBuffer> readback = [device newBufferWithLength:(NSUInteger)W * H * 4
		                                             options:MTLResourceStorageModeShared];
		id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
		[blit copyFromTexture:target sourceSlice:0 sourceLevel:0
		          sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, H, 1)
		               toBuffer:readback destinationOffset:0
		  destinationBytesPerRow:(NSUInteger)W * 4
		destinationBytesPerImage:(NSUInteger)W * H * 4];
		[blit endEncoding];
		[cb commit];
		[cb waitUntilCompleted];

		// BGRA (premultiplied) -> straight RGBA for the PNG path in image.h.
		const uint8_t *bgra = (const uint8_t *)readback.contents;
		sl::Image img;
		img.width = W;
		img.height = H;
		img.rgba.resize((size_t)W * H * 4);
		for (size_t i = 0; i < img.rgba.size(); i += 4) {
			const unsigned a = bgra[i + 3];
			for (int c = 0; c < 3; c++) {
				const int src = c == 0 ? bgra[i + 2] : c == 1 ? bgra[i + 1] : bgra[i + 0];
				const int over = (int)src * 255 / (int)a;
				img.rgba[i + c] = a ? (uint8_t)(over > 255 ? 255 : over) : 0;
			}
			img.rgba[i + 3] = (uint8_t)a;
		}
		sl::savePng(img, out);
		std::printf("wrote %s (%dx%d)\n", out.c_str(), W, H);
	}
	return 0;
}
