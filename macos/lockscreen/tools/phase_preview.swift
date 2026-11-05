// Local host for the actual WallpaperSurface. Does not edit the wallpaper store.
import AppKit

@main
@MainActor
struct PhasePreview {
  static func main() throws {
    let arguments = CommandLine.arguments
    func option(_ name: String, _ fallback: String) -> String {
      guard let index = arguments.firstIndex(of: name), index + 1 < arguments.count else { return fallback }
      return arguments[index + 1]
    }
    let sceneName = option("--scene", "night_5")
    let root = option("--root", FileManager.default.currentDirectoryPath)
    let transition = Double(option("--transition", "7")) ?? 7
    let duration = Double(option("--seconds", "14")) ?? 14
    setenv("SHITTIM_PREVIEW_ROOT", root, 1)
    let app = NSApplication.shared
    app.setActivationPolicy(.regular)
    let size = CGSize(width: Double(option("--width", "960")) ?? 960,
                      height: Double(option("--height", "540")) ?? 540)
    let window = NSWindow(contentRect: CGRect(origin: .zero, size: size),
                          styleMask: [.titled, .closable], backing: .buffered, defer: false)
    window.title = "Shittim Logon — two-phase preview"
    window.center()
    window.isReleasedWhenClosed = false
    let scene = LockScreenScene(displayID: 0, title: "Preview", assetsPath: "assets",
                                sceneName: sceneName, paused: false)
    let surface = try WallpaperSurface(scene: scene, displayID: nil, size: size,
                                       scale: window.backingScaleFactor, preview: false)
    // Detach the remote host; this process owns the layer tree for the demo.
    surface.context.layer = CALayer()
    window.contentView!.wantsLayer = true
    window.contentView!.layer = surface.root
    window.makeKeyAndOrderFront(nil)
    app.activate(ignoringOtherApps: true)
    print("preview window=\(window.windowNumber) scene=\(sceneName)")
    fflush(stdout)
    surface.start { error in
      if let error { print(error); app.terminate(nil); return }
      surface.demonstratePhase(false)
      let captureDirectory = option("--capture-directory", "")
      if !captureDirectory.isEmpty {
        try? FileManager.default.createDirectory(atPath: captureDirectory, withIntermediateDirectories: true)
        for (delay, name) in [(0.8,"phase1"), (transition+0.15,"phase2-flash"),
                              (transition+1.1,"phase2-1"), (transition+2.1,"phase2-2"),
                              (transition+3.1,"phase2-3")] {
          DispatchQueue.main.asyncAfter(deadline: .now()+delay) {
            let capture = Process()
            capture.executableURL = URL(fileURLWithPath: "/usr/sbin/screencapture")
            capture.arguments = ["-x","-o","-l",String(window.windowNumber),
                                 captureDirectory+"/"+sceneName+"-"+name+".png"]
            try? capture.run()
            // Capture out of process without stopping the main run loop: a
            // synchronous wait delays both Metal frames and subtitle timers.
          }
        }
      }
      DispatchQueue.main.asyncAfter(deadline: .now() + transition) {
        surface.demonstratePhase(true)
      }
      DispatchQueue.main.asyncAfter(deadline: .now() + duration) {
        surface.stop()
        app.terminate(nil)
      }
    }
    app.run()
    surface.stop()
  }
}
