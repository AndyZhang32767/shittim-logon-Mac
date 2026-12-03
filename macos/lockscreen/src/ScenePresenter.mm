// shittim-logon / macos / lockscreen / src / ScenePresenter.mm

#import "ScenePresenter.h"

#include "engine.h"
#include "metal_renderer.h"
#include "portable/scenes.h"
#include "spine_io.h"
#include "OriginalParticleRenderer.h"

#include <memory>
#import <os/log.h>

static void logStartup(NSString *stage, CFTimeInterval start) {
    static os_log_t log = os_log_create("dev.shittim.logon.lockscreen", "startup");
    os_log(log, "%{public}@ elapsed_ms=%.1f", stage, (CACurrentMediaTime()-start)*1000);
}

spine::SpineExtension *spine::getDefaultExtension() { return new sl::FileExtension(); }

@interface ShittimScenePresenter () {
	std::unique_ptr<engine::Scene> _scene;
    std::unique_ptr<engine::Scene> _credential;
    NSString *_assetsDirectory;
    BOOL _credentialVisible;
    BOOL _usesPlana;
    float _flashTime;
    int _credentialWidth, _credentialHeight;
	std::unique_ptr<mr::Renderer> _renderer;
    std::unique_ptr<original_fx::Renderer> _particles;
	CAMetalLayer *_layer;
	CFTimeInterval _lastTime;
	BOOL _paused;
	BOOL _stopped;
	BOOL _firstFrameSent;
    CFTimeInterval _startupTime;
}
@end

@implementation ShittimScenePresenter

- (nullable instancetype)initWithAssets:(NSString *)assetsDirectory
                              sceneName:(NSString *)sceneName
                                  layer:(CAMetalLayer *)layer
                                   size:(CGSize)size
                                  scale:(CGFloat)scale
                                  error:(NSError **)error {
	self = [super init];
	if (!self) return nil;
    _startupTime = CACurrentMediaTime();

	const scenes::Resolved r = scenes::Resolve(sceneName.UTF8String ?: "");
	if (!r.ok) {
		if (error) *error = [NSError errorWithDomain:@"ShittimLockScreen"
		                                       code:1
		                                   userInfo:@{NSLocalizedDescriptionKey:
		                                                 [NSString stringWithFormat:@"unknown scene '%@'", sceneName]}];
		return nil;
	}

	_assetsDirectory = [assetsDirectory copy];
    _usesPlana = [sceneName hasPrefix:@"night_"];
	_layer = layer;
	_layer.device = MTLCreateSystemDefaultDevice();
	if (!_layer.device) {
		if (error) *error = [NSError errorWithDomain:@"ShittimLockScreen" code:2
		                                   userInfo:@{NSLocalizedDescriptionKey: @"no Metal device"}];
		return nil;
	}
	_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
	_layer.framebufferOnly = NO;   // snapshot/reply needs the readback
	_layer.opaque = YES;
	// Resolution handling: the layer's drawable is the physical pixel size the system
	// asked for (points x backing scale). Every frame draws at this size, and the camera
	// is recomputed from it each frame, so a display change or a Retina scale is never
	// cropped to the wrong aspect.
	_layer.drawableSize = CGSizeMake(size.width * scale, size.height * scale);

	try {
		_renderer = std::make_unique<mr::Renderer>(_layer.device);
        logStartup(@"Metal pipelines", _startupTime);
		const CFTimeInterval roomStart = CACurrentMediaTime();
		_scene = std::make_unique<engine::Scene>(assetsDirectory.UTF8String, r, 1.0f,
		                                        (int)_layer.drawableSize.width,
		                                        (int)_layer.drawableSize.height);
        logStartup([@"Room " stringByAppendingString:sceneName], roomStart);
	} catch (const std::exception &e) {
		if (error) *error = [NSError errorWithDomain:@"ShittimLockScreen" code:3
		                                   userInfo:@{NSLocalizedDescriptionKey:
		                                                 [NSString stringWithUTF8String:e.what()]}];
		return nil;
	}

	_lastTime = CACurrentMediaTime();
    _flashTime = -1;
	return self;
}

- (BOOL)frameCredentialWidth:(int)w height:(int)h {
    if (!_credential || w <= 0 || h <= 0) return NO;
    if (_credentialWidth == w && _credentialHeight == h) return YES;
    sl::Target scratch;
    scratch.resize((std::max)(32, (int)std::lround(320.0 * w / h)), 320);
    auto vp = scene::frameCharacter(scratch, *_credential->skeleton, _credential->renderer,
                                     0.24f, 0.70f, 0.045f);
    if (vp.width <= 0) return NO;
    _credential->vp = vp;
    _credentialWidth = w;
    _credentialHeight = h;
    return YES;
}

