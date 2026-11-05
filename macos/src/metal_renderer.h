// shittim-logon / macos / metal_renderer.h
//
// The live half of the port: draws Spine's render commands with Metal.
//
// spine-cpp does not draw; it hands back triangle batches (positions, UVs, colours,
// indices, a texture, a blend mode). The Windows build supplies D3D11 for the live
// target and a software rasteriser for stills; this supplies Metal for live and keeps
// the software rasteriser for stills so the two can be compared pixel for pixel.
//
// Straight-alpha semantics are kept: atlas pages are straight-alpha masters (see
// image.h), and each shader output is the premultiplied equivalent of the straight-
// alpha blend raster.h's blendPixel performs, so the same pipeline blends correctly.
//
// Shaders are compiled at runtime from source: the build machine has no offline Metal
// toolchain installed, and makeLibrary(source:) needs no .metallib.

#pragma once

#import <Metal/Metal.h>
#include <simd/simd.h>

#include "portable/raster.h"
#include "portable/scene.h"

#include <spine/SkeletonRenderer.h>

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace mr {

using ImageTextureUploader = std::function<id<MTLTexture>(const sl::Image *)>;

struct GpuVertex {
	float x, y;
	float u, v;
	float r, g, b, a;
};

static NSString *const kShaderSource = @R"METAL(
#include <metal_stdlib>
using namespace metal;

struct InVertex {
    float2 pos   [[attribute(0)]];
    float2 uv    [[attribute(1)]];
    float4 color [[attribute(2)]];
};

struct OutVertex {
    float4 position [[position]];
    float2 uv;
    float4 color;
};

struct Uniforms { float4x4 proj; };

vertex OutVertex v_main(InVertex in [[stage_in]],
                        constant Uniforms &u [[buffer(1)]]) {
    OutVertex out;
    out.position = u.proj * float4(in.pos, 0.0, 1.0);
    out.uv = in.uv;
    out.color = in.color;
    return out;
}

// The returned colour is premultiplied; the pipeline's blend factors then reproduce
// the straight-alpha operation named in the comment beside each branch.
//
// The sampler uses the LINEAR filter and the page texture is a plain RGBA8Unorm, so
// sampling matches raster.h's bilinear read in sRGB-encoded space. Declaring the
// texture _sRGB would make Metal decode each texel *before* filtering, which is a
// different (and here, more correct-looking but different) result than the software
// path the stills were baked with -- the two have to agree, not each be right.
fragment float4 f_main(OutVertex in [[stage_in]],
                       texture2d<float> tex [[texture(0)]],
                       constant float4 &flash [[buffer(0)]]) {
    constexpr sampler s(coord::normalized, filter::linear, address::clamp_to_edge);
    float4 t = tex.sample(s, in.uv);   // straight alpha
    float4 c = in.color;               // straight alpha
    float3 rgb = mix(t.rgb * c.rgb, flash.rgb, flash.a);
    float a = t.a * c.a;
    // 0 normal (one, 1-srcAlpha) / 1 additive (one, one)
    // 2 multiply (dst, 1-srcAlpha) / 3 screen (1-dst, one)
    return float4(rgb * a, a);
}
)METAL";

class Renderer {
public:
	explicit Renderer(id<MTLDevice> device) : _device(device) {
		NSError *err = nil;
		id<MTLLibrary> lib = [device newLibraryWithSource:kShaderSource options:nil error:&err];
		if (!lib) {
			throw std::runtime_error(std::string("metal library: ") +
			                         (err ? [[err localizedDescription] UTF8String] : "unknown"));
		}

		MTLVertexDescriptor *vd = [MTLVertexDescriptor vertexDescriptor];
		vd.attributes[0].format = MTLVertexFormatFloat2; vd.attributes[0].offset = 0;
		vd.attributes[0].bufferIndex = 0;
		vd.attributes[1].format = MTLVertexFormatFloat2; vd.attributes[1].offset = 8;
		vd.attributes[1].bufferIndex = 0;
		vd.attributes[2].format = MTLVertexFormatFloat4; vd.attributes[2].offset = 16;
		vd.attributes[2].bufferIndex = 0;
		vd.layouts[0].stride = sizeof(GpuVertex);
		vd.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;

		_blendPipelines[0] = makePipeline(lib, vd, MTLBlendFactorOne,
		                                  MTLBlendFactorOneMinusSourceAlpha);
		_blendPipelines[1] = makePipeline(lib, vd, MTLBlendFactorOne, MTLBlendFactorOne);
		_blendPipelines[2] = makePipeline(lib, vd, MTLBlendFactorDestinationColor,
		                                  MTLBlendFactorOneMinusSourceAlpha);
		_blendPipelines[3] = makePipeline(lib, vd, MTLBlendFactorOneMinusDestinationColor,
		                                  MTLBlendFactorOne);

		_queue = [device newCommandQueue];
	}

	id<MTLCommandQueue> queue() const { return _queue; }

	// Uploads one atlas page once and keeps it for the renderer's lifetime.
	id<MTLTexture> textureFor(const sl::Image *img) {
		auto it = _textures.find(img);
		if (it != _textures.end()) return it->second;
		MTLTextureDescriptor *td =
		    [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
		                                                       width:(NSUInteger)img->width
		                                                      height:(NSUInteger)img->height
		                                                   mipmapped:NO];
		td.usage = MTLTextureUsageShaderRead;
		id<MTLTexture> tex = [_device newTextureWithDescriptor:td];
		[tex replaceRegion:MTLRegionMake2D(0, 0, img->width, img->height)
		       mipmapLevel:0
		         withBytes:img->rgba.data()
		       bytesPerRow:(NSUInteger)img->width * 4];
		_textures[img] = tex;
		return tex;
	}

