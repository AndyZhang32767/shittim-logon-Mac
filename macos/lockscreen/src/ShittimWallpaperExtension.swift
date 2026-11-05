// shittim-logon / macos / lockscreen / src / ShittimWallpaperExtension.swift
//
// The lock-screen wallpaper extension. macOS hosts this through the `com.apple.wallpaper`
// ExtensionKit extension point and draws what it returns in a remote CAContext on the
// lock screen (and, if enabled, as the screen saver).
//
// The path, end to end:
//
//   WallpaperAgent ──XPC──▶ WallpaperHandler.acquire(id,request,reply)
//                              │  resolve the scene for this display from configuration.json
//                              ▼
//                         WallpaperSurface: CAContext (remote) ─ CAMetalLayer ─ ShittimScenePresenter
//                              │  first frame drawn into the layer
//                              ▼
//                         reply(WallpaperRemoteContextXPC(contextId))
//                              │
//   WallpaperAgent attaches to the CAContext and composites it on the lock screen.
//
// Deliberately absent, and why: no input (the lock screen's password field is the
// system's), no networking. This extension draws
// one Spine scene per display and nothing else.

import AppKit
import AVFoundation
import CoreVideo
import CoreText
import CoreImage
import ExtensionFoundation
import IOSurface
import ImageIO
import QuartzCore

// MARK: - Surface

/// One display's compositor surface. One WallpaperID is one CAContext; a CAContext is
/// never shared across Spaces.
@MainActor
final class WallpaperSurface {
  let context: CAContext
  let root: CALayer
  let displayID: UInt32?
  let size: CGSize
  let scale: CGFloat
  let preview: Bool
  private(set) var scene: LockScreenScene
  private var presenter: ShittimScenePresenter?
  private var renderLayer: CAMetalLayer?
  private var poster: IOSurface?
  private var presentation = "unknown"
  private var acceptsLockPhase = false
  private var nextVisibilityCheck: TimeInterval = 0
  private static let visibilityFile = WallpaperRuntime.exchange
    .appendingPathComponent("password-field-visible")
  private var activity = "unknown"
  private var lastPhase: String?
  private var captionLayer: CALayer?
  private var captionTextLayer: CATextLayer?
  private var captionFont: NSFont?
  private var pendingScene: LockScreenScene?
  private var credentialBackdrop: CALayer?
  private var captionSequence: Task<Void, Never>?
  private var credentialEntrance: Task<Void, Never>?
  private var roomConversation: Task<Void, Never>?
  private var captionText = ""
  private var captionStarted: TimeInterval = 0
  private var captionSleepBegan: TimeInterval?
  private var captionCharacterCount = -1

  private enum LockCaptionPhase { case none, screensaver, credentials }
  private var captionPhase = LockCaptionPhase.none

  private static var firstVoice: AVAudioPlayer?
  static var preferences = LockScreenPreferences()
  static func applyVoiceVolume() {
    let enabled = FileManager.default.fileExists(atPath:
      WallpaperRuntime.exchange.appendingPathComponent("first-stage-voice").path)
    let gain = enabled ? voiceGain : 0
    if let firstVoice, abs(firstVoice.volume - gain) > 0.001 {
      firstVoice.setVolume(gain, fadeDuration: 0.08)
    }
  }
  private static var voiceGain: Float {
    let value = Float(preferences.voiceVolume) / 100
    return value * value * 0.65
  }

  var allowsBGM: Bool {
    !preview && !stopped && !displaySleeping && captionPhase != .none && !scene.paused
  }
  var isVoicePlaying: Bool {
    Self.firstVoice?.isPlaying == true && (Self.firstVoice?.volume ?? 0) > 0
  }
  private static var roomClipsAttempted: Set<String> = []
  private static var voiceAttempted = false
  private static var credentialVoiceAttempted = false
  private static var wakeVoiceAttempted = false
  private var captionUsesCompanion = false
  private var captionIsForeground = false
  private static var voicePausedForSleep = false

  static func resetFirstVoice() {
    firstVoice?.stop()
    firstVoice = nil
    voiceAttempted = false
    roomClipsAttempted.removeAll()
    credentialVoiceAttempted = false
    wakeVoiceAttempted = false
    voicePausedForSleep = false
  }

  // Text is taken from the original Windows clip table. The scene association
  // follows the visible actors and pose, using the matching recording family.
  private struct Dialogue {
    let clip: String
    let subtitle: String
    let companion: Bool

    init(_ clip: String, _ subtitle: String, companion: Bool = false) {
      self.clip = clip
      self.subtitle = subtitle
      self.companion = companion
    }

    static let aronaGreeting = Self("Arona_Work_In_1", "我等您很久啦！")
    // The recording and subtitle pair visible in IMG_0549.MOV; confirmed
    // against the original Windows release's embedded dialogue table.
    static let planaGreeting = Self("NP0035_Work_In_4", "待机中，存在大量待解决事件。")
    static let room: [String: Self] = [
      "day_1": .init("Arona_Work_Sleep_In_1", "唔姆…草莓牛奶…嘿嘿。"),
      "day_2": .init("Arona_Work_Sleep_In_2", "吃不下那么多啦…"),
      "day_3": .init("Arona_Work_Watch_In_1", "嗯，很好！今天也是好天气呢。"),
      "day_4": .init("Arona_Work_Sit_In_1", "啦啦～♬"),
      "night_1": .init("NP0035_Work_Cabinet_In_1", "这个地方，原来是这样呢。"),
      "night_2": .init("NP0035_Work_Sit_In_1", "嗯..."),
      "night_3": .init("Arona_Work_PlanaSitPeek_In_1_1", "盯——", companion: true),
      "night_4": .init("NP0035_Work_Umbrella_In_1", "要是下雨了就用这个..."),
      "night_5": .init("Arona_Work_PlanaWatchSky_In_1_1", "那个，看得见吗？普拉娜酱？")
    ]
    // The Windows scene cue table uses a shared "啊..." string for the five
    // Plana exits. Arona's room families have their own variants.
    static let wake: [String: Self] = [
      "day_1": .init("Arona_Work_Sleep_Exit_2", "啊呀！？"),
      "day_2": .init("Arona_Work_Sleep_Exit_2", "啊呀！？"),
      "day_3": .init("Arona_Work_Watch_Exit_1", "啊！"),
      "day_4": .init("Arona_Work_Sit_Exit_3", "啊！"),
      "night_1": .init("NP0035_Work_Cabinet_Exit_1", "啊..."),
      "night_2": .init("NP0035_Work_Sit_Exit_1", "啊..."),
      "night_3": .init("NP0035_Work_PlanaSitPeek_Exit_1", "啊..."),
      "night_4": .init("NP0035_Work_Umbrella_Exit_1", "啊..."),
      "night_5": .init("NP0035_Work_PlanaWatchSky_Exit_1", "啊...")
    ]
  }

