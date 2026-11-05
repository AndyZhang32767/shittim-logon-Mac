// shittim-logon / macos / lockscreen / src / WallpaperRuntime.swift
//
// Runtime helpers shared by the extension: logging, the exchange directory the app and
// the extension agree on, reading the published configuration, and the private reply
// boxes the system's XPC expects. Everything here reads only what a scene needs; the
// values the host sends (identifiers, sizes) are not logged.

import Foundation
import CoreGraphics
import QuartzCore
import OSLog

enum WallpaperRuntime {
  private static let logger = Logger(subsystem: "dev.shittim.logon.lockscreen", category: "runtime")

  static func log(_ message: String) {
    logger.notice("\(message, privacy: .public)")
  }

  // Keep the system XPC classes loaded for the lifetime of the extension.
  private static let wallpaperFramework = dlopen(
    "/System/Library/PrivateFrameworks/WallpaperExtensionKit.framework/WallpaperExtensionKit",
    RTLD_LAZY)

  static func loadWallpaperFramework() throws {
    guard wallpaperFramework != nil,
          NSClassFromString("WallpaperCreationRequestXPC") != nil,
          NSClassFromString("WallpaperRemoteContextXPC") != nil else {
      throw failure("The system wallpaper XPC classes are unavailable.")
    }
  }

  // MARK: Exchange directory

  /// The account's real home: inside a sandbox `NSHomeDirectory()` names the container,
  /// and both the app and the extension must agree on one directory. It lies outside both
  /// sandbox containers because macOS prompts for "data from other apps" when one touches
  /// the other's container.
  static let exchange: URL = {
    #if SHITTIM_PHASE_PREVIEW
    // The preview reads repository assets without publishing or changing settings.
    if let directory = ProcessInfo.processInfo.environment["SHITTIM_PREVIEW_ROOT"] {
      return URL(fileURLWithPath: directory, isDirectory: true)
    }
    #endif
    let home: URL
    if let entry = getpwuid(getuid()), let dir = entry.pointee.pw_dir {
      home = URL(fileURLWithPath: String(cString: dir), isDirectory: true)
    } else {
      home = FileManager.default.homeDirectoryForCurrentUser
    }
    return home.appendingPathComponent(
      "Library/Application Support/ShittimLogon/LockScreenExchange", isDirectory: true)
  }()

  static func asset(_ relativePath: String) throws -> URL {
    let root = exchange.resolvingSymlinksInPath().standardizedFileURL
    let file = root.appendingPathComponent(relativePath).resolvingSymlinksInPath().standardizedFileURL
    guard file == root || file.path.hasPrefix(root.path + "/") else {
      throw failure("A configuration path points outside the exchange directory.")
    }
    return file
  }

  static func failure(_ message: String) -> NSError {
    NSError(domain: "ShittimLockScreen", code: 1,
            userInfo: [NSLocalizedDescriptionKey: message])
  }

  // MARK: Configuration

  static let configurationVersion = 1
  static let changedNotification = "dev.shittim.logon.lockscreen.changed"

  static func configuration() throws -> LockScreenConfiguration {
    let url = exchange.appendingPathComponent("configuration.json")
    let data = try Data(contentsOf: url)
    let config = try JSONDecoder().decode(LockScreenConfiguration.self, from: data)
    guard config.version <= configurationVersion else {
      throw failure("Unsupported lock-screen configuration version \(config.version).")
    }
    return config
  }

  // MARK: Private request/reply boxes

  /// One of the system's private XPC reply classes, with one stored field at `offset`.
  private static func storage(className: String, member: String, count: Int) throws -> (AnyClass, Int) {
    guard let cls = NSClassFromString(className) else {
      throw failure("This macOS release does not define \(className).")
    }
    guard let ivar = class_getInstanceVariable(cls, member) else {
      throw failure("\(className) has no field '\(member)' on this macOS release.")
    }
    let offset = ivar_getOffset(ivar)
    let size = class_getInstanceSize(cls)
    guard offset == MemoryLayout<UnsafeRawPointer>.size,
          offset + count == size || (count == 4 && offset + 8 == size) else {
      throw failure("Unsupported macOS wallpaper payload layout: \(className).\(member).")
    }
    return (cls, offset)
  }