- (BOOL)prepareCredentialCharacter {
    if (_stopped || !_scene) return NO;
    try {
        if (!_credential) {
            scenes::Resolved model;
            model.room = _usesPlana ? "NP0035_spr" : "arona_spr";
            model.idle = 1;
            _credential = std::make_unique<engine::Scene>(_assetsDirectory.UTF8String, model);
        }
        if (!_particles) _particles = std::make_unique<original_fx::Renderer>(_layer.device);
        return [self frameCredentialWidth:(int)_layer.drawableSize.width
                                   height:(int)_layer.drawableSize.height];
    } catch (const std::exception &error) {
        NSLog(@"Shittim credential character: %s", error.what());
        return NO;
    }
}

- (BOOL)showCredentialCharacter {
    if (![self prepareCredentialCharacter]) return NO;
    if (!_credentialVisible && _particles) _particles->simulation.reset();
    _credentialVisible = YES;
    _layer.opaque = NO;
    return YES;
}

- (void)hideCredentialCharacter {
    _credentialVisible = NO;
    if (_particles) _particles->simulation.reset();
    _layer.opaque = YES;
}

- (CGRect)captionFrameForCompanion:(BOOL)companion panelSize:(CGSize)panelSize {
    auto *active = _credentialVisible ? _credential.get() : _scene.get();
    if (!active || _stopped) return CGRectNull;
    const int W = (int)std::lround(_layer.bounds.size.width);
    const int H = (int)std::lround(_layer.bounds.size.height);
    if (W <= 0 || H <= 0) return CGRectNull;
    auto &sk = *active->skeleton;
    const auto &vp = active->vp;
    auto c = scene::classify(sk);
    std::vector<bool> mask;
    if (!_credentialVisible) {
        auto *track = active->state->getCurrent(4);
        if (track && track->getAnimation()) {
            scene::animationSlots(*active->data, track->getAnimation()->getName().buffer(), mask);
            if (!companion) for (size_t i = 0; i < mask.size(); ++i) mask[i] = !mask[i];
        }
    }
    const auto *only = mask.empty() ? nullptr : &mask;
    float x0,y0,x1,y1;
    bool bounds = _credentialVisible
        ? scene::geometryWorldBounds(sk,active->renderer,x0,y0,x1,y1)
        : scene::characterWorldBounds(sk,c,x0,y0,x1,y1,only);
    if (!bounds) return CGRectNull;
    const float sx = W/vp.width, sy = H/vp.height, top = vp.bottom+vp.height;
    int ax = (int)(((x0+x1)*.5f-vp.left)*sx);
    int ay = (int)((top-y1+(y1-y0)*subtitle::kAnchorDownFrac)*sy);
    if (_credentialVisible) {
        if (auto *hip = sk.findBone("Hip")) {
            ax = (int)((hip->getWorldX()-vp.left)*sx);
            ay = (int)((top-hip->getWorldY())*sy);
        }
    }
    subtitle::Box face;
    if (!_credentialVisible && scene::faceWorldBounds(sk,c,x0,y0,x1,y1,only))
        face = {(int)((x0-vp.left)*sx),(int)((top-y1)*sy),
                (int)((x1-vp.left)*sx),(int)((top-y0)*sy)};
    subtitle::Solved solved;
    solved.panelW = (int)std::lround(panelSize.width);
    solved.panelH = (int)std::lround(panelSize.height);
    // Reserve the native login column during phase two. The Windows overlay
    // applies the same leftward/upward escape before yielding its input region.
    subtitle::Box cut = {(int)(W*.40f),(int)(H*.25f),(int)(W*.60f),(int)(H*.87f)};
    auto placement = subtitle::Place(solved,ax,ay,{0,0,W,H},&cut,
                                     _credentialVisible ? 1 : 0,&face);
    if (!placement.visible) return CGRectNull;
    const auto &p = placement.panel;
    return CGRectMake(p.left,H-p.bottom,p.w(),p.h());
}

- (CGPoint)captionAnchorForCompanion:(BOOL)companion {
    CGRect r = [self captionFrameForCompanion:companion panelSize:CGSizeMake(1,1)];
    if (CGRectIsNull(r)) return CGPointMake(-1,-1);
    return CGPointMake(CGRectGetMidX(r)/_layer.bounds.size.width,
                       CGRectGetMidY(r)/_layer.bounds.size.height);
}

- (BOOL)playWakeAnimation {
    if (_stopped || !_scene) return NO;
    return _scene->playWakeAnimation();
}

- (void)flashCharacter { _flashTime = 0; }
- (void)clearCharacterFlash { _flashTime = -1; }