  private var roomDialogue: Dialogue { Dialogue.room[scene.sceneName] ?? .aronaGreeting }

  private func startRoomConversation() {
    roomConversation?.cancel()
    roomConversation = Task { @MainActor [weak self] in
      guard let self else { return }
      var lines = [self.roomDialogue]
      if self.scene.sceneName == "night_3" {
        lines.append(Dialogue("NP0035_Work_PlanaSitPeek_In_1_2", "嗯..."))
      }
      if self.scene.sceneName == "night_5" {
        lines.append(Dialogue("NP0035_Work_PlanaWatchSky_In_1_2", "是那个东西吗？前辈。"))
        lines.append(Dialogue("Arona_Work_PlanaWatchSky_In_1_3", "对！就是那个！"))
      }
      for line in lines {
        guard !Task.isCancelled, self.captionPhase == .screensaver else { return }
        let duration = self.showDialogue(line, allowVoice: true)
        var remaining = duration
        var lastTick = ProcessInfo.processInfo.systemUptime
        while remaining > 0 {
          do { try await Task.sleep(for: .milliseconds(100)) } catch { return }
          guard self.captionPhase == .screensaver else { return }
          let now = ProcessInfo.processInfo.systemUptime
          if !self.displaySleeping && !self.scene.paused { remaining -= now - lastTick }
          lastTick = now
        }
      }
    }
  }

  private var captionDeadline: TimeInterval?
  private var captionTimeRemaining: TimeInterval?
  private var displaySleeping = false
  private var phaseOneDialoguePending = false

  @discardableResult
  private func showDialogue(_ line: Dialogue, allowVoice: Bool, wake: Bool = false) -> TimeInterval {
    let url = try? WallpaperRuntime.asset(scene.assetsPath + "/voice/" + line.clip + ".mp3")
    let player = url.flatMap { try? AVAudioPlayer(contentsOf: $0) }
    let duration = wake ? max(0.60, (player?.duration ?? 0.45) + 0.12)
                        : (player.map { max(2, $0.duration + 0.5) } ?? 2.5)
    captionUsesCompanion = line.companion
    showCaption(line.subtitle, foreground: captionPhase == .credentials && !wake)
    scheduleCaptionEnd(after: duration)
    let credential = captionPhase == .credentials
    let attempted = wake ? Self.wakeVoiceAttempted
                         : (credential ? Self.credentialVoiceAttempted : Self.roomClipsAttempted.contains(line.clip))
    if allowVoice, !attempted {
      if wake { Self.wakeVoiceAttempted = true }
      else if credential { Self.credentialVoiceAttempted = true }
      else { Self.voiceAttempted = true; Self.roomClipsAttempted.insert(line.clip) }
      if FileManager.default.fileExists(atPath:
        WallpaperRuntime.exchange.appendingPathComponent("first-stage-voice").path
      ), let player {
        player.volume = 0
        if player.play() {
          Self.firstVoice = player
          player.setVolume(Self.voiceGain, fadeDuration: 0.025)
        }
      }
    }
    WallpaperRuntime.log("subtitle clip=\(line.clip) duration=\(duration) audio=\(player?.isPlaying == true)")
    return duration
  }

  private func scheduleCaptionEnd(after duration: TimeInterval) {
    captionSequence?.cancel()
    captionDeadline = ProcessInfo.processInfo.systemUptime + duration
    captionSequence = Task { @MainActor [weak self] in
      do { try await Task.sleep(for: .seconds(duration)) } catch { return }
      self?.removeCaption()
    }
  }

  private func showScreenSaverPhase(displayAsleep: Bool) {
    guard captionPhase != .screensaver else { return }
    if captionPhase == .credentials {
      Self.firstVoice?.stop()
      Self.firstVoice = nil
      Self.voicePausedForSleep = false
      Self.wakeVoiceAttempted = false
      Self.credentialVoiceAttempted = false
    }
    clearLockCaptions()
    captionPhase = .screensaver
    phaseOneDialoguePending = displayAsleep
    if !displayAsleep {
      presenter?.flashCharacter()
      startRoomConversation()
    }
    WallpaperRuntime.log("phase1 trigger=\(presentation == "idle" ? "system-idle" : "lock-overview")")
  }

  func handleDisplayPower(_ sleeping: Bool) {
    setPaused(sleeping || scene.paused)
    guard sleeping != displaySleeping else { return }
    displaySleeping = sleeping
    if sleeping {
      captionSleepBegan = ProcessInfo.processInfo.systemUptime
      if let deadline = captionDeadline {
        captionTimeRemaining = max(0, deadline - ProcessInfo.processInfo.systemUptime)
        captionDeadline = nil
        captionSequence?.cancel()
      }
      if captionPhase != .none, Self.firstVoice?.isPlaying == true {
        Self.firstVoice?.pause()
        Self.voicePausedForSleep = true
      }
      return
    }
    if let began = captionSleepBegan {
      captionStarted += ProcessInfo.processInfo.systemUptime - began
      captionSleepBegan = nil
    }
    if let remaining = captionTimeRemaining {
      captionTimeRemaining = nil
      scheduleCaptionEnd(after: remaining)
    } else if captionPhase == .screensaver && phaseOneDialoguePending {
      phaseOneDialoguePending = false
      startRoomConversation()
    }
    if captionPhase != .none, Self.voicePausedForSleep {
      _ = Self.firstVoice?.play()
      Self.voicePausedForSleep = false
    }
  }

  private func showCredentialPhase() {
    guard !stopped, !preview, captionPhase != .credentials else { return }
    clearLockCaptions()
    captionPhase = .credentials
    Self.firstVoice?.stop()
    Self.firstVoice = nil
    Self.voicePausedForSleep = false
    // Keep the room visible for the wake reaction, then reveal the foreground.
    // Mark the phase now so repeated password-field events cannot skip the wait.
    if !NSWorkspace.shared.accessibilityDisplayShouldReduceMotion {
      _ = presenter?.playWakeAnimation()
    }
    let wake = Dialogue.wake[scene.sceneName]
    let duration = wake.map { showDialogue($0, allowVoice: !displaySleeping, wake: true) } ?? 0.6
    WallpaperRuntime.log("phase2 wake-reaction scene=\(scene.sceneName) duration=\(duration)")
    credentialEntrance = Task { @MainActor [weak self] in
      guard let self else { return }
      guard await self.waitForCredentialTransition(duration + 0.25) else { return }
      self.revealCredentialCharacter()
      let flash = NSWorkspace.shared.accessibilityDisplayShouldReduceMotion ? 0.0 : 0.8
      guard await self.waitForCredentialTransition(flash) else { return }
      self.finishCredentialEntrance()
    }
  }

