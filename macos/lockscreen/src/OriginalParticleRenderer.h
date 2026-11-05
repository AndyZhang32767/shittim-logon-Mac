#pragma once
#import <Metal/Metal.h>
#include <simd/simd.h>
#include <stdexcept>
#include "OriginalParticles.h"

namespace original_fx {
class Renderer {
    struct Vertex { simd_float2 position, uv; simd_float4 color; };
    id<MTLRenderPipelineState> corePipeline, glowPipeline;
    id<MTLTexture> glowTexture;
    id<MTLDevice> device;
    static float segment(simd_float2 p, simd_float2 a, simd_float2 b) {
        auto e = b - a;
        float t = std::clamp(simd_dot(p - a, e) / simd_dot(e, e), 0.0f, 1.0f);
        return simd_length(p - a - e * t);
    }
public:
    Particles simulation;
    explicit Renderer(id<MTLDevice> metalDevice) : device(metalDevice) {
        NSString *source = @R"(
#include <metal_stdlib>
using namespace metal;
struct Vertex { float2 position, uv; float4 color; };
struct Out { float4 position [[position]]; float2 uv; float4 color; };
vertex Out particleVertex(uint i [[vertex_id]], const device Vertex *v [[buffer(0)]],
                          constant float2 &viewport [[buffer(1)]]) {
    Out o; o.position = float4(v[i].position / viewport * float2(2,-2) + float2(-1,1),0,1);
    o.uv = v[i].uv; o.color = v[i].color; return o;
}
fragment float4 particleCore(Out v [[stage_in]]) { return v.color; }
fragment float4 particleGlow(Out v [[stage_in]], texture2d<float> tex [[texture(0)]]) {
    constexpr sampler s(filter::linear, address::clamp_to_edge);
    float3 sampled = tex.sample(s, v.uv).rgb;
    float intensity = (sampled.r + sampled.g + sampled.b) / 3;
    float a = intensity * v.color.a;
    return float4(v.color.rgb, a);
}
)";
        NSError *error = nil;
        id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
        if (!library) throw std::runtime_error(error.localizedDescription.UTF8String);
        for (int glow = 0; glow < 2; ++glow) {
            auto *d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [library newFunctionWithName:@"particleVertex"];
            d.fragmentFunction = [library newFunctionWithName:glow ? @"particleGlow" : @"particleCore"];
            auto *a = d.colorAttachments[0];
            a.pixelFormat = MTLPixelFormatBGRA8Unorm;
            a.blendingEnabled = YES;
            a.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
            a.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            a.sourceAlphaBlendFactor = MTLBlendFactorOne;
            a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            auto pipeline = [device newRenderPipelineStateWithDescriptor:d error:&error];
            if (!pipeline) throw std::runtime_error(error.localizedDescription.UTF8String);
            if (glow) glowPipeline = pipeline; else corePipeline = pipeline;
        }
        // Original 128x128 glow generator: triangle (0,-1),(-.85,.85),(.85,.85),
        // coordinate scale .46, exponential edge falloff .26, cutoff .0025.
        std::vector<uint8_t> pixels(128 * 128 * 4);
        const simd_float2 a = {0,-1}, b = {-0.85f,0.85f}, c = {0.85f,0.85f};
        for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x) {
            simd_float2 p = {((x + .5f)/128*2-1)/.46f, ((y + .5f)/128*2-1)/.46f};
            float d = std::min({segment(p,a,b), segment(p,b,c), segment(p,c,a)});
            bool inside = p.y <= .85f && p.y >= -1 && std::abs(p.x) <= (p.y+1)*.85f/1.85f;
            float intensity = inside ? 1 : std::exp(-d/.26f);
            uint8_t value = intensity < .0025f ? 0 : uint8_t(intensity*255+.5f);
            for (int channel = 0; channel < 4; ++channel) pixels[(y*128+x)*4+channel] = value;
        }
        auto *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                  width:128 height:128 mipmapped:NO];
        glowTexture = [device newTextureWithDescriptor:td];
        [glowTexture replaceRegion:MTLRegionMake2D(0,0,128,128) mipmapLevel:0
                         withBytes:pixels.data() bytesPerRow:128*4];
    }
    void draw(id<MTLRenderCommandEncoder> enc, float w, float h) {
        static const simd_float3 colors[] = {{236/255.f,195/255.f,1}, {1,192/255.f,216/255.f},
                                           {246/255.f,232/255.f,1}};
        std::vector<Vertex> glow, core;
        auto append = [](std::vector<Vertex> &v, simd_float2 p, simd_float2 uv, simd_float4 color) {
            v.push_back({p,uv,color});
        };
        for (const auto &p : simulation.items) {
            float alpha = Particles::alpha(p);
            if (alpha <= .002f) continue;
            float cs = std::cos(p.angle), sn = std::sin(p.angle), squash = Particles::squash(p);
            auto point = [&](float x, float y) -> simd_float2 {
                return {p.x + cs*x - sn*y, p.y + sn*x + cs*y};
            };
            auto rgb = colors[p.color];
            simd_float4 color = {rgb.x,rgb.y,rgb.z,alpha};
            float extent = p.size * 20 * 2.2f;
            simd_float2 corners[] = {point(-extent*squash,-extent), point(extent*squash,-extent),
                                     point(extent*squash,extent), point(-extent*squash,extent)};
            simd_float2 uv[] = {{0,0},{1,0},{1,1},{0,1}};
            color.w = alpha*.55f;
            for (int i : {0,1,2,0,2,3}) append(glow,corners[i],uv[i],color);
            color.w = alpha;
            append(core,point(0,-20*p.size),simd_float2{0,0},color);
            append(core,point(-17*p.size*squash,17*p.size),simd_float2{0,0},color);
            append(core,point(17*p.size*squash,17*p.size),simd_float2{0,0},color);
        }
        auto vertices = [device newBufferWithLength:sizeof(Vertex)*30*9 options:MTLResourceStorageModeShared];
        auto *out = static_cast<Vertex *>(vertices.contents);
        std::copy(glow.begin(),glow.end(),out);
        std::copy(core.begin(),core.end(),out+glow.size());
        const simd_float2 viewport = {w,h};
        [enc setVertexBuffer:vertices offset:0 atIndex:0];
        [enc setVertexBytes:&viewport length:sizeof(viewport) atIndex:1];
        [enc setFragmentTexture:glowTexture atIndex:0];
        [enc setCullMode:MTLCullModeNone];
        [enc setRenderPipelineState:glowPipeline];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:glow.size()];
        [enc setRenderPipelineState:corePipeline];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:glow.size() vertexCount:core.size()];
    }
};
}