- (BOOL)renderFrame {
	if (_stopped || !_scene) return NO;

	const CFTimeInterval now = CACurrentMediaTime();
	float dt = (float)(now - _lastTime);
	_lastTime = now;
	if (dt <= 0.0f || dt > 0.25f) dt = 1.0f / 60.0f;

	const int w = (int)_layer.drawableSize.width;
    const int h = (int)_layer.drawableSize.height;
    const bool foreground = _credentialVisible && [self frameCredentialWidth:w height:h];
    auto *active = foreground ? _credential.get() : _scene.get();
    if (!_paused) active->advance(dt);
    if (!foreground) active->vp = scene::roomViewport(w, h);
    if (_flashTime >= 0 && !_paused) _flashTime += dt;
    const float length = foreground ? 0.80f : 0.57f;
    const float t = _flashTime / length;
    const float flashAmount = t < 0 || t >= 1 ? 0 : foreground
        ? (t < 0.68f ? 1.0f : (1.0f - t) / 0.32f)
        : (t < 0.24f ? t / 0.24f : (1.0f - t) / 0.76f);
    if (t >= 1) _flashTime = -1;

	id<CAMetalDrawable> drawable = [_layer nextDrawable];
	if (!drawable) return NO;

	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = drawable.texture;
	pass.colorAttachments[0].loadAction = MTLLoadActionClear;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, foreground ? 0.0 : 1.0);

	id<MTLCommandBuffer> cb = [_renderer->queue() commandBuffer];
	id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];

	mr::Renderer *renderer = _renderer.get();
	auto uploader = [renderer](const sl::Image *img) -> id<MTLTexture> {
		return renderer->textureFor(img);
	};
    if (flashAmount > 0 && !foreground) {
        // Reuse the original slot ownership, in draw order. A desk in front of
        // a character is still drawn over the flash, and both characters can light up.
        auto &slots = active->skeleton->getDrawOrder();
        auto classification = scene::classify(*active->skeleton);
        std::vector<float> alpha;
        std::vector<bool> isCharacter;
        for (size_t i = 0; i < slots.size(); ++i) {
            alpha.push_back(slots[i]->getColor().a);
            isCharacter.push_back(classification.isChar[slots[i]->getData().getIndex()]);
        }
        for (size_t first = 0; first < slots.size();) {
            size_t end = first + 1;
            while (end < slots.size() && isCharacter[end] == isCharacter[first]) ++end;
            bool hasVisibleAttachment = false;
            for (size_t i = first; i < end; ++i)
                if (alpha[i] > 0.004f && slots[i]->getAttachment()) { hasVisibleAttachment = true; break; }
            if (!hasVisibleAttachment) { first = end; continue; }
            for (size_t i = 0; i < slots.size(); ++i)
                slots[i]->getColor().a = (i >= first && i < end) ? alpha[i] : 0;
            active->render();
            [self applyGainTo:active];
            const simd_float4 tint = {0.91f, 0.99f, 1.0f,
                                      isCharacter[first] ? flashAmount : 0};
            _renderer->draw(enc, active->commands, active->vp, w, h, uploader, tint);
            first = end;
        }
        for (size_t i = 0; i < slots.size(); ++i) slots[i]->getColor().a = alpha[i];
    } else {
        active->render();
        [self applyGainTo:active];
    const simd_float4 tint = {1.0f, 0.95f, 1.0f,
                                  foreground ? flashAmount : 0};
        _renderer->draw(enc, active->commands, active->vp, w, h, uploader, tint);
    }

    if (foreground && _particles) {
        if (!_paused) _particles->simulation.update(dt, w, h);
        _particles->draw(enc, w, h);
    }

	[enc endEncoding];
	[cb presentDrawable:drawable];
	[cb commit];

	if (!_firstFrameSent) {
		_firstFrameSent = YES;
		void (^handler)(void) = self.firstFrameHandler;
		self.firstFrameHandler = nil;
        logStartup(@"First frame submitted", _startupTime);
        // Reply before the next queued acquire starts loading another surface.
        // Always enqueueing this callback made one host wait for every sibling.
		if (handler) {
            if (NSThread.isMainThread) handler();
            else dispatch_async(dispatch_get_main_queue(), handler);
        }
        // Let WallpaperAgent attach the overview before preparing phase two.
        __weak ShittimScenePresenter *weakSelf = self;
        dispatch_async(dispatch_get_main_queue(), ^{
            ShittimScenePresenter *presenter = weakSelf;
            if (!presenter || presenter->_stopped || presenter->_credential) return;
            const CFTimeInterval credentialStart = CACurrentMediaTime();
            [presenter prepareCredentialCharacter];
            logStartup(@"Credential preload", credentialStart);
        });
	}
	return YES;
}

- (void)setPaused:(BOOL)paused {
	_paused = paused;
	_lastTime = CACurrentMediaTime();
}