  private func waitForCredentialTransition(_ duration: TimeInterval) async -> Bool {
    var remaining = duration
    var lastTick = ProcessInfo.processInfo.systemUptime
    while remaining > 0 {
      do { try await Task.sleep(for: .milliseconds(50)) } catch { return false }
      guard !Task.isCancelled, !stopped, captionPhase == .credentials else { return false }
      let now = ProcessInfo.processInfo.systemUptime
      if !displaySleeping && !scene.paused { remaining -= now - lastTick }
      lastTick = now
    }
    return !Task.isCancelled && !stopped && captionPhase == .credentials
  }

  private func revealCredentialCharacter() {
    removeCaption()
    Self.firstVoice?.stop()
    Self.firstVoice = nil
    Self.voicePausedForSleep = false
    let roomFrame = try? snapshot(backgroundOnly: true)
    let foreground = presenter?.showCredentialCharacter() == true
    if foreground {
      showCredentialBackdrop(roomFrame)
      if !NSWorkspace.shared.accessibilityDisplayShouldReduceMotion {
        presenter?.flashCharacter()
      }
      _ = presenter?.renderFrame()
    }
    WallpaperRuntime.log("phase2 trigger=password-field-visible foreground=\(foreground)")
  }

  private func finishCredentialEntrance() {
    guard !stopped, captionPhase == .credentials else { return }
    credentialEntrance = nil
    removeCaption()
    let foreground = presenter?.showCredentialCharacter() == true
    let plana = foreground && scene.sceneName.hasPrefix("night_")
    WallpaperRuntime.log("phase2 trigger=password-field-visible foreground=\(foreground) plana=\(plana) subtitle=true")
    showDialogue(plana ? .planaGreeting : .aronaGreeting, allowVoice: !displaySleeping)
  }

  private func showCredentialBackdrop(_ surface: IOSurface?) {
    let backdrop = CALayer()
    backdrop.frame = root.bounds
    backdrop.backgroundColor = NSColor(calibratedRed: 0.07, green: 0.17, blue: 0.32, alpha: 1).cgColor
    if let surface {
      let image = CIImage(ioSurface: surface)
      let blurred = image.clampedToExtent()
        .applyingGaussianBlur(sigma: max(12, image.extent.height * 0.025))
        .cropped(to: image.extent)
      backdrop.contents = CIContext().createCGImage(blurred, from: image.extent)
      backdrop.contentsGravity = .resizeAspectFill
      let tint = CALayer()
      tint.frame = backdrop.bounds
      tint.backgroundColor = NSColor(calibratedRed: 0.02, green: 0.09, blue: 0.22, alpha: 0.10).cgColor
      backdrop.addSublayer(tint)
    }
    root.insertSublayer(backdrop, at: 0)
    credentialBackdrop = backdrop
  }

  private func removeCaption() {
    captionSequence?.cancel()
    captionSequence = nil
    captionDeadline = nil
    captionTimeRemaining = nil
    captionLayer?.removeFromSuperlayer()
    captionLayer = nil
    captionTextLayer = nil
  }

  func clearLockCaptions() {
    roomConversation?.cancel()
    roomConversation = nil
    if credentialEntrance != nil {
      Self.firstVoice?.stop()
      Self.firstVoice = nil
      Self.voicePausedForSleep = false
    }
    credentialEntrance?.cancel()
    credentialEntrance = nil
    renderLayer?.removeAnimation(forKey: "credential-reveal")
    captionPhase = .none
    phaseOneDialoguePending = false
    presenter?.clearCharacterFlash()
    presenter?.hideCredentialCharacter()
    credentialBackdrop?.removeFromSuperlayer()
    credentialBackdrop = nil
    removeCaption()
  }

  private func subtitleFont(size: CGFloat) -> NSFont {
    if let captionFont { return NSFont(descriptor: captionFont.fontDescriptor, size: size) ?? captionFont }
    if let url = try? WallpaperRuntime.asset(scene.assetsPath + "/subtitle-font.ttf"),
       let descriptors = CTFontManagerCreateFontDescriptorsFromURL(url as CFURL) as? [CTFontDescriptor],
       let descriptor = descriptors.first {
      CTFontManagerRegisterFontsForURL(url as CFURL, .process, nil)
      let font = CTFontCreateWithFontDescriptor(descriptor, size, nil)
      let name = CTFontCopyPostScriptName(font) as String
      captionFont = NSFont(name: name, size: size)
    }
    return captionFont ?? NSFont.systemFont(ofSize: size)
  }

  private func subtitleColor(_ hex: String?, fallback: NSColor) -> NSColor {
    guard let hex, hex.count == 6, let value = UInt32(hex, radix: 16) else { return fallback }
    return NSColor(srgbRed: CGFloat((value >> 16) & 255) / 255, green: CGFloat((value >> 8) & 255) / 255, blue: CGFloat(value & 255) / 255, alpha: 1)
  }

  private func showCaption(_ text: String, foreground: Bool) {
    removeCaption()
    captionIsForeground = foreground
    guard Self.preferences.showsSubtitles(foreground: foreground) else { return }
    let fontSize = (size.height * 24 / 1051 * CGFloat(min(150, max(50, Self.preferences.subtitleScale ?? 100))) / 100).rounded()
    let font = subtitleFont(size: fontSize)
    let width = min(size.width - 2 * size.height * 18 / 1051, (size.height * 530 / 1051).rounded())
    let mx = (size.height * 18 / 1051).rounded()
    let my = (size.height * 14 / 1051).rounded()
    let paragraph = NSMutableParagraphStyle()
    paragraph.alignment = .left
    paragraph.lineBreakMode = .byWordWrapping
    paragraph.minimumLineHeight = fontSize * 1.25
    paragraph.maximumLineHeight = fontSize * 1.25
    let attributes: [NSAttributedString.Key: Any] = [.font: font, .paragraphStyle: paragraph]
    let rect = (text as NSString).boundingRect(with: CGSize(width: width - 2*mx, height: .greatestFiniteMagnitude),
                                               options: [.usesLineFragmentOrigin, .usesFontLeading],
                                               attributes: attributes)
    let textHeight = max(fontSize * 1.25, ceil(rect.height))
    let caption = CALayer()
    caption.contentsScale = scale
    let opacity = CGFloat(min(100, max(0, Self.preferences.subtitleOpacity ?? 55))) / 100
    caption.backgroundColor = subtitleColor(Self.preferences.subtitleBackgroundColor, fallback: .black).withAlphaComponent(opacity).cgColor
    caption.cornerRadius = CGFloat(min(30, max(0, Self.preferences.subtitleCorner ?? 0))) * size.height / 1051
    caption.borderWidth = CGFloat(min(8, max(0, Self.preferences.subtitleBorderWidth ?? 0))) * size.height / 1051
    caption.borderColor = subtitleColor(Self.preferences.subtitleBorderColor, fallback: .white).cgColor
    caption.bounds = CGRect(x: 0, y: 0, width: width, height: textHeight + 2*my)
    caption.zPosition = 10
    let textLayer = CATextLayer()
    textLayer.contentsScale = scale
    textLayer.isWrapped = true
    textLayer.alignmentMode = .left
    textLayer.frame = CGRect(x: mx, y: my, width: width - 2*mx, height: textHeight)
    caption.addSublayer(textLayer)
    captionText = text
    captionStarted = ProcessInfo.processInfo.systemUptime
    captionCharacterCount = -1
    captionLayer = caption
    captionTextLayer = textLayer
    root.addSublayer(caption)
    updateCaptionText()
    // Sample the anchor once per utterance, as the original does. It stays still
    // while the actor breathes and while characters are typed.
    positionCaption()
  }

