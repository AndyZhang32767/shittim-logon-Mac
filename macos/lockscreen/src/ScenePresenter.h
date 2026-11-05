// shittim-logon / macos / lockscreen / src / ScenePresenter.h
//
// The bridge between the Swift wallpaper extension and the C++/Objective-C++ Spine
// renderer the rest of this port already has. The extension speaks Swift and XPC; the
// scene engine is engine.h + metal_renderer.h + sprite_renderer.h. This presents one
// scene into a CAMetalLayer the extension owns, and tells the extension when the first
// frame is on screen.
//
// It is the same rendering path as the `.saver` (and the stills `render_still` bakes),
// so the lock screen shows what the earlier port verified.

#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>

NS_ASSUME_NONNULL_BEGIN

@interface ShittimScenePresenter : NSObject

/// Loads `assetsDirectory`'s scene `sceneName` (one of the names `scenes::Table()`
/// knows) and draws it into `layer`. `size` is in points, `scale` the backing scale;
/// the layer's drawable is `size * scale`.
///
/// Throws (Swift) / returns nil with `error` (Obj-C) when the scene cannot be loaded,
/// rather than leaving the lock screen on a layer that never draws.
- (nullable instancetype)initWithAssets:(NSString *)assetsDirectory
                              sceneName:(NSString *)sceneName
                                  layer:(CAMetalLayer *)layer
                                   size:(CGSize)size
                                  scale:(CGFloat)scale
                                  error:(NSError **)error NS_SWIFT_NAME(init(assets:sceneName:layer:size:scale:));

/// Draws the next frame. Safe to call from a display link or a timer; the extension
/// owns the cadence. Returns NO when the layer has no drawable this tick.
- (BOOL)renderFrame;
- (BOOL)playWakeAnimation;
- (void)flashCharacter;
- (void)clearCharacterFlash;
- (BOOL)showCredentialCharacter;
- (void)hideCredentialCharacter;
/// Normalized position from the lower left; invalid when no head is visible.
- (CGPoint)captionAnchorForCompanion:(BOOL)companion NS_SWIFT_NAME(captionAnchor(forCompanion:));

- (CGRect)captionFrameForCompanion:(BOOL)companion panelSize:(CGSize)panelSize
    NS_SWIFT_NAME(captionFrame(forCompanion:panelSize:));

/// Pauses/resumes animation without tearing down the scene (display sleep, session
/// inactive). A paused presenter still draws the held frame when asked to.
- (void)setPaused:(BOOL)paused;

/// Releases the scene and stops drawing. Idempotent.
- (void)stop;

/// Draws one frame into an offscreen target of the layer's drawable size and returns
/// it as a straight-alpha RGBA buffer (row-major, `width*height*4` bytes). This is the
/// check path: it reads back what the renderer produced rather than what the window
/// server shows, the same answer the stills bake with. Returns nil on failure.
- (nullable NSData *)renderOffscreenRGBAWithWidth:(int *)outWidth height:(int *)outHeight;
- (nullable NSData *)renderBackgroundRGBAWithWidth:(int *)outWidth height:(int *)outHeight;

/// Called once, on the main queue, with the first frame drawn into the layer. The
/// extension's `acquire` reply waits for this.
@property(nonatomic, copy, nullable) void (^firstFrameHandler)(void);

@end

NS_ASSUME_NONNULL_END