// The scene table's per-room brightness. The baked stills multiply colour by it and leave
// alpha alone; the live path must do the identical arithmetic or the still-to-live handover
// steps in brightness. Command colours are packed ARGB (drawSkeleton in raster.h reads them
// that way), so only the three colour bytes are scaled. Idempotent per command list, because
// `render()` rebuilds the commands from the skeleton each frame before this runs.
- (void)applyGainTo:(engine::Scene *)scene {
	if (!scene || scene->gain == 1.0f) return;
	const float g = scene->gain;
	for (spine::RenderCommand *cmd = scene->commands; cmd; cmd = cmd->next) {
		for (int i = 0; i < cmd->numVertices; i++) {
			uint32_t c = cmd->colors[i];
			const uint32_t a = (c >> 24) & 0xFF;
			uint32_t r = (uint32_t)(((c >> 16) & 0xFF) * g + 0.5f);
			uint32_t gg = (uint32_t)(((c >> 8) & 0xFF) * g + 0.5f);
			uint32_t b = (uint32_t)((c & 0xFF) * g + 0.5f);
			r = r > 255 ? 255 : r; gg = gg > 255 ? 255 : gg; b = b > 255 ? 255 : b;
			cmd->colors[i] = (a << 24) | (r << 16) | (gg << 8) | b;
		}
	}
}

- (nullable NSData *)renderOffscreenRGBAWithWidth:(int *)outWidth height:(int *)outHeight {
    return [self renderRoomRGBAWithWidth:outWidth height:outHeight backgroundOnly:NO];
}
- (nullable NSData *)renderBackgroundRGBAWithWidth:(int *)outWidth height:(int *)outHeight {
    return [self renderRoomRGBAWithWidth:outWidth height:outHeight backgroundOnly:YES];
}
- (nullable NSData *)renderRoomRGBAWithWidth:(int *)outWidth height:(int *)outHeight backgroundOnly:(BOOL)backgroundOnly {
	if (_stopped || !_scene || !_renderer) return nil;
	const int W = (int)_layer.drawableSize.width;
	const int H = (int)_layer.drawableSize.height;
	if (W <= 0 || H <= 0) return nil;

	id<MTLDevice> device = _layer.device;
	MTLTextureDescriptor *td =
	    [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
	                                                       width:W height:H mipmapped:NO];
	td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
	td.storageMode = MTLStorageModeManaged;
	id<MTLTexture> target = [device newTextureWithDescriptor:td];

    std::vector<float> slotAlpha;
    auto &slots = _scene->skeleton->getSlots();
    if (backgroundOnly) {
        auto classification = scene::classify(*_scene->skeleton);
        for (size_t i=0;i<slots.size();++i) {
            slotAlpha.push_back(slots[i]->getColor().a);
            if (classification.isChar[i]) slots[i]->getColor().a=0;
        }
    }
	_scene->render();
	_scene->vp = scene::roomViewport(W, H);
	[self applyGainTo:_scene.get()];

	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = target;
	pass.colorAttachments[0].loadAction = MTLLoadActionClear;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);

	id<MTLCommandBuffer> cb = [_renderer->queue() commandBuffer];
	id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
	mr::Renderer *renderer = _renderer.get();
	auto uploader = [renderer](const sl::Image *img) -> id<MTLTexture> {
		return renderer->textureFor(img);
	};
	_renderer->draw(enc, _scene->commands, _scene->vp, W, H, uploader);
    if (backgroundOnly) for (size_t i=0;i<slots.size();++i) slots[i]->getColor().a=slotAlpha[i];
	[enc endEncoding];

	id<MTLBuffer> readback = [device newBufferWithLength:(NSUInteger)W * H * 4
	                                             options:MTLResourceStorageModeShared];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:target sourceSlice:0 sourceLevel:0
	          sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, H, 1)
	               toBuffer:readback destinationOffset:0
	  destinationBytesPerRow:(NSUInteger)W * 4 destinationBytesPerImage:(NSUInteger)W * H * 4];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];

	const uint8_t *bgra = (const uint8_t *)readback.contents;
	NSMutableData *out = [NSMutableData dataWithLength:(NSUInteger)W * H * 4];
	uint8_t *rgba = (uint8_t *)out.mutableBytes;
	for (size_t i = 0; i < (size_t)W * H * 4; i += 4) {
		const unsigned a = bgra[i + 3];
		for (int c = 0; c < 3; c++) {
			const int src = c == 0 ? bgra[i + 2] : c == 1 ? bgra[i + 1] : bgra[i + 0];
			const int over = a ? (int)src * 255 / (int)a : 0;
			rgba[i + c] = (uint8_t)(over > 255 ? 255 : over);
		}
		rgba[i + 3] = (uint8_t)a;
	}
	if (outWidth) *outWidth = W;
	if (outHeight) *outHeight = H;
	return out;
}

- (void)stop {
	if (_stopped) return;
	_stopped = YES;
	_particles.reset();
	_credential.reset();
	_scene.reset();
	_renderer.reset();
}

@end