  private func updateCaptionText() {
    guard !displaySleeping, let textLayer = captionTextLayer else { return }
    let elapsed = max(0, ProcessInfo.processInfo.systemUptime - captionStarted)
    let count = min(captionText.unicodeScalars.count, Int(elapsed * 34))
    guard count != captionCharacterCount else { return }
    captionCharacterCount = count
    let fontSize = (size.height * 24 / 1051 * CGFloat(min(150, max(50, Self.preferences.subtitleScale ?? 100))) / 100).rounded()
    let paragraph = NSMutableParagraphStyle()
    paragraph.alignment = .left
    paragraph.minimumLineHeight = fontSize * 1.25
    paragraph.maximumLineHeight = fontSize * 1.25
    let text = NSMutableAttributedString(string: captionText, attributes: [
      .font: subtitleFont(size: fontSize), .foregroundColor: NSColor.clear, .paragraphStyle: paragraph,
    ])
    let prefix = String(captionText.unicodeScalars.prefix(count))
    text.addAttribute(.foregroundColor,
                      value: subtitleColor(Self.preferences.subtitleTextColor, fallback: NSColor(calibratedRed: 0.98, green: 0.96, blue: 1, alpha: 0.96)),
                      range: NSRange(location: 0, length: (prefix as NSString).length))
    CATransaction.begin()
    CATransaction.setDisableActions(true)
    textLayer.string = text
    CATransaction.commit()
  }

  private func positionCaption() {
    guard let caption = captionLayer else { return }
    let frame = presenter?.captionFrame(forCompanion: captionUsesCompanion, panelSize: caption.bounds.size)
      ?? CGRect.null
    CATransaction.begin()
    CATransaction.setDisableActions(true)
    caption.isHidden = frame.isNull
    if !frame.isNull { caption.frame = frame }
    CATransaction.commit()
  }

  func observePhase(_ request: Any, source: String, displayAsleep: Bool, unlockedSinceLastLock: Bool) {
    func state(_ key: String) -> String? {
      guard let value = WallpaperRuntime.field(key, in: request) else { return nil }
      let mirror = Mirror(reflecting: value)
      if let child = mirror.children.first?.label { return child }
      if mirror.displayStyle == .enum { return String(describing: value) }
      return value as? String
    }
    let previousPresentation = presentation
    presentation = state("presentationMode") ?? presentation
    activity = state("activityState") ?? activity
    let session = CGSessionCopyCurrentDictionary() as? [String: Any]
    let locked = session?["CGSSessionScreenIsLocked"] as? Bool
    let phase = "presentation=\(presentation) activity=\(activity) locked=\(locked.map { String($0) } ?? "unknown")"
    if phase != lastPhase {
      lastPhase = phase
      WallpaperRuntime.log("phase source=\(source) preview=\(preview) previous=\(previousPresentation) \(phase)")
    }
    guard !preview else { return }
    acceptsLockPhase = !unlockedSinceLastLock || locked == true
    switch presentation {
    case "idle":
      showScreenSaverPhase(displayAsleep: displayAsleep)
    case "locked":
      refreshLockOverview(displayAsleep: displayAsleep)
    case "default", "active":
      if captionPhase != .none {
        Self.resetFirstVoice()
        clearLockCaptions()
      }
    default:
      break
    }
  }

  private func refreshLockOverview(displayAsleep: Bool) {
    guard !preview, !stopped, presentation == "locked", acceptsLockPhase else { return }
    if FileManager.default.fileExists(atPath: Self.visibilityFile.path) {
      showCredentialPhase()
    } else {
      showScreenSaverPhase(displayAsleep: displayAsleep)
    }
  }

  func endLockPresentation() {
    acceptsLockPhase = false
    clearLockCaptions()
    if let pendingScene {
      self.pendingScene = nil
      update(scene: pendingScene)
    }
  }

  #if SHITTIM_PHASE_PREVIEW
  /// Exercise the actual extension's two phases in a local window, without
  /// changing WallpaperAgent or observing the real password-field marker.
  func demonstratePhase(_ credentials: Bool) {
    if credentials { showCredentialPhase() }
    else { showScreenSaverPhase(displayAsleep: false) }
  }
  #endif

  func playWakeAnimation() -> Bool {
    presenter?.playWakeAnimation() == true
  }
  private var link: Timer?
  private var firstFrameReply: ((Error?) -> Void)?
  private var deadline: DispatchWorkItem?
  private var stopped = false

  var isReusable: Bool { !stopped && presenter != nil }

  init(scene: LockScreenScene, displayID: UInt32?, size: CGSize, scale: CGFloat,
       preview: Bool) throws {
    guard size.width > 0, size.height > 0, scale > 0,
          size.width * scale <= 16_384, size.height * scale <= 16_384
    else { throw WallpaperRuntime.failure("Invalid wallpaper surface dimensions.") }
    self.scene = scene
    self.displayID = displayID
    self.size = size
    self.scale = scale
    self.preview = preview

    context = try Self.makeContext(displayID: displayID)
    root = CALayer()
    root.frame = CGRect(origin: .zero, size: size)
    root.contentsScale = scale
    context.layer = root
    CATransaction.flush()
  }