  /// `WallpaperRemoteContextXPC` wrapping a `contextId`. The host reads it back to attach
  /// to the CAContext this extension created.
  static func contextReply(_ contextID: UInt32) throws -> AnyObject {
    let (cls, offset): (AnyClass, Int) = try storage(
      className: "WallpaperRemoteContextXPC", member: "box", count: MemoryLayout<UInt32>.size)
    guard let raw = class_createInstance(cls, 0) else {
      throw failure("Cannot allocate the wallpaper context reply.")
    }
    let object = raw as AnyObject
    Unmanaged.passUnretained(object).toOpaque().advanced(by: offset)
      .storeBytes(of: contextID, as: UInt32.self)
    return object
  }

  /// `WallpaperSnapshotXPC` wrapping a retained IOSurface pointer.
  static func snapshotReply(_ surface: IOSurface) throws -> AnyObject {
    let (cls, offset): (AnyClass, Int) = try storage(
      className: "WallpaperSnapshotXPC", member: "rawValue", count: MemoryLayout<UnsafeMutableRawPointer>.size)
    guard let raw = class_createInstance(cls, 0) else {
      throw failure("Cannot allocate the wallpaper snapshot reply.")
    }
    let object = raw as AnyObject
    let retained = Unmanaged.passRetained(surface).toOpaque()
    Unmanaged.passUnretained(object).toOpaque().advanced(by: offset)
      .storeBytes(of: retained, as: UnsafeMutableRawPointer.self)
    return object
  }

  /// Reads the `destination`, `size`, `scaleFactor` a creation request carries. The
  /// request type is private, so its fields are read reflectively, the way the app reads
  /// the system's store.
  static func creationRequest(_ request: Any) -> (displayID: UInt32?, size: CGSize,
                                                 scale: CGFloat, preview: Bool)? {
    guard let destination = field("destination", in: request),
          let size = field("size", in: destination) as? CGSize,
          let scale = field("scaleFactor", in: destination) as? CGFloat
    else { return nil }
    let displayID = field("directDisplayID", in: destination) as? UInt32
    let preview = field("isPreview", in: request) as? Bool ?? false
    return (displayID, size, scale, preview)
  }

  static func identifier(_ value: Any?, depth: Int = 0) -> UUID? {
    guard let value, depth < 8 else { return nil }
    if let uuid = value as? UUID { return uuid }
    if let data = value as? Data, let uuid = UUID(uuidString: String(decoding: data, as: UTF8.self)) {
      return uuid
    }
    if let string = value as? String { return UUID(uuidString: string) }
    // WallpaperIDXPC carries the UUID inside a private wrapper.
    for child in Mirror(reflecting: value).children {
      if let id = identifier(child.value, depth: depth + 1) { return id }
    }
    return nil
  }

  /// Look through the wrappers used by different macOS wallpaper request versions.
  static func field(_ name: String, in value: Any, depth: Int = 0) -> Any? {
    guard depth < 8 else { return nil }
    var levels: [Mirror] = []
    var level: Mirror? = Mirror(reflecting: value)
    while let mirror = level, levels.count < 8 {
      if let child = mirror.children.first(where: { $0.label == name }) {
        return child.value
      }
      levels.append(mirror)
      level = mirror.superclassMirror
    }
    for mirror in levels {
      for child in mirror.children {
        if let result = field(name, in: child.value, depth: depth + 1) { return result }
      }
    }
    return nil
  }

}

/// What the app publishes to the extension. Mirrors the app side one-to-one; only the
/// fields a Spine scene uses are present, and a newer app version may add more.
struct LockScreenConfiguration: Codable, Equatable {
  var version: Int = WallpaperRuntime.configurationVersion
  var revision: String = UUID().uuidString
  var scenes: [LockScreenScene]
}

struct LockScreenScene: Codable, Equatable {
  var displayID: UInt32
  var title: String
  /// Relative path under the exchange directory to the assets folder the Spine scene
  /// reads (its .atlas/.skel/.png pages).
  var assetsPath: String
  /// One of the names `scenes::Table()` knows (`night_1` … `day_4`).
  var sceneName: String
  var paused: Bool
}
