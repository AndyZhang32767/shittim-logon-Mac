// shittim-logon / macos / tools / metal_check.mm
//
// Renders one frame two ways -- Metal and the software rasteriser -- and reports how
// far apart they are. Same question the Windows build asked of its two renderers
// ("the still and the live room register to zero pixels"), and the same answer is the
// bar: a visible difference at the lock screen's handover is not acceptable.
//
// Usage: metal_check <assets> <scene> [width] [height]

#import <Metal/Metal.h>
#import <Foundation/Foundation.h>

#include "engine.h"
#include "metal_renderer.h"
#include "spine_io.h"
#include "portable/raster.h"
#include "portable/scene.h"
#include "portable/scenes.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

spine::SpineExtension *spine::getDefaultExtension() {
	return new sl::FileExtension();
}

// One offscreen Metal pass at W x H, read back as straight-alpha RGBA.
static std::vector<uint8_t> renderMetal(engine::Scene &scene, mr::Renderer &renderer,
                                        int W, int H) {
	id<MTLDevice> device = MTLCreateSystemDefaultDevice();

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
	[enc endEncoding];

	id<MTLBuffer> readback = [device newBufferWithLength:(NSUInteger)W * H * 4
	                                             options:MTLResourceStorageModeShared];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:target sourceSlice:0 sourceLevel:0
	           sourceOrigin:MTLOriginMake(0, 0, 0)
	             sourceSize:MTLSizeMake(W, H, 1)
	               toBuffer:readback destinationOffset:0
	  destinationBytesPerRow:(NSUInteger)W * 4
	destinationBytesPerImage:(NSUInteger)W * H * 4];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];

	const uint8_t *bgra = (const uint8_t *)readback.contents;
	std::vector<uint8_t> rgba((size_t)W * H * 4);
	for (size_t i = 0; i < rgba.size(); i += 4) {
		rgba[i + 0] = bgra[i + 2];
		rgba[i + 1] = bgra[i + 1];
		rgba[i + 2] = bgra[i + 0];
		rgba[i + 3] = bgra[i + 3];
	}
	return rgba;
}

static std::vector<uint8_t> renderSoftware(engine::Scene &scene, int W, int H) {
	sl::Target target;
	target.resize(W, H);
	target.clear(0, 0, 0, 1);
	spine::SkeletonRenderer renderer;
	scene::drawSkeleton(target, *scene.skeleton, renderer, scene.vp);
	std::vector<uint8_t> out((size_t)W * H * 4);
	for (size_t i = 0; i < out.size(); i++)
		out[i] = (uint8_t)(target.rgba[i] * 255.0f + 0.5f);
	return out;
}

int main(int argc, char **argv) {
	@autoreleasepool {
		const std::string assets = argc > 1 ? argv[1] : "../assets";
		const std::string sceneName = argc > 2 ? argv[2] : "night_1";
		const int W = argc > 3 ? std::atoi(argv[3]) : 960;
		const int H = argc > 4 ? std::atoi(argv[4]) : 540;

		const scenes::Resolved r = scenes::Resolve(sceneName);
		if (!r.ok) { std::printf("unknown scene %s\n", sceneName.c_str()); return 1; }

		engine::Scene scene(assets, r, 1.0f, W, H);
		id<MTLDevice> device = MTLCreateSystemDefaultDevice();
		mr::Renderer renderer(device);

		scene.render();
		std::vector<uint8_t> metal = renderMetal(scene, renderer, W, H);
		std::vector<uint8_t> soft = renderSoftware(scene, W, H);

		double sum = 0, maxAbs = 0;
		size_t nonzero = 0;
		for (size_t i = 0; i < metal.size(); i++) {
			const double d = std::fabs((double)metal[i] - soft[i]);
			sum += d;
			if (d > maxAbs) maxAbs = d;
			if (d > 2) nonzero++;
		}
		std::printf("metal vs software: mean %.3f, max %.0f, >2/channel %zu of %zu\n",
		            sum / metal.size(), maxAbs, nonzero, metal.size());
		return 0;
	}
}