  /// `CAContext.remoteContextWithOptions:` is private. It returns the context the host
  /// attaches to; `contextId` is what the acquire reply carries.
  private static func makeContext(displayID: UInt32?) throws -> CAContext {
    guard let cls = NSClassFromString("CAContext") as? NSObject.Type,
          class_getClassMethod(cls, NSSelectorFromString("remoteContextWithOptions:")) != nil,
          class_getInstanceMethod(cls, NSSelectorFromString("contextId")) != nil,
          class_getInstanceMethod(cls, NSSelectorFromString("setLayer:")) != nil
    else {
      throw WallpaperRuntime.failure("Remote wallpaper composition is unavailable on this macOS version.")
    }
    let options: [String: Any] = displayID.map { ["displayId": $0] } ?? [:]
    let sel = NSSelectorFromString("remoteContextWithOptions:")
    guard let unmanaged = (cls as AnyObject).perform(sel, with: options),
          let context = unmanaged.takeUnretainedValue() as? CAContext,
          context.contextId != 0
    else {
      throw WallpaperRuntime.failure("macOS refused to create a remote wallpaper surface.")
    }
    return context
  }

  func start(completion: @escaping (Error?) -> Void) {
    let started = ProcessInfo.processInfo.systemUptime
    WallpaperRuntime.log("startup begin scene=\(scene.sceneName) preview=\(preview)")
    firstFrameReply = completion
    let layer = CAMetalLayer()
    layer.frame = root.bounds
    root.addSublayer(layer)

    do {
      let assets = try WallpaperRuntime.asset(scene.assetsPath)
      let presenter = try ShittimScenePresenter(
        assets: assets.path, sceneName: scene.sceneName, layer: layer,
        size: size, scale: scale)
      presenter.setPaused(scene.paused)
      presenter.firstFrameHandler = { [weak self] in
        MainActor.assumeIsolated {
          WallpaperRuntime.log("startup first-frame scene=\(self?.scene.sceneName ?? "unknown") elapsed_ms=\(Int((ProcessInfo.processInfo.systemUptime-started)*1000))")
          self?.firstFrameDrawn()
        }
      }
      self.presenter = presenter
      self.renderLayer = layer
    } catch {
      firstFrameReply = nil
      stop()
      completion(error)
      return
    }

    // A bound deadline so a renderer that never produces a frame reports an error
    // instead of leaving the host waiting out its own timeout.
    let work = DispatchWorkItem { [weak self] in
      guard let self, let reply = self.firstFrameReply else { return }
      self.firstFrameReply = nil
      self.stop()
      reply(WallpaperRuntime.failure("The lock-screen renderer did not draw within 30 seconds."))
    }
    deadline = work
    DispatchQueue.main.asyncAfter(deadline: .now() + 30, execute: work)

    startLink()
    _ = presenter?.renderFrame()   // draw the first frame immediately, not at link tick
  }

  private func startLink() {
    link?.invalidate()
    let timer = Timer(timeInterval: frameInterval, target: LinkTrampoline(owner: self),
                      selector: #selector(LinkTrampoline.tick), userInfo: nil, repeats: true)
    RunLoop.main.add(timer, forMode: .common)
    link = timer
  }

  private var frameInterval: TimeInterval {
    let screen = NSScreen.screens.first { ($0.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber)?.uint32Value == displayID }
    let refresh = max(24, (screen ?? NSScreen.main)?.maximumFramesPerSecond ?? 60)
    let limit = Self.preferences.normalizedFrameRateLimit
    return 1.0 / Double(limit == 0 ? refresh : min(refresh, limit))
  }

  func applyPresentationSettings() {
    if let link, abs(link.timeInterval - frameInterval) > 0.00001 { startLink() }
    if !Self.preferences.showsSubtitles(foreground: captionIsForeground) {
      captionLayer?.isHidden = true
    } else if captionLayer?.isHidden == true {
      positionCaption()
    }
  }

  private func firstFrameDrawn() {
    guard !stopped, let reply = firstFrameReply else { return }
    firstFrameReply = nil
    deadline?.cancel()
    deadline = nil
    reply(nil)
  }

  @objc fileprivate func tick() {
    guard !stopped else { return }
    let now = ProcessInfo.processInfo.systemUptime
    if presentation == "locked", acceptsLockPhase, now >= nextVisibilityCheck {
      nextVisibilityCheck = now + 0.15
      refreshLockOverview(displayAsleep: displaySleeping)
    }
    _ = presenter?.renderFrame()
    updateCaptionText()
  }

  func snapshot(backgroundOnly: Bool = false) throws -> IOSurface {
    if !backgroundOnly, let poster { return poster }
    var w: Int32 = 0
    var h: Int32 = 0
    let pixels = backgroundOnly
      ? presenter?.renderBackgroundRGBA(withWidth: &w, height: &h)
      : presenter?.renderOffscreenRGBA(withWidth: &w, height: &h)
    guard let data = pixels else {
      throw WallpaperRuntime.failure("The scene could not render a snapshot.")
    }
    let width = Int(w), height = Int(h)
    guard width > 0, height > 0, width <= 16_384, height <= 16_384,
          width * height <= 32 * 1024 * 1024, data.count == width * height * 4,
          let provider = CGDataProvider(data: data as CFData),
          let space = CGColorSpace(name: CGColorSpace.sRGB),
          let image = CGImage(width: width, height: height, bitsPerComponent: 8,
            bitsPerPixel: 32, bytesPerRow: width * 4, space: space,
            bitmapInfo: CGBitmapInfo(rawValue: CGBitmapInfo.byteOrder32Big.rawValue |
                CGImageAlphaInfo.noneSkipLast.rawValue), provider: provider, decode: nil,
            shouldInterpolate: false, intent: .defaultIntent),
          let surface = IOSurface(properties: [.width: width, .height: height,
            .bytesPerElement: 4, .pixelFormat: kCVPixelFormatType_32BGRA])
    else { throw WallpaperRuntime.failure("Could not allocate a wallpaper snapshot.") }
    guard surface.lock(options: [], seed: nil) == 0 else {
      throw WallpaperRuntime.failure("Could not lock the wallpaper snapshot buffer.")
    }
    defer { surface.unlock(options: [], seed: nil) }
    guard let target = CGContext(data: surface.baseAddress, width: width, height: height,
        bitsPerComponent: 8, bytesPerRow: surface.bytesPerRow, space: space,
        bitmapInfo: CGBitmapInfo.byteOrder32Little.rawValue |
          CGImageAlphaInfo.premultipliedFirst.rawValue)
    else { throw WallpaperRuntime.failure("Could not draw the wallpaper snapshot.") }
    target.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
    if !backgroundOnly { poster = surface }
    return surface
  }

  func setPaused(_ paused: Bool) {
    presenter?.setPaused(paused)
  }

  func update(scene: LockScreenScene) {
    guard !stopped else { return }
    let sceneChanged = scene.sceneName != self.scene.sceneName || scene.assetsPath != self.scene.assetsPath
    if sceneChanged, captionPhase == .credentials {
      pendingScene = scene
      presenter?.setPaused(scene.paused || displaySleeping)
      return
    }
    if sceneChanged {
      let nextLayer = CAMetalLayer()
      nextLayer.frame = root.bounds
      do {
        let assets = try WallpaperRuntime.asset(scene.assetsPath)
        let next = try ShittimScenePresenter(assets: assets.path, sceneName: scene.sceneName,
                                            layer: nextLayer, size: size, scale: scale)
        let previous = presenter
        if let renderLayer { root.replaceSublayer(renderLayer, with: nextLayer) }
        else { root.addSublayer(nextLayer) }
        renderLayer = nextLayer
        presenter = next
        previous?.stop()
        poster = nil
        if captionPhase == .credentials, credentialEntrance == nil { _ = next.showCredentialCharacter() }
      } catch {
        WallpaperRuntime.log("Could not switch scene: \(error.localizedDescription)")
        return
      }
    }
    self.scene = scene
    if sceneChanged, captionPhase == .screensaver {
      if Self.firstVoice?.isPlaying == true { Self.firstVoice?.stop() }
      Self.firstVoice = nil
      Self.voiceAttempted = false
      Self.roomClipsAttempted.removeAll()
      Self.voicePausedForSleep = false
      removeCaption()
      if displaySleeping { phaseOneDialoguePending = true }
      else { startRoomConversation() }
    }
    presenter?.setPaused(scene.paused || displaySleeping)
  }

  func stop() {
    guard !stopped else { return }
    stopped = true
    clearLockCaptions()
    link?.invalidate()
    link = nil
    deadline?.cancel()
    deadline = nil
    presenter?.stop()
    presenter = nil
    root.removeFromSuperlayer()
    context.invalidate()
  }

  /// The timer's target, held weakly so the timer does not keep the surface alive.
  private final class LinkTrampoline: NSObject {
    weak var owner: WallpaperSurface?
    init(owner: WallpaperSurface) { self.owner = owner }
    @objc func tick() {
      MainActor.assumeIsolated { owner?.tick() }
    }
  }
}

// MARK: - Controller

@MainActor
final class WallpaperController {
  static let shared = WallpaperController()
  private var surfaces: [UUID: WallpaperSurface] = [:]
  private var configuration: LockScreenConfiguration?
  private var observers: [NSObjectProtocol] = []
  private var displaysAsleep = false
  private var settingsLoop: Task<Void, Never>?
  private var music: AVAudioPlayer?
  private var musicURL: URL?
  private var musicModified: Date?
  private var preferences: LockScreenPreferences?
  private var lastMusicAttempt: TimeInterval = -.infinity