	// Draws the command list into `pass`. `vp` is the same camera the stills bake with.
	void draw(id<MTLRenderCommandEncoder> pass, spine::RenderCommand *cmd,
	          const scene::Viewport &vp, int screenW, int screenH,
	          const ImageTextureUploader &textures, simd_float4 flash = {0, 0, 0, 0}) {
		if (!cmd) return;

		struct Uniforms { float proj[16]; } u;
		buildProjection(u.proj, vp, screenW, screenH);
		id<MTLBuffer> ubo = [_device newBufferWithBytes:&u length:sizeof(u)
		                                      options:MTLResourceStorageModeShared];

		for (; cmd; cmd = cmd->next) {
			if (!cmd->texture || cmd->numVertices == 0) continue;
			const sl::Image *img = static_cast<const sl::Image *>(cmd->texture);
			id<MTLTexture> tex = textures(img);
			if (!tex) continue;

			std::vector<GpuVertex> verts((size_t)cmd->numVertices);
			for (int i = 0; i < cmd->numVertices; i++) {
				const uint32_t c = cmd->colors[i];  // packed ARGB
				verts[(size_t)i].x = cmd->positions[i * 2];
				verts[(size_t)i].y = cmd->positions[i * 2 + 1];
				verts[(size_t)i].u = cmd->uvs[i * 2];
				verts[(size_t)i].v = cmd->uvs[i * 2 + 1];
				verts[(size_t)i].a = ((c >> 24) & 0xFF) / 255.0f;
				verts[(size_t)i].r = ((c >> 16) & 0xFF) / 255.0f;
				verts[(size_t)i].g = ((c >> 8) & 0xFF) / 255.0f;
				verts[(size_t)i].b = (c & 0xFF) / 255.0f;
			}

			id<MTLBuffer> vb = [_device newBufferWithBytes:verts.data()
			                                        length:verts.size() * sizeof(GpuVertex)
			                                       options:MTLResourceStorageModeShared];
			id<MTLBuffer> ib = [_device newBufferWithBytes:cmd->indices
			                                        length:(NSUInteger)cmd->numIndices * sizeof(uint16_t)
			                                       options:MTLResourceStorageModeShared];

			int mode = 0;
			switch (cmd->blendMode) {
				case spine::BlendMode_Additive: mode = 1; break;
				case spine::BlendMode_Multiply: mode = 2; break;
				case spine::BlendMode_Screen: mode = 3; break;
				default: mode = 0; break;
			}

			[pass setRenderPipelineState:_blendPipelines[mode]];
			[pass setVertexBuffer:vb offset:0 atIndex:0];
			[pass setVertexBuffer:ubo offset:0 atIndex:1];
			[pass setFragmentTexture:tex atIndex:0];
			[pass setFragmentBytes:&flash length:sizeof(flash) atIndex:0];
			[pass drawIndexedPrimitives:MTLPrimitiveTypeTriangle
			                 indexCount:(NSUInteger)cmd->numIndices
			                  indexType:MTLIndexTypeUInt16
			                indexBuffer:ib
			          indexBufferOffset:0];
		}
	}

private:
	id<MTLDevice> _device = nil;
	id<MTLCommandQueue> _queue = nil;
	id<MTLRenderPipelineState> _blendPipelines[4] = {};
	std::unordered_map<const void *, id<MTLTexture>> _textures;

	id<MTLRenderPipelineState> makePipeline(id<MTLLibrary> lib, MTLVertexDescriptor *vd,
	                                        MTLBlendFactor src, MTLBlendFactor dst) {
		MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
		pd.vertexFunction = [lib newFunctionWithName:@"v_main"];
		pd.fragmentFunction = [lib newFunctionWithName:@"f_main"];
		pd.vertexDescriptor = vd;
		MTLRenderPipelineColorAttachmentDescriptor *ca = pd.colorAttachments[0];
		ca.pixelFormat = MTLPixelFormatBGRA8Unorm;
		ca.blendingEnabled = YES;
		ca.sourceRGBBlendFactor = src;
		ca.destinationRGBBlendFactor = dst;
		ca.sourceAlphaBlendFactor = MTLBlendFactorOne;
		ca.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
		ca.rgbBlendOperation = MTLBlendOperationAdd;
		ca.alphaBlendOperation = MTLBlendOperationAdd;

		id<MTLRenderPipelineState> out = nil;
		NSError *err = nil;
		out = [_device newRenderPipelineStateWithDescriptor:pd error:&err];
		if (!out) {
			throw std::runtime_error(std::string("pipeline: ") +
			                         (err ? [[err localizedDescription] UTF8String] : "unknown"));
		}
		return out;
	}

	// World (y-up) -> clip, matching scene.h's roomViewport: px = (wx-left)*sx,
	// py = (top-wy)*sy, then NDC x = 2px/W - 1 and y = 1 - 2py/H.
	static void buildProjection(float m[16], const scene::Viewport &vp, int W, int H) {
		const float sx = (float)W / vp.width;
		const float sy = (float)H / vp.height;
		const float top = vp.bottom + vp.height;
		for (int i = 0; i < 16; i++) m[i] = 0.0f;
		m[0] = 2.0f * sx / W;
		m[5] = 2.0f * sy / H;
		m[10] = 1.0f;
		m[12] = -1.0f - 2.0f * vp.left * sx / W;
		m[13] = 1.0f - 2.0f * top * sy / H;
		m[15] = 1.0f;
	}
};

} // namespace mr
