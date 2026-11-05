// shittim-logon / macos / sprite_renderer.h
//
// Draws screen-space 2D rectangles (the clock and date) over the scene, as a
// straight-alpha Metal quad. Separate from metal_renderer.h because those draws are in
// world coordinates and blend in the room's palette; the clock is screen pixels with
// an ordinary over-blend.
//
// The text itself is rasterised by clock.h into premultiplied BGRA (what CoreText's
// bitmap context produces) and handed here as a texture on the first frame it changes.

#pragma once

#import <Metal/Metal.h>

#include <cstdint>
#include <unordered_map>

namespace sprite {

struct Quad {
	float x0, y0, x1, y1;   // screen pixels, y-down from the top-left
};

static NSString *const kSpriteShader = @R"METAL(
#include <metal_stdlib>
using namespace metal;

struct InVertex {
    float2 pos   [[attribute(0)]];
    float2 uv    [[attribute(1)]];
};

struct OutVertex {
    float4 position [[position]];
    float2 uv;
};

struct Uniforms { float2 viewport; };

vertex OutVertex vs_main(InVertex in [[stage_in]],
                         constant Uniforms &u [[buffer(1)]]) {
    OutVertex out;
    // Screen pixels (y-down) -> NDC.
    float2 ndc;
    ndc.x = in.pos.x / u.viewport.x * 2.0 - 1.0;
    ndc.y = 1.0 - in.pos.y / u.viewport.y * 2.0;
    out.position = float4(ndc, 0.0, 1.0);
    out.uv = in.uv;
    return out;
}

// Texture is premultiplied BGRA; "over" is (one, 1 - srcAlpha).
fragment float4 fs_main(OutVertex in [[stage_in]],
                        texture2d<float> tex [[texture(0)]]) {
    constexpr sampler s(coord::normalized, filter::linear, address::clamp_to_edge);
    return tex.sample(s, in.uv);
}
)METAL";

class Renderer {
public:
	explicit Renderer(id<MTLDevice> device) : _device(device) {
		NSError *err = nil;
		id<MTLLibrary> lib = [device newLibraryWithSource:kSpriteShader options:nil error:&err];
		if (!lib) return;    // no shaders, no clock: the scene still draws

		MTLVertexDescriptor *vd = [MTLVertexDescriptor vertexDescriptor];
		vd.attributes[0].format = MTLVertexFormatFloat2; vd.attributes[0].offset = 0;
		vd.attributes[0].bufferIndex = 0;
		vd.attributes[1].format = MTLVertexFormatFloat2; vd.attributes[1].offset = 8;
		vd.attributes[1].bufferIndex = 0;
		vd.layouts[0].stride = 16;
		vd.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;

		MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
		pd.vertexFunction = [lib newFunctionWithName:@"vs_main"];
		pd.fragmentFunction = [lib newFunctionWithName:@"fs_main"];
		pd.vertexDescriptor = vd;
		MTLRenderPipelineColorAttachmentDescriptor *ca = pd.colorAttachments[0];
		ca.pixelFormat = MTLPixelFormatBGRA8Unorm;
		ca.blendingEnabled = YES;
		ca.sourceRGBBlendFactor = MTLBlendFactorOne;
		ca.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
		ca.sourceAlphaBlendFactor = MTLBlendFactorOne;
		ca.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;

		_pipeline = [device newRenderPipelineStateWithDescriptor:pd error:&err];
	}

	// Uploads a premultiplied-BGRA raster as a texture and draws it in `q`.
	void draw(id<MTLRenderCommandEncoder> enc, id<MTLTexture> tex, const Quad &q,
	          int screenW, int screenH) {
		if (!_pipeline || !tex) return;
		struct V { float x, y, u, v; } verts[4] = {
		    {q.x0, q.y0, 0.0f, 0.0f},
		    {q.x1, q.y0, 1.0f, 0.0f},
		    {q.x0, q.y1, 0.0f, 1.0f},
		    {q.x1, q.y1, 1.0f, 1.0f},
		};
		const uint16_t idx[6] = {0, 1, 2, 2, 1, 3};
		struct U { float w, h; } u = {(float)screenW, (float)screenH};

		id<MTLBuffer> vb = [_device newBufferWithBytes:verts length:sizeof(verts)
		                                       options:MTLResourceStorageModeShared];
		id<MTLBuffer> ib = [_device newBufferWithBytes:idx length:sizeof(idx)
		                                       options:MTLResourceStorageModeShared];
		id<MTLBuffer> ub = [_device newBufferWithBytes:&u length:sizeof(u)
		                                       options:MTLResourceStorageModeShared];

		[enc setRenderPipelineState:_pipeline];
		[enc setVertexBuffer:vb offset:0 atIndex:0];
		[enc setVertexBuffer:ub offset:0 atIndex:1];
		[enc setFragmentTexture:tex atIndex:0];
		[enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6
		                 indexType:MTLIndexTypeUInt16 indexBuffer:ib indexBufferOffset:0];
	}

	// A premultiplied-BGRA texture sized to fit a raster. Callers hold their own
	// texture (the clock and the date are different sizes and would otherwise evict
	// each other every frame); this is a tiny helper, not a cache.
	id<MTLTexture> makeTexture(int w, int h) {
		if (w <= 0 || h <= 0) return nil;
		MTLTextureDescriptor *td = [MTLTextureDescriptor
		    texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
		                                 width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
		td.usage = MTLTextureUsageShaderRead;
		return [_device newTextureWithDescriptor:td];
	}

	void upload(id<MTLTexture> tex, const void *bgra, int w, int h) {
		if (!tex) return;
		[tex replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h)
		      mipmapLevel:0 withBytes:bgra bytesPerRow:(NSUInteger)w * 4];
	}

	id<MTLDevice> device() const { return _device; }

private:
	id<MTLDevice> _device = nil;
	id<MTLRenderPipelineState> _pipeline = nil;
};

} // namespace sprite