  private func applySettings() {
    let next = LockScreenPreferences.load()
    preferences = next
    WallpaperSurface.preferences = next ?? LockScreenPreferences()
    WallpaperSurface.applyVoiceVolume()
    for surface in surfaces.values {
      surface.applyPresentationSettings()
      if let scene = selectScene(displayID: surface.displayID), scene != surface.scene {
        surface.update(scene: scene)
      }
    }
    let audible = surfaces.values.filter(\.allowsBGM)
    let volume = next?.bgmVolume ?? 0
    guard next?.bgmEnabled == true, volume > 0, !audible.isEmpty else {
      music?.stop()
      music = nil
      lastMusicAttempt = -.infinity
      return
    }
    let playingScene = audible[0].scene
    let period = (next ?? LockScreenPreferences()).period()
    let periodPaths = next?.automatic != false && period.customMusic == true ? [period.musicPath] : []
    let musicPaths = periodPaths + [
      "scene-music/\(playingScene.sceneName).mp3",
      playingScene.assetsPath + "/bgm-\(playingScene.sceneName).mp3",
      playingScene.assetsPath + (playingScene.sceneName.hasPrefix("day_") ? "/bgm-day.mp3" : "/bgm-night.mp3"),
      playingScene.assetsPath + "/bgm.mp3"
    ]
    let candidates = musicPaths.compactMap { try? WallpaperRuntime.asset($0) }
    let selected = candidates.first { FileManager.default.fileExists(atPath: $0.path) }
    let modified = selected.flatMap { try? $0.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate }
    if selected != musicURL || modified != musicModified {
      music?.stop()
      music = nil
      musicURL = selected
      musicModified = modified
      lastMusicAttempt = -.infinity
    }
    let level = Float(volume) / 100
    let gain = level * level * 0.32 * (audible.contains(where: \.isVoicePlaying) ? 0.35 : 1)
    if let music {
      if abs(music.volume - gain) > 0.001 { music.setVolume(gain, fadeDuration: 0.15) }
    } else {
      let now = ProcessInfo.processInfo.systemUptime
      guard now - lastMusicAttempt > 5 else { return }
      lastMusicAttempt = now
      if let selected, let player = try? AVAudioPlayer(contentsOf: selected) {
        player.volume = 0
        player.numberOfLoops = -1
        if player.play() {
          player.setVolume(gain, fadeDuration: 0.18)
          music = player
          WallpaperRuntime.log("bgm scene=\(playingScene.sceneName) track=\(selected.lastPathComponent)")
        }
      }
    }
  }
  private var unlockedSinceLastLock = false
  private func handlePhase(_ surface: WallpaperSurface, request: Any, source: String) {
    surface.observePhase(request, source: source, displayAsleep: displaysAsleep,
                         unlockedSinceLastLock: unlockedSinceLastLock)
  }

  func start() {
    for (name, _) in [
      (NSWorkspace.screensDidSleepNotification, "sleep"),
      (NSWorkspace.screensDidWakeNotification, "wake"),
    ] {
      observers.append(NSWorkspace.shared.notificationCenter.addObserver(
        forName: name, object: nil, queue: .main
      ) { [weak self] _ in
        MainActor.assumeIsolated { self?.applyPower(name == NSWorkspace.screensDidSleepNotification) }
      })
    }
    for name in ["com.apple.screenIsLocked", "com.apple.screenIsUnlocked"] {
      observers.append(DistributedNotificationCenter.default().addObserver(
        forName: .init(name), object: nil, queue: .main
      ) { [weak self] _ in
        MainActor.assumeIsolated {
          self?.unlockedSinceLastLock = name == "com.apple.screenIsUnlocked"
          if name == "com.apple.screenIsUnlocked" {
            WallpaperSurface.resetFirstVoice()
            self?.surfaces.values.forEach { $0.endLockPresentation() }
            self?.music?.stop()
            self?.music = nil
          }
          self?.reload()
        }
      })
    }
    reload()
    applySettings()
    settingsLoop = Task { @MainActor [weak self] in
      while !Task.isCancelled {
        do { try await Task.sleep(for: .milliseconds(500)) } catch { return }
        guard let self else { return }
        self.applySettings()
      }
    }
  }

  private func applyPower(_ sleeping: Bool) {
    displaysAsleep = sleeping
    surfaces.values.forEach { $0.handleDisplayPower(sleeping) }
    applySettings()
  }

