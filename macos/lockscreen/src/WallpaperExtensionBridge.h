// shittim-logon / macos / lockscreen / src / WallpaperExtensionBridge.h
//
// The private macOS wallpaper-hosting ABI, resolved and checked at runtime before use.
// The protocol reference is kageroumado/phosphene (MIT); its selector list was read
// from the system's WallpaperExtensionKit.WallpaperExtensionXPCProtocol. Every selector
// the system declares is declared here with the same argument and reply shapes: a
// selector missing from the exported interface invalidates the agent's connection, and
// a declared selector the exported object lacks raises an uncaught exception.
//
// Verified against macOS 26 (the release this port targets). If a future release runs a
// different selector set, `verifyXPCProtocol` (Swift side) logs the drift.

#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>

// The remote compositor context the system hosts a wallpaper in. Private.
@interface CAContext : NSObject
@property(nonatomic, readonly) unsigned int contextId;
@property(nonatomic, retain) CALayer *layer;
- (void)invalidate;
@end

@protocol ShittimWallpaperXPCProtocol <NSObject>
- (void)acquireWithId:(id)identifier request:(id)request reply:(void (^)(id, NSError *))reply;
- (void)updateWithId:(id)identifier request:(id)request reply:(void (^)(NSError *))reply;
- (void)invalidateWithId:(id)identifier reply:(void (^)(NSError *))reply;
- (void)snapshotWithId:(id)identifier reply:(void (^)(id, NSError *))reply;
- (void)provideSettingsViewModelsWithContentTypes:(id)types reply:(void (^)(id, NSError *))reply;
- (void)isChoiceDownloadedWith:(id)choiceID reply:(void (^)(id, NSError *))reply;
- (void)selectedChoicesDidChangeFor:(id)identifier reply:(void (^)(NSError *))reply;
- (void)migrateSelectedChoiceFor:(id)choiceID reply:(void (^)(id, NSError *))reply;
- (void)addChoiceRequestWithChoiceRequest:(id)choiceRequest onBehalfOfProcess:(id)process reply:(void (^)(id, NSError *))reply;
- (void)canSkipShuffledContentWithId:(id)identifier reply:(void (^)(BOOL, NSError *))reply;
- (void)skipShuffledContentWithId:(id)identifier reply:(void (^)(NSError *))reply;
- (void)removeChoiceRequestWithChoiceRequest:(id)choiceRequest reply:(void (^)(NSError *))reply;
- (NSProgress *)downloadWithChoiceID:(id)choiceID reply:(void (^)(NSError *))reply;
- (void)cancelDownloadFor:(id)choiceID reply:(void (^)(NSError *))reply;
- (void)pauseDownloadFor:(id)choiceID reply:(void (^)(NSError *))reply;
- (void)resumeDownloadFor:(id)choiceID reply:(void (^)(NSError *))reply;
- (void)removeDownloadFor:(id)choiceID reply:(void (^)(NSError *))reply;
- (void)invokeContextMenuActionWithMenuItemID:(NSString *)itemID groupItemID:(NSString *)groupItemID reply:(void (^)(NSError *))reply;
- (void)migrateFrom:(id)from to:(id)to reply:(void (^)(NSError *))reply;
- (void)handleDebugRequestFor:(id)request reply:(void (^)(id, NSError *))reply;
- (void)handleNotificationWithNamed:(NSString *)name reply:(void (^)(NSError *))reply;
@end

// The renderer bridge, exposed to Swift.
#import "ScenePresenter.h"