  func reload() {
    do {
      let next = try WallpaperRuntime.configuration()
      guard next != configuration else { return }
      configuration = next
      for surface in surfaces.values {
        guard let scene = selectScene(displayID: surface.displayID) else { continue }
        surface.update(scene: scene)
      }
      WallpaperRuntime.log("Configuration loaded scenes=\(next.scenes.count) revision=\(next.revision)")
    } catch {
      configuration = nil
      WallpaperRuntime.log("Configuration unavailable: \(error.localizedDescription)")
    }
  }

  private func selectScene(displayID: UInt32?) -> LockScreenScene? {
    let selection = displayID.flatMap { id in configuration?.scenes.first { $0.displayID == id } }
      ?? (displayID == nil ? configuration?.scenes.first : configuration?.scenes.first { $0.displayID == 0 })
    guard var selection else { return nil }
    if let preferences { selection.sceneName = preferences.scene() }
    return selection
  }

  func acquire(id value: Any?, request: Any?, reply: @escaping (Any?, Error?) -> Void) {
    do {
      guard let id = WallpaperRuntime.identifier(value) else {
        throw WallpaperRuntime.failure("Unsupported wallpaper identifier type: \(String(reflecting: type(of: value as Any))).")
      }
      guard let request, let shape = WallpaperRuntime.creationRequest(request) else {
        let labels = request.map { Mirror(reflecting: $0).children.compactMap(\.label) } ?? []
        throw WallpaperRuntime.failure("Unsupported wallpaper creation request. Top-level fields: \(labels).")
      }
      reload()
      guard let scene = selectScene(displayID: shape.displayID) else {
        throw WallpaperRuntime.failure(
          "No lock-screen scene is configured for this display. Run shittim-lockscreen enable.")
      }

      if let existing = surfaces[id], existing.isReusable,
         existing.displayID == shape.displayID, existing.preview == shape.preview {
        handlePhase(existing, request: request, source: "acquire-reuse")
        existing.setPaused(scene.paused || displaysAsleep)
        existing.update(scene: scene)
        reply(try WallpaperRuntime.contextReply(existing.context.contextId), nil)
        return
      }
      surfaces[id]?.stop()

      let surface = try WallpaperSurface(
        scene: scene, displayID: shape.displayID, size: shape.size,
        scale: shape.scale, preview: shape.preview)
      surfaces[id] = surface
      surface.start { [weak self, weak surface] error in
        guard let self, let surface, self.surfaces[id] === surface else {
          reply(nil, CancellationError())
          return
        }
        do {
          if let error { throw error }
          if self.displaysAsleep { surface.handleDisplayPower(true) }
          self.handlePhase(surface, request: request, source: "acquire-ready")
          reply(try WallpaperRuntime.contextReply(surface.context.contextId), nil)
          WallpaperRuntime.log("acquire display=\(scene.displayID) preview=\(shape.preview) ok")
        } catch {
          self.surfaces[id]?.stop()
          self.surfaces[id] = nil
          WallpaperRuntime.log("acquire display=\(scene.displayID) failed: \(error.localizedDescription)")
          reply(nil, error)
        }
      }
    } catch {
      reply(nil, error)
      WallpaperRuntime.log("acquire rejected: \(error.localizedDescription)")
    }
  }

  func update(id value: Any?, request: Any?) throws {
    guard let id = WallpaperRuntime.identifier(value), let surface = surfaces[id] else {
      throw WallpaperRuntime.failure("No wallpaper surface to update.")
    }
    if let request { handlePhase(surface, request: request, source: "update") }
    reload()
    if let scene = selectScene(displayID: surface.displayID) {
      surface.update(scene: scene)
      if displaysAsleep { surface.handleDisplayPower(true) }
    }
  }

  func snapshot(id value: Any?) throws -> AnyObject {
    guard let id = WallpaperRuntime.identifier(value), let surface = surfaces[id] else {
      throw WallpaperRuntime.failure("No wallpaper surface to snapshot.")
    }
    return try WallpaperRuntime.snapshotReply(surface.snapshot())
  }

  func invalidate(id value: Any?) {
    guard let id = WallpaperRuntime.identifier(value) else { return }
    surfaces[id]?.stop()
    surfaces[id] = nil
  }
}

// MARK: - Extension

private final class WallpaperHandler: NSObject, ShittimWallpaperXPCProtocol {
  private func serve<Result>(_ selector: String, _ body: () -> Result) -> Result {
    WallpaperRuntime.log("request \(selector)")
    return body()
  }

  func acquire(withId identifier: Any?, request: Any?, reply: @escaping (Any?, Error?) -> Void) {
    serve("acquire") {
      DispatchQueue.main.async {
        WallpaperController.shared.acquire(id: identifier, request: request, reply: reply)
      }
    }
  }
  func update(withId identifier: Any?, request: Any?, reply: @escaping (Error?) -> Void) {
    serve("update") {
      DispatchQueue.main.async {
        do { try WallpaperController.shared.update(id: identifier, request: request); reply(nil) }
        catch { reply(error) }
      }
    }
  }
  func invalidate(withId identifier: Any?, reply: @escaping (Error?) -> Void) {
    serve("invalidate") {
      DispatchQueue.main.async { WallpaperController.shared.invalidate(id: identifier); reply(nil) }
    }
  }
  func snapshot(withId identifier: Any?, reply: @escaping (Any?, Error?) -> Void) {
    serve("snapshot") {
      DispatchQueue.main.async {
        do {
          reply(try WallpaperController.shared.snapshot(id: identifier), nil)
          WallpaperRuntime.log("snapshot ok")
        } catch {
          reply(nil, error)
          WallpaperRuntime.log("snapshot failed: \(error.localizedDescription)")
        }
      }
    }
  }
  func provideSettingsViewModels(withContentTypes types: Any?, reply: @escaping (Any?, Error?) -> Void) {
    serve("settings") { reply(nil, WallpaperRuntime.failure("No settings are provided.")) }
  }
  func isChoiceDownloaded(with choiceID: Any?, reply: @escaping (Any?, Error?) -> Void) {
    // macOS 27 declares an NSNumber reply; any other reply type drops the connection.
    serve("isChoiceDownloaded") { reply(NSNumber(value: true), nil) }
  }
  func selectedChoicesDidChange(for identifier: Any?, reply: @escaping (Error?) -> Void) {
    serve("selectedChoicesDidChange") {
      DispatchQueue.main.async { WallpaperController.shared.reload(); reply(nil) }
    }
  }
  func handleNotification(withNamed name: String?, reply: @escaping (Error?) -> Void) {
    serve("notification") { reply(nil) }
  }

  // The rest of the protocol: this provider offers one always-installed choice and has
  // nothing to download, shuffle or migrate, so each answer is "nothing to do".
  func migrateSelectedChoice(for choiceID: Any?, reply: @escaping (Any?, Error?) -> Void) {
    serve("migrateSelectedChoice") { reply(choiceID, nil) }
  }
  func migrate(from: Any?, to: Any?, reply: @escaping (Error?) -> Void) {
    serve("migrate") { reply(nil) }
  }
  func addChoiceRequest(withChoiceRequest choiceRequest: Any?, onBehalfOfProcess process: Any?,
                        reply: @escaping (Any?, Error?) -> Void) {
    serve("addChoiceRequest") { reply(nil, WallpaperRuntime.failure("Added wallpapers are not accepted.")) }
  }
  func removeChoiceRequest(withChoiceRequest choiceRequest: Any?, reply: @escaping (Error?) -> Void) {
    serve("removeChoiceRequest") { reply(nil) }
  }
  func canSkipShuffledContent(withId identifier: Any?, reply: @escaping (Bool, Error?) -> Void) {
    serve("canSkipShuffledContent") { reply(false, nil) }
  }
  func skipShuffledContent(withId identifier: Any?, reply: @escaping (Error?) -> Void) {
    serve("skipShuffledContent") { reply(nil) }
  }
  func download(withChoiceID choiceID: Any?, reply: @escaping (Error?) -> Void) -> Progress {
    serve("download") {
      let progress = Progress(totalUnitCount: 1)
      progress.completedUnitCount = 1
      reply(nil)
      return progress
    }
  }
  func cancelDownload(for choiceID: Any?, reply: @escaping (Error?) -> Void) {
    serve("cancelDownload") { reply(nil) }
  }
  func pauseDownload(for choiceID: Any?, reply: @escaping (Error?) -> Void) {
    serve("pauseDownload") { reply(nil) }
  }
  func resumeDownload(for choiceID: Any?, reply: @escaping (Error?) -> Void) {
    serve("resumeDownload") { reply(nil) }
  }
  func removeDownload(for choiceID: Any?, reply: @escaping (Error?) -> Void) {
    serve("removeDownload") { reply(nil) }
  }
  func invokeContextMenuAction(withMenuItemID itemID: String?, groupItemID: String?,
                               reply: @escaping (Error?) -> Void) {
    serve("contextMenu") { reply(nil) }
  }
  func handleDebugRequest(for request: Any?, reply: @escaping (Any?, Error?) -> Void) {
    serve("debug") { reply(nil, WallpaperRuntime.failure("Debug requests are not handled.")) }
  }
}

private struct NativeWallpaperConfiguration: AppExtensionConfiguration {
  func accept(connection: NSXPCConnection) -> Bool {
    guard ProcessInfo.processInfo.operatingSystemVersion.majorVersion >= 26 else {
      WallpaperRuntime.log("Rejected host: macOS 26 or later is required.")
      return false
    }
    do { try WallpaperRuntime.loadWallpaperFramework() } catch {
      WallpaperRuntime.log(error.localizedDescription)
      return false
    }
    let interface = NSXPCInterface(with: ShittimWallpaperXPCProtocol.self)
    let classes = NSSet(array: [
      NSString.self, NSNumber.self, NSData.self, NSArray.self, NSDictionary.self, NSURL.self,
      NSError.self,
    ] + [
      "WallpaperIDXPC", "WallpaperCreationRequestXPC", "WallpaperUpdateRequestXPC",
      "WallpaperRemoteContextXPC", "WallpaperSnapshotXPC", "WallpaperContentTypeSetXPC",
      "WallpaperChoiceIDXPC", "WallpaperChoiceIDsXPC", "WallpaperSettingsViewModelsXPC",
      "WallpaperExtensionChoiceRequestXPC", "AuditTokenXPC", "WallpaperDebugRequestXPC",
      "WallpaperMigrationVersionXPC",
    ].compactMap(NSClassFromString)) as! Set<AnyHashable>
    // The reply/argument class lists for each selector, as the system's protocol declares
    // them. A selector missing here invalidates the connection; a wrong class list makes
    // the host decode a reply it did not send.
    let shapes: [(String, [Int], Bool)] = [
      ("acquireWithId:request:reply:", [0, 1], false), ("acquireWithId:request:reply:", [0], true),
      ("updateWithId:request:reply:", [0, 1], false), ("invalidateWithId:reply:", [0], false),
      ("snapshotWithId:reply:", [0], false), ("snapshotWithId:reply:", [0], true),
      ("provideSettingsViewModelsWithContentTypes:reply:", [0], false),
      ("provideSettingsViewModelsWithContentTypes:reply:", [0], true),
      ("isChoiceDownloadedWith:reply:", [0], false),
      ("selectedChoicesDidChangeFor:reply:", [0], false),
      ("migrateSelectedChoiceFor:reply:", [0], false), ("migrateSelectedChoiceFor:reply:", [0], true),
      ("migrateFrom:to:reply:", [0, 1], false),
      ("addChoiceRequestWithChoiceRequest:onBehalfOfProcess:reply:", [0, 1], false),
      ("removeChoiceRequestWithChoiceRequest:reply:", [0], false),
      ("canSkipShuffledContentWithId:reply:", [0], false),
      ("skipShuffledContentWithId:reply:", [0], false),
      ("downloadWithChoiceID:reply:", [0], false),
      ("cancelDownloadFor:reply:", [0], false), ("pauseDownloadFor:reply:", [0], false),
      ("resumeDownloadFor:reply:", [0], false), ("removeDownloadFor:reply:", [0], false),
      ("invokeContextMenuActionWithMenuItemID:groupItemID:reply:", [0, 1], false),
      ("handleDebugRequestFor:reply:", [0], false),
      ("handleNotificationWithNamed:reply:", [0], false),
    ]
    for (selector, indexes, isReply) in shapes {
      for index in indexes {
        interface.setClasses(classes, for: NSSelectorFromString(selector),
                             argumentIndex: index, ofReply: isReply)
      }
    }
    connection.exportedInterface = interface
    connection.exportedObject = WallpaperHandler()
    connection.resume()
    WallpaperRuntime.log("Accepted host pid=\(connection.processIdentifier)")
    return true
  }
}

#if !SHITTIM_PHASE_PREVIEW
@main
final class ShittimWallpaperExtension: NSObject, AppExtension {
  override required init() {
    super.init()
    do { try WallpaperRuntime.loadWallpaperFramework() } catch {
      WallpaperRuntime.log(error.localizedDescription)
      return
    }
    DispatchQueue.main.async { WallpaperController.shared.start() }
    WallpaperRuntime.log("Extension started bundle=\(Bundle.main.bundleURL.path)")
  }
  var configuration: some AppExtensionConfiguration { NativeWallpaperConfiguration() }
}
#endif
