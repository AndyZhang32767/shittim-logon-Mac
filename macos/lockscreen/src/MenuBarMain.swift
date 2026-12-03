import AppKit
import OSLog
import UniformTypeIdentifiers
import AVFoundation
import ServiceManagement

final class MenuBarController: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    private let menu = NSMenu()
    private var preferences = LockScreenPreferences.load() ?? {
        var defaults = LockScreenPreferences()
        if let saved = UserDefaults.standard.string(forKey: "scene"),
           LockScreenPreferences.scenes.contains(saved) {
            defaults.fixedScene = saved
            defaults.automatic = false
        }
        return defaults
    }()
    private var scene: String { preferences.scene() }
    private var settingsWindow: NSWindow?
    private let loginSwitch = NSButton(checkboxWithTitle: "登录时启动 Shittim Logon", target: nil, action: nil)

    @objc private func toggleLogin() {
        do {
            if loginSwitch.state == .on { try SMAppService.mainApp.register() }
            else { try SMAppService.mainApp.unregister() }
        } catch { showMessage("无法更改登录启动设置", detail: error.localizedDescription) }
        loginSwitch.state = SMAppService.mainApp.status == .enabled ? .on : .off
    }
    private let modePicker = NSPopUpButton()
    private let scenePicker = NSPopUpButton()
    private let nightStartField = NSTextField(string: "")
    private let nightEndField = NSTextField(string: "")
    private var sceneChecks: [NSButton] = []
    private let voiceSwitch = NSButton(checkboxWithTitle: "角色语音外放", target: nil, action: nil)
    private let bgmSwitch = NSButton(checkboxWithTitle: "播放背景音乐", target: nil, action: nil)
    private let voiceSlider = NSSlider(value: 45, minValue: 0, maxValue: 100, target: nil, action: nil)
    private let bgmSlider = NSSlider(value: 40, minValue: 0, maxValue: 100, target: nil, action: nil)
    private let voicePercent = NSTextField(labelWithString: "")
    private let bgmPercent = NSTextField(labelWithString: "")
    private let musicScenePicker = NSPopUpButton()
    private let musicTrackStatus = NSTextField(labelWithString: "")
    private let musicReset = NSButton(title: "还原", target: nil, action: nil)
    private var preview: Process?
    private var operation: Process?
    private var quitPending = false
    private var restorePending = false
    private var activationPending = false
    private var visibilityMonitor: Process?
    private var visibilityBuffer = Data()
    private var fieldVisible = false
    private var observedPasswordFieldVisible = false
    private let logger = Logger(subsystem: "dev.shittim.logon.lockscreen", category: "visibility")

    private var armed = UserDefaults.standard.bool(forKey: "animateWhileLocked")

    private var project: URL {
        Bundle.main.bundleURL.deletingLastPathComponent().deletingLastPathComponent()
    }

    private var projectRoot: URL {
        project.deletingLastPathComponent().deletingLastPathComponent()
    }

    private var controlScript: URL {
        let source = project.appendingPathComponent("scripts/shittim-lockscreen.sh")
        if FileManager.default.fileExists(atPath: source.path) { return source }
        return Bundle.main.resourceURL!.appendingPathComponent("scripts/shittim-lockscreen.sh")
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        let image = NSImage(systemSymbolName: "moon.stars", accessibilityDescription: "Shittim Logon")
        image?.isTemplate = true
        item.button?.image = image
        if image == nil { item.button?.title = "SL" }
        item.button?.toolTip = "Shittim Logon"
        installApplicationMenu()
        NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            let modifiers = event.modifierFlags.intersection([.command, .control, .option, .shift])
            guard modifiers == .command, event.charactersIgnoringModifiers?.lowercased() == "q" else { return event }
            self?.quit()
            return nil
        }
        menu.delegate = self
        item.menu = menu
        DistributedNotificationCenter.default().addObserver(
            self, selector: #selector(screenUnlocked),
            name: NSNotification.Name("com.apple.screenIsUnlocked"), object: nil)
        DistributedNotificationCenter.default().addObserver(
            self, selector: #selector(screenLocked),
            name: NSNotification.Name("com.apple.screenIsLocked"), object: nil)
        publishFieldVisibility(false)
        startVisibilityMonitor()
        if !sessionLocked { screenUnlocked() }
    }

    private func installApplicationMenu() {
        let appMenu = NSMenu()
        let appItem = NSMenuItem()
        appItem.submenu = NSMenu(title: "Shittim Logon")
        add("设置…", #selector(showSettings), to: appItem.submenu!).keyEquivalent = ","
        add("退出 Shittim Logon", #selector(quit), to: appItem.submenu!).keyEquivalent = "q"
        appMenu.addItem(appItem)
        NSApp.mainMenu = appMenu
        let editItem = NSMenuItem()
        editItem.submenu = NSMenu(title: "编辑")
        for (title, action, key) in [("撤销", "undo:", "z"), ("剪切", "cut:", "x"),
                                     ("复制", "copy:", "c"), ("粘贴", "paste:", "v"), ("全选", "selectAll:", "a")] {
            editItem.submenu?.addItem(withTitle: title, action: NSSelectorFromString(action), keyEquivalent: key)
        }
        appMenu.addItem(editItem)
    }

    private var sessionLocked: Bool {
        (CGSessionCopyCurrentDictionary() as? [String: Any])?["CGSSessionScreenIsLocked"] as? Bool == true
    }

    private func hasUndoJournal(_ name: String) -> Bool {
        let url = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent(
            "Library/Application Support/ShittimLogon/StoreBackup/" + name)
        return FileManager.default.fileExists(atPath: url.path)
    }

    private var hasIdleJournal: Bool { hasUndoJournal("ActiveIdle.plist") }

    private var visibilityFile: URL {
        voiceSetting.deletingLastPathComponent().appendingPathComponent("password-field-visible")
    }

    private func publishFieldVisibility(_ visible: Bool) {
        do {
            if visible {
                guard !fieldVisible else { return }
                try FileManager.default.createDirectory(at: visibilityFile.deletingLastPathComponent(),
                                                        withIntermediateDirectories: true)
                try Data().write(to: visibilityFile, options: .atomic)
            } else if FileManager.default.fileExists(atPath: visibilityFile.path) {
                try FileManager.default.removeItem(at: visibilityFile)
            }
            if fieldVisible != visible {
                logger.notice("Native password field visible: \(visible)")
            }
            fieldVisible = visible
        } catch {
            logger.error("Could not publish password field visibility: \(error.localizedDescription)")
        }
    }

    private func startVisibilityMonitor() {
        let child = Process()
        let pipe = Pipe()
        child.executableURL = URL(fileURLWithPath: "/usr/bin/log")
        // Subscribe only to the UI method's boolean. Never subscribe to text or auth messages.
        child.arguments = ["stream", "--style", "compact", "--predicate",
            #"process == "loginwindow" AND (eventMessage ENDSWITH "_setPasswordTextFieldHidden:] | Enter, hidden: 0" OR eventMessage ENDSWITH "_setPasswordTextFieldHidden:] | Enter, hidden: 1")"#]
        child.standardOutput = pipe
        child.standardError = FileHandle.nullDevice
        pipe.fileHandleForReading.readabilityHandler = { [weak self] handle in
            let data = handle.availableData
            if data.isEmpty { handle.readabilityHandler = nil; return }
            DispatchQueue.main.async { self?.consumeVisibility(data) }
        }
        child.terminationHandler = { [weak self] _ in
            DispatchQueue.main.async {
                self?.publishFieldVisibility(false)
                self?.logger.error("Password field visibility monitor exited")
            }
        }
        do { try child.run(); visibilityMonitor = child }
        catch { logger.error("Could not start password field visibility monitor: \(error.localizedDescription)") }
    }

    private func consumeVisibility(_ data: Data) {
        visibilityBuffer.append(data)
        while let newline = visibilityBuffer.firstIndex(of: 10) {
            let line = String(decoding: visibilityBuffer[..<newline], as: UTF8.self)
            visibilityBuffer.removeSubrange(...newline)
            let marker = "_setPasswordTextFieldHidden:] | Enter, hidden: "
            if line.hasSuffix(marker + "1") {
                observedPasswordFieldVisible = false
                publishFieldVisibility(false)
            }
            if line.hasSuffix(marker + "0") {
                // loginwindow can publish this before CGSession reports locked.
                // Retain it until the lock notification instead of losing phase 2.
                observedPasswordFieldVisible = true
                if sessionLocked { publishFieldVisibility(true) }
            }
        }
        if visibilityBuffer.count > 4096 { visibilityBuffer.removeAll() }
    }

    func applicationWillTerminate(_ notification: Notification) {
        if visibilityMonitor?.isRunning == true { visibilityMonitor?.terminate() }
        publishFieldVisibility(false)
    }

    private var voiceSetting: URL {
        FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent(
            "Library/Application Support/ShittimLogon/LockScreenExchange/first-stage-voice")
    }

    private let diagnosticsStatus = NSTextField(wrappingLabelWithString: "")
    private let subtitlePreview = NSTextField(wrappingLabelWithString: "欢迎回来，老师。")
    private let subtitleScale = NSSlider(value: 100, minValue: 50, maxValue: 150, target: nil, action: nil)
    private let subtitleOpacity = NSSlider(value: 55, minValue: 0, maxValue: 100, target: nil, action: nil)
    private let subtitleCorner = NSSlider(value: 0, minValue: 0, maxValue: 30, target: nil, action: nil)
    private let subtitleBorderWidth = NSSlider(value: 0, minValue: 0, maxValue: 8, target: nil, action: nil)
    private let subtitleBackground = NSColorWell()
    private let subtitleText = NSColorWell()
    private let subtitleBorder = NSColorWell()
    private let periodDefaultMusic = NSButton(checkboxWithTitle: "使用默认曲目", target: nil, action: nil)
    private let periodMusicStatus = NSTextField(labelWithString: "")
    private let periodList = NSStackView()
    private let periodPicker = NSPopUpButton()
    private let periodName = NSTextField(string: "")
    private let timeline = SettingsTimeline()
    private let removePeriod = NSButton(title: "移除此时段", target: nil, action: nil)
    private let periodSummary = NSTextField(labelWithString: "")
    private var selectedPeriodID = ""
    private let frameRatePicker = NSPopUpButton()
    private let frameRates = [0, 24, 30, 60, 90, 120, 144, 240, 480]
    private let subtitlesSwitch = NSButton(checkboxWithTitle: "显示字幕", target: nil, action: nil)
    private let sceneSubtitlesSwitch = NSButton(checkboxWithTitle: "背景场景的字幕", target: nil, action: nil)
    private let characterSubtitlesSwitch = NSButton(checkboxWithTitle: "角色前景的字幕", target: nil, action: nil)
    private let settingsTabs = NSTabView()
    private var navigation: [NSButton] = []
    private let settingsStatus = NSTextField(labelWithString: "更改会自动保存")
    private let enabledSwitch = NSButton(checkboxWithTitle: "启用 Shittim Logon", target: nil, action: nil)
    private let saverSwitch = NSButton(checkboxWithTitle: "屏幕保护程序使用 Shittim", target: nil, action: nil)

    @objc private func showSettings() {
        if settingsWindow == nil { buildSettingsWindow() }
        refreshSettings()
        NSApp.activate(ignoringOtherApps: true)
        settingsWindow?.makeKeyAndOrderFront(nil)
    }

    private func buildSettingsWindow() {
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 940, height: 690),
                              styleMask: [.titled, .closable, .miniaturizable, .resizable],
                              backing: .buffered, defer: false)
        window.title = "Shittim Logon 设置"
        window.minSize = NSSize(width: 840, height: 620)
        window.isReleasedWhenClosed = false
        let root = SettingsBackgroundView()
        window.contentView = root
        let sidebar = NSStackView()
        sidebar.orientation = .vertical
        sidebar.alignment = .leading
        sidebar.spacing = 6
        sidebar.edgeInsets = NSEdgeInsets(top: 26, left: 16, bottom: 20, right: 16)
        let brand = NSTextField(labelWithString: "Shittim Logon")
        brand.font = .systemFont(ofSize: 18, weight: .semibold)
        sidebar.addArrangedSubview(brand)
        let edition = NSTextField(labelWithString: "macOS")
        edition.textColor = .secondaryLabelColor
        sidebar.addArrangedSubview(edition)
        sidebar.setCustomSpacing(28, after: edition)
        let titles = ["场景", "声音", "显示与登录", "系统", "关于"]
        let symbols = ["photo.on.rectangle", "speaker.wave.2", "display", "gearshape", "info.circle"]
        for (index, title) in titles.enumerated() {
            let button = NSButton(title: title, target: self, action: #selector(selectSettingsPage(_:)))
            button.tag = [0, 2, 4, 5, 8][index]
            button.bezelStyle = .recessed
            button.setButtonType(.pushOnPushOff)
            button.alignment = .left
            button.image = NSImage(systemSymbolName: symbols[index], accessibilityDescription: nil)
            button.imagePosition = .imageLeading
            button.widthAnchor.constraint(equalToConstant: 150).isActive = true
            button.heightAnchor.constraint(equalToConstant: 36).isActive = true
            sidebar.addArrangedSubview(button)
            navigation.append(button)
        }
        let divider = NSBox()
        divider.boxType = .separator
        settingsTabs.tabViewType = .noTabsNoBorder
        let footer = NSStackView()
        footer.spacing = 12
        settingsStatus.textColor = .secondaryLabelColor
        settingsStatus.font = .systemFont(ofSize: 11)
        let done = NSButton(title: "完成", target: self, action: #selector(closeSettings))
        done.bezelStyle = .rounded
        done.keyEquivalent = "\r"
        footer.addArrangedSubview(settingsStatus)
        footer.addArrangedSubview(NSView())
        footer.addArrangedSubview(done)
        for view in [sidebar, divider, settingsTabs, footer] {
            view.translatesAutoresizingMaskIntoConstraints = false
            root.addSubview(view)
        }
        NSLayoutConstraint.activate([
            sidebar.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            sidebar.topAnchor.constraint(equalTo: root.topAnchor),
            sidebar.widthAnchor.constraint(equalToConstant: 184),
            divider.leadingAnchor.constraint(equalTo: sidebar.trailingAnchor),
            divider.topAnchor.constraint(equalTo: root.topAnchor),
            divider.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            divider.widthAnchor.constraint(equalToConstant: 1),
            settingsTabs.leadingAnchor.constraint(equalTo: divider.trailingAnchor),
            settingsTabs.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            settingsTabs.topAnchor.constraint(equalTo: root.topAnchor),
            settingsTabs.bottomAnchor.constraint(equalTo: footer.topAnchor, constant: -8),
            footer.leadingAnchor.constraint(equalTo: divider.trailingAnchor, constant: 28),
            footer.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -28),
            footer.bottomAnchor.constraint(equalTo: root.bottomAnchor, constant: -18),
            footer.heightAnchor.constraint(equalToConstant: 32)
        ])
        modePicker.addItems(withTitles: ["按时间自动切换", "固定场景"])
        scenePicker.addItems(withTitles: LockScreenPreferences.scenes.map { Self.sceneTitle($0) })
        for control in [modePicker, scenePicker, voiceSwitch, bgmSwitch, voiceSlider, bgmSlider,
                        nightStartField, nightEndField, frameRatePicker, subtitlesSwitch,
                        sceneSubtitlesSwitch, characterSubtitlesSwitch, periodName] as [NSControl] {
            control.target = self
            control.action = #selector(settingsChanged(_:))
        }
        for slider in [voiceSlider, bgmSlider] {
            slider.isContinuous = true
            slider.widthAnchor.constraint(equalToConstant: 230).isActive = true
        }
        voiceSlider.setAccessibilityLabel("语音音量")
        bgmSlider.setAccessibilityLabel("背景音乐音量")
        for label in [voicePercent, bgmPercent] {
            label.alignment = .right
            label.font = .monospacedDigitSystemFont(ofSize: 13, weight: .regular)
            label.widthAnchor.constraint(equalToConstant: 45).isActive = true
        }
        for field in [nightStartField, nightEndField] {
            field.widthAnchor.constraint(equalToConstant: 72).isActive = true
            field.setAccessibilityLabel(field === nightStartField ? "开始时间" : "结束时间")
        }
        sceneChecks = scenePicker.itemTitles.map {
            NSButton(checkboxWithTitle: $0, target: self, action: #selector(settingsChanged(_:)))
        }
        let scenes = settingsPage("场景", description: "按当前时段，从已启用的场景中随机选择；也可以固定一个场景。")
        settingsSection("时段", in: scenes)
        settingsRow("场景模式", [modePicker], in: scenes)
        settingsRow("固定场景", [scenePicker], in: scenes)
        timeline.target = self
        timeline.action = #selector(timelineChanged)
        scenes.addArrangedSubview(timeline)
        timeline.widthAnchor.constraint(equalTo: scenes.widthAnchor, constant: -56).isActive = true
        timeline.heightAnchor.constraint(equalToConstant: 74).isActive = true
        settingsNote("拖动分界线调整开始时间，点击时段编辑场景。", in: scenes)
        periodPicker.target = self
        periodPicker.action = #selector(periodSelected)
        let addPeriod = NSButton(title: "添加时段", target: self, action: #selector(addScenePeriod))
        settingsRow("时段", [periodPicker, addPeriod], in: scenes)
        periodList.orientation = .vertical
        periodList.alignment = .leading
        periodList.spacing = 10
        scenes.addArrangedSubview(periodList)
        let editor = settingsPage("时段", description: "调整此时段的时间、场景与背景音乐。")
        editor.addArrangedSubview(NSButton(title: "‹ 场景", target: self, action: #selector(backToScenes)))
        settingsSection("时间", in: editor)
        periodName.widthAnchor.constraint(equalToConstant: 220).isActive = true
        settingsRow("名称", [periodName], in: editor)
        settingsRow("开始时间", [nightStartField], in: editor)
        settingsRow("结束时间", [nightEndField], in: editor)
        periodSummary.textColor = .secondaryLabelColor
        periodSummary.font = .systemFont(ofSize: 12)
        editor.addArrangedSubview(periodSummary)
        settingsSection("场景", in: editor)
        settingsNote("当前时段未启用场景时，从其他时段中选择。至少保留一个场景。", in: editor)
        let cards = LockScreenPreferences.scenes.enumerated().map { index, scene -> NSView in
            let image = NSImageView()
            let url = Bundle.main.url(forResource: scene, withExtension: "png", subdirectory: "SettingsPreviews")
                ?? project.appendingPathComponent("resources/settings/" + scene + ".png")
            image.image = NSImage(contentsOf: url)
            image.imageScaling = .scaleProportionallyUpOrDown
            image.widthAnchor.constraint(equalToConstant: 160).isActive = true
            image.heightAnchor.constraint(equalToConstant: 90).isActive = true
            image.setAccessibilityLabel(Self.sceneTitle(scene))
            let card = NSStackView(views: [image, sceneChecks[index]])
            card.orientation = .vertical
            card.alignment = .leading
            card.spacing = 6
            return card
        }
        let grid = NSGridView(views: stride(from: 0, to: cards.count, by: 3).map { Array(cards[$0..<min($0 + 3, cards.count)]) })
        grid.columnSpacing = 16
        grid.rowSpacing = 16
        grid.widthAnchor.constraint(equalToConstant: 512).isActive = true
        for index in 0..<3 { grid.column(at: index).width = 160 }
        editor.addArrangedSubview(grid)
        settingsSection("背景音乐", in: editor)
        periodDefaultMusic.target = self
        periodDefaultMusic.action = #selector(togglePeriodMusic)
        editor.addArrangedSubview(periodDefaultMusic)
        editor.addArrangedSubview(periodMusicStatus)
        editor.addArrangedSubview(NSButton(title: "导入此时段的 MP3…", target: self, action: #selector(importPeriodMusic)))
        settingsNote("默认曲目跟随「声音」页中的场景音乐设置；导入后可为此时段单独播放一首曲目。", in: editor)
        removePeriod.target = self
        removePeriod.action = #selector(removeScenePeriod)
        editor.addArrangedSubview(removePeriod)
        let previewButton = NSButton(title: "实时预览", target: self, action: #selector(showPreview))
        previewButton.bezelStyle = .rounded
        editor.addArrangedSubview(previewButton)

        let sound = settingsPage("声音", description: "角色语音和背景音乐分别控制，音量相互独立。")
        settingsSection("语音互动", in: sound)
        sound.addArrangedSubview(voiceSwitch)
        settingsNote("房间里的入场、待机与唤醒，以及前景角色的问候和点击应答。", in: sound)
        settingsRow("音量", [voiceSlider, voicePercent], in: sound)
        settingsSection("背景音乐", in: sound)
        sound.addArrangedSubview(bgmSwitch)
        settingsRow("音量", [bgmSlider, bgmPercent], in: sound)
        musicScenePicker.addItems(withTitles: scenePicker.itemTitles)
        musicScenePicker.selectItem(at: LockScreenPreferences.scenes.firstIndex(of: scene) ?? 0)
        musicScenePicker.target = self
        musicScenePicker.action = #selector(updateMusicControls)
        let chooseMusic = NSButton(title: "导入 MP3…", target: self, action: #selector(importSceneMusic))
        musicReset.target = self
        musicReset.action = #selector(resetSceneMusic)
        settingsRow("曲目", [musicScenePicker, chooseMusic, musicReset], in: sound)
        musicTrackStatus.textColor = .secondaryLabelColor
        musicTrackStatus.font = .systemFont(ofSize: 11)
        sound.addArrangedSubview(musicTrackStatus)
        settingsNote("导入后复制到应用数据目录，移动或删除原 MP3 不会影响播放。自动模式跟随当前场景。", in: sound)
        settingsSection("字幕", in: sound)
        sound.addArrangedSubview(subtitlesSwitch)
        sound.addArrangedSubview(sceneSubtitlesSwitch)
        settingsNote("房间里的入场、待机与唤醒惊呼。", in: sound)
        sound.addArrangedSubview(characterSubtitlesSwitch)
        settingsNote("角色站定后的问候与点击应答。字幕开关不影响语音播放。", in: sound)
        settingsSection("输出设备", in: sound)
        settingsNote("跟随 macOS 系统默认输出设备，可在系统设置中调整。", in: sound)
        sound.addArrangedSubview(NSButton(title: "打开声音设置…", target: self, action: #selector(openSoundSettings)))

        sound.addArrangedSubview(NSButton(title: "字幕外观…", target: self, action: #selector(openSubtitleAppearance)))
        let subtitle = settingsPage("字幕外观", description: "预览和调整字幕的底色、文字与字号。")
        subtitle.addArrangedSubview(NSButton(title: "‹ 声音", target: self, action: #selector(backToSound)))
        buildSubtitleAppearance(in: subtitle)

        let display = settingsPage("显示与登录", description: "动画通过 macOS 墙纸扩展显示，账户和密码界面由系统管理。")
        settingsSection("渲染质量", in: display)
        frameRatePicker.addItems(withTitles: frameRates.map { $0 == 0 ? "不限制" : "\($0) FPS" })
        settingsRow("帧率上限", [frameRatePicker], in: display)
        settingsNote("不限制时跟随显示器刷新率；降低上限可以减少绘制开销。", in: display)
        settingsSection("密码界面", in: display)
        settingsNote("检测到系统密码输入框后，播放唤醒反应，再切换到前景角色与特效。", in: display)
        settingsSection("显示器", in: display)
        settingsNote("场景跟随系统墙纸扩展分配的显示器，画面按显示区域自动适配。", in: display)
        settingsSection("时钟", in: display)
        settingsNote("锁屏时间与日期使用 macOS 原生显示；在「锁定屏幕」系统设置中调整。", in: display)
        display.addArrangedSubview(NSButton(title: "打开锁定屏幕设置…", target: self, action: #selector(openLockSettings)))
        settingsSection("屏幕保护程序", in: display)
        saverSwitch.target = self
        saverSwitch.action = #selector(toggleSaver)
        display.addArrangedSubview(saverSwitch)

        let system = settingsPage("系统", description: "管理启动、动画启用状态和诊断资料。")
        settingsSection("Shittim Logon", in: system)
        enabledSwitch.target = self
        enabledSwitch.action = #selector(enable)
        system.addArrangedSubview(enabledSwitch)
        settingsNote("锁屏时自动启用动画；关闭后设置和文件保留。", in: system)
        loginSwitch.target = self
        loginSwitch.action = #selector(toggleLogin)
        system.addArrangedSubview(loginSwitch)
        settingsSection("疑难解答", in: system)
        system.addArrangedSubview(NSButton(title: "打开配置目录", target: self, action: #selector(openConfiguration)))
        system.addArrangedSubview(NSButton(title: "恢复原锁屏", target: self, action: #selector(disable)))
        settingsNote("恢复原锁屏会还原本应用保存的墙纸选项。", in: system)

        system.addArrangedSubview(NSButton(title: "检查运行状态…", target: self, action: #selector(openDiagnostics)))
        settingsSection("高级", in: system)
        system.addArrangedSubview(NSButton(title: "高级设置…", target: self, action: #selector(openAdvanced)))
        let advanced = settingsPage("高级设置", description: "macOS 登录与系统集成。")
        advanced.addArrangedSubview(NSButton(title: "‹ 系统", target: self, action: #selector(backToSystem)))
        settingsSection("登录方式", in: advanced)
        settingsNote("密码、Touch ID 与自动登录由 macOS 管理。更改登录方式请使用系统设置。", in: advanced)
        advanced.addArrangedSubview(NSButton(title: "打开锁定屏幕设置…", target: self, action: #selector(openLockSettings)))
        settingsSection("配置文件", in: advanced)
        advanced.addArrangedSubview(NSButton(title: "打开配置目录", target: self, action: #selector(openConfiguration)))
        let diagnostics = settingsPage("疑难解答", description: "当前运行信息及问题反馈所需的资料。")
        diagnostics.addArrangedSubview(NSButton(title: "‹ 系统", target: self, action: #selector(backToSystem)))
        settingsSection("运行状态", in: diagnostics)
        diagnostics.addArrangedSubview(diagnosticsStatus)
        diagnosticsStatus.font = .monospacedSystemFont(ofSize: 12, weight: .regular)
        diagnostics.addArrangedSubview(NSButton(title: "重新检查", target: self, action: #selector(refreshDiagnostics)))
        settingsSection("日志", in: diagnostics)
        diagnostics.addArrangedSubview(NSButton(title: "导出日志与配置…", target: self, action: #selector(exportDiagnostics)))

        let about = settingsPage("关于", description: "Shittim Logon · macOS")
        settingsSection("文件与来源", in: about)
        settingsNote("基于 helloyork/shittim-logon 的 macOS fork。原版配置程序的栏目与分组作为设置界面重写依据。", in: about)
        about.addArrangedSubview(NSButton(title: "GitHub 项目主页", target: self, action: #selector(openProjectReadme)))
        settingsSection("版权与第三方声明", in: about)
        settingsNote("角色、图像、音乐及 Spine 运行时的权利归各自权利人，详见资源目录中的许可证和声明。", in: about)
        about.addArrangedSubview(NSButton(title: "查看许可证文件", target: self, action: #selector(openLicenses)))
        navigation.first?.state = .on
        settingsTabs.selectTabViewItem(at: 0)
        window.center()
        settingsWindow = window
    }

    private static func sceneTitle(_ scene: String) -> String {
        (scene.hasPrefix("day") ? "白天 " : "夜晚 ") + String(scene.suffix(1))
    }

    private func settingsPage(_ title: String, description: String) -> NSStackView {
        let stack = NSStackView()
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 14
        stack.edgeInsets = NSEdgeInsets(top: 26, left: 28, bottom: 28, right: 28)
        let heading = NSTextField(labelWithString: title)
        heading.font = .systemFont(ofSize: 25, weight: .semibold)
        stack.addArrangedSubview(heading)
        settingsNote(description, in: stack)
        let scroll = NSScrollView()
        scroll.hasVerticalScroller = true
        scroll.drawsBackground = false
        let document = SettingsDocumentView()
        document.translatesAutoresizingMaskIntoConstraints = false
        scroll.documentView = document
        stack.translatesAutoresizingMaskIntoConstraints = false
        document.addSubview(stack)
        NSLayoutConstraint.activate([
            document.widthAnchor.constraint(equalTo: scroll.contentView.widthAnchor),
            stack.leadingAnchor.constraint(equalTo: document.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: document.trailingAnchor),
            stack.topAnchor.constraint(equalTo: document.topAnchor),
            stack.bottomAnchor.constraint(equalTo: document.bottomAnchor)
        ])
        let tab = NSTabViewItem(identifier: title)
        tab.label = title
        tab.view = scroll
        settingsTabs.addTabViewItem(tab)
        return stack
    }

    private func settingsSection(_ title: String, in stack: NSStackView) {
        let label = NSTextField(labelWithString: title)
        label.font = .systemFont(ofSize: 14, weight: .semibold)
        let line = NSBox()
        line.boxType = .separator
        stack.addArrangedSubview(line)
        line.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -56).isActive = true
        stack.addArrangedSubview(label)
    }

    private func settingsNote(_ text: String, in stack: NSStackView) {
        let label = NSTextField(wrappingLabelWithString: text)
        label.font = .systemFont(ofSize: 12)
        label.textColor = .secondaryLabelColor
        stack.addArrangedSubview(label)
        label.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -56).isActive = true
    }

    private func settingsRow(_ title: String, _ controls: [NSView], in stack: NSStackView) {
        let label = NSTextField(labelWithString: title)
        label.widthAnchor.constraint(equalToConstant: 88).isActive = true
        let row = NSStackView(views: [label] + controls)
        row.spacing = 12
        stack.addArrangedSubview(row)
    }

    @objc private func selectSettingsPage(_ sender: NSButton) {
        settingsTabs.selectTabViewItem(at: sender.tag)
        for button in navigation { button.state = button === sender ? .on : .off }
    }
    @objc private func closeSettings() { settingsWindow?.performClose(nil) }
    @objc private func openSoundSettings() { NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension")!) }
    @objc private func openLockSettings() { NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.Lock-Screen-Settings.extension")!) }
    @objc private func openConfiguration() { NSWorkspace.shared.open(LockScreenPreferences.file.deletingLastPathComponent()) }
    @objc private func openProjectReadme() { NSWorkspace.shared.open(URL(string: "https://github.com/AndyZhang32767/shittim-logon-Mac")!) }
    @objc private func openLicenses() {
        guard let notice = Bundle.main.url(forResource: "NOTICE", withExtension: "md", subdirectory: "Licenses") else { return }
        NSWorkspace.shared.activateFileViewerSelecting([notice])
    }

    private func buildSubtitleAppearance(in stack: NSStackView) {
        subtitlePreview.wantsLayer = true
        subtitlePreview.widthAnchor.constraint(equalToConstant: 420).isActive = true
        subtitlePreview.heightAnchor.constraint(equalToConstant: 72).isActive = true
        stack.addArrangedSubview(subtitlePreview)
        settingsSection("字幕外观", in: stack)
        for (title, control) in [("底色", subtitleBackground), ("文字颜色", subtitleText), ("边框颜色", subtitleBorder)] {
            control.target = self
            control.action = #selector(settingsChanged(_:))
            settingsRow(title, [control], in: stack)
        }
        for (title, control) in [("不透明度", subtitleOpacity), ("边框粗细", subtitleBorderWidth), ("圆角", subtitleCorner), ("字号", subtitleScale)] {
            control.target = self
            control.action = #selector(settingsChanged(_:))
            control.widthAnchor.constraint(equalToConstant: 260).isActive = true
            control.setAccessibilityLabel(title)
            settingsRow(title, [control], in: stack)
        }
        settingsNote("0 为直角。字幕使用随软件附带的字体；外观更改应用于下一条字幕。", in: stack)
    }

    @objc private func togglePeriodMusic() {
        let period = preferences.effectivePeriods.first { $0.id == selectedPeriodID }
        if periodDefaultMusic.state == .off,
           let period, !FileManager.default.fileExists(atPath: LockScreenPreferences.file.deletingLastPathComponent().appendingPathComponent(period.musicPath).path) {
            importPeriodMusic()
            refreshSettings()
        } else {
            updateSelectedPeriod { $0.customMusic = periodDefaultMusic.state == .off }
            savePeriods()
        }
    }
    @objc private func importPeriodMusic() {
        guard let settingsWindow, let period = preferences.effectivePeriods.first(where: { $0.id == selectedPeriodID }) else { return }
        var ownTrack = period
        ownTrack.musicSourceID = period.id
        let destination = LockScreenPreferences.file.deletingLastPathComponent().appendingPathComponent(ownTrack.musicPath)
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.mp3]
        panel.message = "选择「\(period.title)」时段的背景音乐。"
        panel.beginSheetModal(for: settingsWindow) { [weak self] response in
            guard response == .OK, let url = panel.url, let self else { return }
            do {
                _ = try AVAudioPlayer(contentsOf: url)
                let data = try Data(contentsOf: url, options: .mappedIfSafe)
                try FileManager.default.createDirectory(at: destination.deletingLastPathComponent(), withIntermediateDirectories: true)
                try data.write(to: destination, options: .atomic)
                var schedule = self.preferences.effectivePeriods
                if let index = schedule.firstIndex(where: { $0.id == period.id }) {
                    schedule[index].customMusic = true
                    schedule[index].musicSourceID = period.id
                    self.preferences.periods = schedule
                    self.savePeriods()
                }
            } catch { self.showMessage("无法导入背景音乐", detail: error.localizedDescription) }
        }
    }

    private func refreshSubtitleAppearance() {
        subtitleScale.integerValue = preferences.subtitleScale ?? 100
        subtitleOpacity.integerValue = preferences.subtitleOpacity ?? 55
        subtitleCorner.integerValue = preferences.subtitleCorner ?? 0
        subtitleBorderWidth.integerValue = preferences.subtitleBorderWidth ?? 0
        subtitleBackground.color = Self.color(preferences.subtitleBackgroundColor, fallback: .black)
        subtitleText.color = Self.color(preferences.subtitleTextColor, fallback: .white)
        subtitleBorder.color = Self.color(preferences.subtitleBorderColor, fallback: .white)
        subtitlePreview.font = .systemFont(ofSize: 18 * CGFloat(subtitleScale.doubleValue / 100))
        subtitlePreview.textColor = subtitleText.color
        subtitlePreview.layer?.backgroundColor = subtitleBackground.color.withAlphaComponent(CGFloat(subtitleOpacity.doubleValue / 100)).cgColor
        subtitlePreview.layer?.borderColor = subtitleBorder.color.cgColor
        subtitlePreview.layer?.borderWidth = CGFloat(subtitleBorderWidth.doubleValue)
        subtitlePreview.layer?.cornerRadius = CGFloat(subtitleCorner.doubleValue)
    }
    private static func color(_ hex: String?, fallback: NSColor) -> NSColor {
        guard let hex, hex.count == 6, let value = UInt32(hex, radix: 16) else { return fallback }
        return NSColor(srgbRed: CGFloat((value >> 16) & 255) / 255, green: CGFloat((value >> 8) & 255) / 255, blue: CGFloat(value & 255) / 255, alpha: 1)
    }
    private static func hex(_ color: NSColor) -> String {
        let rgb = color.usingColorSpace(.sRGB) ?? .black
        return String(format: "%02X%02X%02X", Int((rgb.redComponent * 255).rounded()), Int((rgb.greenComponent * 255).rounded()), Int((rgb.blueComponent * 255).rounded()))
    }
    @objc private func refreshDiagnostics() {
        diagnosticsStatus.stringValue = "菜单栏进程：正在运行\n锁屏动画：\(armed ? "已启用" : "已停用")\n当前场景：\(scene)\n配置文件：\(LockScreenPreferences.file.path)\n系统：\(ProcessInfo.processInfo.operatingSystemVersionString)"
    }
    @objc private func exportDiagnostics() {
        guard let settingsWindow else { return }
        let panel = NSSavePanel()
        panel.nameFieldStringValue = "ShittimLogon-diagnostics.txt"
        panel.allowedContentTypes = [.plainText]
        panel.beginSheetModal(for: settingsWindow) { [weak self] response in
            guard response == .OK, let url = panel.url, let self else { return }
            self.refreshDiagnostics()
            let info = self.diagnosticsStatus.stringValue
            let config = (try? String(contentsOf: LockScreenPreferences.file, encoding: .utf8)) ?? "未保存配置"
            self.settingsStatus.stringValue = "正在导出…"
            DispatchQueue.global(qos: .utility).async {
                let child = Process()
                let pipe = Pipe()
                child.executableURL = URL(fileURLWithPath: "/usr/bin/log")
                child.arguments = ["show", "--last", "10m", "--style", "compact", "--predicate", "subsystem == 'dev.shittim.logon.lockscreen'"]
                child.standardOutput = pipe
                child.standardError = pipe
                do {
                    try child.run()
                    let data = pipe.fileHandleForReading.readDataToEndOfFile()
                    child.waitUntilExit()
                    let report = info + "\n\n配置\n" + config + "\n\n最近十分钟应用日志\n" + String(decoding: data, as: UTF8.self)
                    try report.write(to: url, atomically: true, encoding: .utf8)
                    DispatchQueue.main.async { self.settingsStatus.stringValue = "已导出" }
                } catch {
                    DispatchQueue.main.async { self.showMessage("无法导出日志", detail: error.localizedDescription) }
                }
            }
        }
    }

    private func updateSelectedPeriod(_ edit: (inout LockScenePeriod) -> Void) {
        var schedule = preferences.effectivePeriods
        guard let index = schedule.firstIndex(where: { $0.id == selectedPeriodID }) else { return }
        edit(&schedule[index])
        preferences.periods = schedule
    }

    @objc private func periodCardSelected(_ sender: NSButton) {
        selectedPeriodID = preferences.effectivePeriods[sender.tag].id
        refreshSettings()
        showDetailPage(1, parent: 0)
    }
    private func showDetailPage(_ index: Int, parent: Int) {
        settingsTabs.selectTabViewItem(at: index)
        for button in navigation { button.state = button.tag == parent ? .on : .off }
    }
    @objc private func backToScenes() { showDetailPage(0, parent: 0) }
    @objc private func backToSound() { showDetailPage(2, parent: 2) }
    @objc private func backToSystem() { showDetailPage(5, parent: 5) }
    @objc private func openSubtitleAppearance() { showDetailPage(3, parent: 2) }
    @objc private func openAdvanced() { showDetailPage(6, parent: 5) }
    @objc private func openDiagnostics() { refreshDiagnostics(); showDetailPage(7, parent: 5) }

    @objc private func periodSelected() {
        let schedule = preferences.effectivePeriods
        guard schedule.indices.contains(periodPicker.indexOfSelectedItem) else { return }
        selectedPeriodID = schedule[periodPicker.indexOfSelectedItem].id
        refreshSettings()
    }
    @objc private func timelineChanged() {
        selectedPeriodID = timeline.selectedID
        if let start = timeline.editedStart {
            updateSelectedPeriod { $0.start = start }
            timeline.editedStart = nil
            savePeriods()
        } else { refreshSettings(); showDetailPage(1, parent: 0) }
    }
    @objc private func addScenePeriod() {
        if let id = preferences.splitLongestPeriod() { selectedPeriodID = id; savePeriods(); showDetailPage(1, parent: 0) }
    }
    @objc private func removeScenePeriod() {
        var schedule = preferences.effectivePeriods
        guard schedule.count > 1 else { return }
        schedule.removeAll { $0.id == selectedPeriodID }
        guard schedule.contains(where: { !$0.scenes.isEmpty }) else { return }
        preferences.periods = schedule
        selectedPeriodID = schedule[0].id
        savePeriods()
        backToScenes()
    }
    private func savePeriods() {
        preferences.drawScene()
        do { try preferences.save(); settingsStatus.stringValue = "已保存" }
        catch { settingsStatus.stringValue = "保存失败"; showMessage("无法保存设置", detail: error.localizedDescription) }
        refreshSettings()
    }

    private func refreshSettings() {
        enabledSwitch.state = armed ? .on : .off
        enabledSwitch.isEnabled = operation == nil
        saverSwitch.state = hasIdleJournal ? .on : .off
        saverSwitch.isEnabled = operation == nil
        loginSwitch.state = SMAppService.mainApp.status == .enabled ? .on : .off
        modePicker.selectItem(at: preferences.automatic ? 0 : 1)
        scenePicker.selectItem(at: LockScreenPreferences.scenes.firstIndex(of: preferences.fixedScene) ?? 0)
        scenePicker.isEnabled = !preferences.automatic
        refreshSubtitleAppearance()
        let schedule = preferences.effectivePeriods
        if !schedule.contains(where: { $0.id == selectedPeriodID }) { selectedPeriodID = preferences.period().id }
        let selected = schedule.firstIndex { $0.id == selectedPeriodID } ?? 0
        let period = schedule[selected]
        let next = schedule[(selected + 1) % schedule.count]
        periodPicker.removeAllItems()
        periodPicker.addItems(withTitles: schedule.map { $0.title })
        periodPicker.selectItem(at: selected)
        for view in periodList.arrangedSubviews { periodList.removeArrangedSubview(view); view.removeFromSuperview() }
        for (index, item) in schedule.enumerated() {
            let end = schedule[(index + 1) % schedule.count].start
            let times = schedule.count == 1 ? "全天" : String(format: "%02d:%02d – %02d:%02d", item.start / 60, item.start % 60, end / 60, end % 60)
            let button = NSButton(title: "\(item.title)   ·   \(times)   ·   \(item.scenes.count) 个场景   ›", target: self, action: #selector(periodCardSelected(_:)))
            button.tag = index
            button.bezelStyle = .rounded
            button.alignment = .left
            periodList.addArrangedSubview(button)
        }
        periodDefaultMusic.state = period.customMusic == true ? .off : .on
        periodDefaultMusic.isEnabled = preferences.automatic
        periodMusicStatus.stringValue = period.customMusic == true ? "已选择此时段的自定义曲目" : "使用「声音」页中的默认曲目"
        periodMusicStatus.textColor = .secondaryLabelColor
        periodMusicStatus.font = .systemFont(ofSize: 12)
        periodName.stringValue = period.name
        periodName.isEnabled = preferences.automatic
        periodPicker.isEnabled = preferences.automatic
        removePeriod.isEnabled = preferences.automatic && schedule.count > 1
        timeline.periods = schedule
        timeline.selectedID = selectedPeriodID
        timeline.isEnabled = preferences.automatic
        timeline.needsDisplay = true
        for (field, value) in [(nightStartField, period.start), (nightEndField, next.start)] {
            field.stringValue = String(format: "%02d:%02d", value / 60, value % 60)
            field.isEnabled = preferences.automatic && schedule.count > 1
        }
        periodSummary.stringValue = schedule.count == 1 ? "全天 · 添加时段后可分别设置开始与结束时间" : "结束时间同时为「\(next.title)」的开始时间"
        for (index, button) in sceneChecks.enumerated() {
            button.isEnabled = preferences.automatic
            button.state = period.scenes.contains(LockScreenPreferences.scenes[index]) ? .on : .off
        }
        voiceSwitch.state = FileManager.default.fileExists(atPath: voiceSetting.path) ? .on : .off
        bgmSwitch.state = preferences.bgmEnabled ? .on : .off
        frameRatePicker.selectItem(at: frameRates.firstIndex(of: preferences.normalizedFrameRateLimit) ?? 3)
        subtitlesSwitch.state = preferences.subtitlesEnabled ?? true ? .on : .off
        sceneSubtitlesSwitch.state = preferences.sceneSubtitles ?? true ? .on : .off
        characterSubtitlesSwitch.state = preferences.characterSubtitles ?? true ? .on : .off
        sceneSubtitlesSwitch.isEnabled = subtitlesSwitch.state == .on
        characterSubtitlesSwitch.isEnabled = subtitlesSwitch.state == .on
        voiceSlider.integerValue = preferences.voiceVolume
        bgmSlider.integerValue = preferences.bgmVolume
        voicePercent.stringValue = "\(preferences.voiceVolume)%"
        bgmPercent.stringValue = "\(preferences.bgmVolume)%"
        updateMusicControls()
    }

    private var sceneMusicFile: URL? {
        let index = preferences.automatic
            ? (LockScreenPreferences.scenes.firstIndex(of: scene) ?? -1)
            : musicScenePicker.indexOfSelectedItem
        guard LockScreenPreferences.scenes.indices.contains(index) else { return nil }
        return LockScreenPreferences.file.deletingLastPathComponent()
            .appendingPathComponent("scene-music", isDirectory: true)
            .appendingPathComponent(LockScreenPreferences.scenes[index] + ".mp3")
    }

    @objc private func updateMusicControls() {
        musicScenePicker.isEnabled = !preferences.automatic
        if preferences.automatic,
           let index = LockScreenPreferences.scenes.firstIndex(of: scene) {
            musicScenePicker.selectItem(at: index)
        }
        let customized = sceneMusicFile.map { FileManager.default.fileExists(atPath: $0.path) } ?? false
        let track = customized ? "自选音乐" : "内置音乐"
        musicTrackStatus.stringValue = preferences.automatic
            ? "自动跟随锁屏场景 · " + track
            : "此场景使用" + track
        musicReset.isEnabled = customized
    }

    @objc private func importSceneMusic() {
        guard let settingsWindow, let destination = sceneMusicFile else { return }
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.mp3]
        panel.message = "选择这个场景的背景音乐。"
        panel.beginSheetModal(for: settingsWindow) { [weak self] response in
            guard response == .OK, let url = panel.url else { return }
            do {
                _ = try AVAudioPlayer(contentsOf: url)
                let track = try Data(contentsOf: url, options: .mappedIfSafe)
                try FileManager.default.createDirectory(at: destination.deletingLastPathComponent(),
                                                        withIntermediateDirectories: true)
                try track.write(to: destination, options: .atomic)
                self?.updateMusicControls()
            } catch {
                self?.showMessage("无法导入背景音乐", detail: error.localizedDescription)
            }
        }
    }

    @objc private func resetSceneMusic() {
        guard let url = sceneMusicFile else { return }
        do { try FileManager.default.removeItem(at: url) }
        catch { showMessage("无法还原背景音乐", detail: error.localizedDescription) }
        updateMusicControls()
    }

    @objc private func settingsChanged(_ sender: NSControl) {
        let previous = preferences
        switch sender {
        case modePicker:
            preferences.automatic = modePicker.indexOfSelectedItem == 0
            preferences.drawScene()
        case scenePicker:
            let index = scenePicker.indexOfSelectedItem
            if LockScreenPreferences.scenes.indices.contains(index) {
                preferences.fixedScene = LockScreenPreferences.scenes[index]
            }
        case subtitleScale: preferences.subtitleScale = subtitleScale.integerValue
        case subtitleOpacity: preferences.subtitleOpacity = subtitleOpacity.integerValue
        case subtitleCorner: preferences.subtitleCorner = subtitleCorner.integerValue
        case subtitleBorderWidth: preferences.subtitleBorderWidth = subtitleBorderWidth.integerValue
        case subtitleBackground: preferences.subtitleBackgroundColor = Self.hex(subtitleBackground.color)
        case subtitleText: preferences.subtitleTextColor = Self.hex(subtitleText.color)
        case subtitleBorder: preferences.subtitleBorderColor = Self.hex(subtitleBorder.color)
        case frameRatePicker: preferences.frameRateLimit = frameRates[frameRatePicker.indexOfSelectedItem]
        case subtitlesSwitch: preferences.subtitlesEnabled = subtitlesSwitch.state == .on
        case sceneSubtitlesSwitch: preferences.sceneSubtitles = sceneSubtitlesSwitch.state == .on
        case characterSubtitlesSwitch: preferences.characterSubtitles = characterSubtitlesSwitch.state == .on
        case voiceSlider: preferences.voiceVolume = voiceSlider.integerValue
        case bgmSlider: preferences.bgmVolume = bgmSlider.integerValue
        case bgmSwitch: preferences.bgmEnabled = bgmSwitch.state == .on
        case periodName:
            updateSelectedPeriod { $0.name = periodName.stringValue }
        case nightStartField, nightEndField:
            let parts = (sender as? NSTextField)?.stringValue.split(separator: ":").compactMap { Int($0) } ?? []
            guard parts.count == 2, (0..<24).contains(parts[0]), (0..<60).contains(parts[1]) else {
                showMessage("时间格式无效", detail: "请输入 HH:mm，例如 18:00。")
                refreshSettings()
                return
            }
            let minutes = parts[0] * 60 + parts[1]
            var schedule = preferences.effectivePeriods
            let selected = schedule.firstIndex { $0.id == selectedPeriodID } ?? 0
            let index = sender === nightStartField ? selected : (selected + 1) % schedule.count
            guard !schedule.enumerated().contains(where: { $0.offset != index && $0.element.start == minutes }) else {
                refreshSettings()
                return
            }
            schedule[index].start = minutes
            preferences.periods = schedule.sorted { $0.start < $1.start }
            preferences.drawScene()
        default:
            if sceneChecks.contains(where: { $0 === sender }) {
                let enabled = zip(LockScreenPreferences.scenes, sceneChecks)
                    .filter { $0.1.state == .on }.map { $0.0 }
                let otherScenes = preferences.effectivePeriods.filter { $0.id != selectedPeriodID }.flatMap { $0.scenes }
                guard !enabled.isEmpty || !otherScenes.isEmpty else { refreshSettings(); return }
                updateSelectedPeriod { $0.scenes = enabled }
                preferences.drawScene()
            }
        }
        do {
            if sender === voiceSwitch {
                if voiceSwitch.state == .on {
                    try FileManager.default.createDirectory(at: voiceSetting.deletingLastPathComponent(),
                                                           withIntermediateDirectories: true)
                    try Data().write(to: voiceSetting, options: .atomic)
                } else if FileManager.default.fileExists(atPath: voiceSetting.path) {
                    try FileManager.default.removeItem(at: voiceSetting)
                }
            } else {
                try preferences.save()
            }
            settingsStatus.stringValue = "已保存"
            if previous.scene() != scene, preview?.isRunning == true { showPreview() }
        } catch {
            preferences = previous
            settingsStatus.stringValue = "保存失败"
            showMessage("无法保存设置", detail: error.localizedDescription)
        }
        refreshSettings()
    }

    func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        let title = NSMenuItem(title: operation == nil ? "Shittim Logon" : "Shittim Logon — 正在应用…", action: nil, keyEquivalent: "")
        menu.addItem(title)
        add("设置…", #selector(showSettings), to: menu).keyEquivalent = ","
        add("实时预览", #selector(showPreview), to: menu)
        if preview?.isRunning == true { add("关闭预览", #selector(closePreview), to: menu) }
        menu.addItem(.separator())
        let toggle = add("锁屏时自动启用动画", #selector(enable), to: menu)
        toggle.state = armed ? .on : .off
        toggle.isEnabled = operation == nil
        let saver = add("屏幕保护程序使用 Shittim", #selector(toggleSaver), to: menu)
        saver.state = hasIdleJournal ? .on : .off
        saver.isEnabled = operation == nil
        add("恢复原锁屏", #selector(disable), to: menu).isEnabled = operation == nil
        menu.addItem(.separator())
        add("退出 Shittim Logon", #selector(quit), to: menu).keyEquivalent = "q"
    }

    @discardableResult
    private func add(_ title: String, _ action: Selector, to menu: NSMenu) -> NSMenuItem {
        menu.autoenablesItems = false
        let entry = NSMenuItem(title: title, action: action, keyEquivalent: "")
        entry.target = self
        menu.addItem(entry)
        return entry
    }

    @objc private func showPreview() {
        closePreview()
        let child = Process()
        child.executableURL = Bundle.main.url(forAuxiliaryExecutable: "ShittimPreview")
        let sourceAssets = projectRoot.appendingPathComponent("assets")
        let publishedAssets = voiceSetting.deletingLastPathComponent().appendingPathComponent("assets")
        let assets = FileManager.default.fileExists(atPath: sourceAssets.path) ? sourceAssets : publishedAssets
        child.arguments = [scene, "--window", "960x540", "--assets", assets.path]
        do { try child.run(); preview = child }
        catch { showMessage("无法打开预览", detail: error.localizedDescription) }
    }

    @objc private func closePreview() {
        if let preview, preview.isRunning { preview.terminate() }
        preview = nil
    }

    @objc private func enable() {
        armed.toggle()
        UserDefaults.standard.set(armed, forKey: "animateWhileLocked")
        if !armed { screenUnlocked() }
        refreshSettings()
    }
    @objc private func toggleSaver() {
        run(hasIdleJournal ? ["restore-idle"] : ["enable", scene], success: "", silent: true)
    }

    @objc private func disable() {
        armed = false
        UserDefaults.standard.set(false, forKey: "animateWhileLocked")
        run(["disable"], success: "已恢复原锁屏选项。")
    }

    @objc private func screenLocked() {
        if observedPasswordFieldVisible { publishFieldVisibility(true) }
        guard armed, !quitPending else { return }
        if operation != nil { activationPending = true; return }
        if preferences.automatic, !preferences.pool().contains(preferences.automaticSelection ?? "") {
            preferences.drawScene()
            do { try preferences.save() }
            catch { logger.error("Unable to save automatic scene: \(error.localizedDescription)") }
        }
        guard armed else { return }
        run(["enable-live", scene], success: "", silent: true)
    }

    @objc private func screenUnlocked() {
        observedPasswordFieldVisible = false
        activationPending = false
        publishFieldVisibility(false)
        guard !quitPending else { return }
        // Prepare the next room after this presentation ends. Both phases of a
        // lock must use the room already shown in the overview.
        if preferences.automatic {
            preferences.drawScene()
            do { try preferences.save() }
            catch { logger.error("Unable to prepare next scene: \(error.localizedDescription)") }
        }
        if operation != nil { restorePending = true; return }
        guard hasUndoJournal("ActiveDesktopProbe.plist") else { return }
        run(["restore-live"], success: "", silent: true)
    }

    private func run(_ args: [String], success: String, silent: Bool = false, quitOnSuccess: Bool = false) {
        guard operation == nil else { return }
        let started = ProcessInfo.processInfo.systemUptime
        let action = args.joined(separator: " ")
        logger.notice("startup operation begin: \(action)")
        let child = Process()
        child.executableURL = URL(fileURLWithPath: "/bin/bash")
        child.arguments = [controlScript.path] + args
        let pipe = Pipe()
        child.standardOutput = pipe
        child.standardError = pipe
        child.terminationHandler = { [weak self] result in
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            let status = result.terminationStatus
            DispatchQueue.main.async {
                self?.logger.notice("startup operation end: \(action) elapsed_ms=\(Int((ProcessInfo.processInfo.systemUptime-started)*1000)) status=\(status)")
                self?.operation = nil
                self?.refreshSettings()
                if status == 0 && quitOnSuccess {
                    NSApp.terminate(nil)
                    return
                }
                if self?.quitPending == true && !quitOnSuccess {
                    self?.finishQuit()
                    return
                }
                if quitOnSuccess { self?.quitPending = false }
                if self?.restorePending == true {
                    self?.restorePending = false
                    if self?.sessionLocked == false { self?.screenUnlocked() }
                }
                if self?.activationPending == true {
                    self?.activationPending = false
                    if self?.sessionLocked == true { self?.screenLocked() }
                }
                if silent && status == 0 { return }
                let detail = String(decoding: data, as: UTF8.self)
                if detail.contains("without an active undo journal") {
                    self?.showMessage("需要恢复旧墙纸", detail: "请在 Shittim 菜单中选择「恢复原锁屏」。如果旧备份不可用，请在「系统设置 → 墙纸」中重新选择受影响桌面的墙纸。")
                    return
                }
                if detail.contains("WallpaperMachine is selected") {
                    self?.showMessage("WallpaperMachine 正在提供墙纸", detail: "请在 WallpaperMachine 的「桌面与锁定屏幕」设置中关闭对应的「锁定屏幕」或「屏幕保护程序」选项。")
                    return
                }
                self?.showMessage(status == 0 ? success : "锁屏操作失败",
                                  detail: status == 0 ? "" : detail)
            }
        }
        do { try child.run(); operation = child }
        catch {
            if quitOnSuccess { quitPending = false }
            showMessage("无法执行锁屏操作", detail: error.localizedDescription)
        }
    }

    private func showMessage(_ title: String, detail: String) {
        NSApp.activate(ignoringOtherApps: true)
        let alert = NSAlert()
        alert.messageText = title
        alert.informativeText = detail
        alert.runModal()
    }

    @objc private func quit() {
        guard !quitPending else { return }
        quitPending = true
        closePreview()
        if operation == nil { finishQuit() }
    }

    private func finishQuit() {
        restorePending = false
        activationPending = false
        run(["restore-active"], success: "", silent: true, quitOnSuccess: true)
    }
}

final class SettingsTimeline: NSControl {
    var periods: [LockScenePeriod] = []
    var selectedID = ""
    var editedStart: Int?
    private var draggingID: String?
    private var bar: NSRect { NSRect(x: 0, y: 24, width: bounds.width, height: 40) }
    override func draw(_ dirtyRect: NSRect) {
        guard !periods.isEmpty else { return }
        let points = [0] + periods.map(\.start).filter { $0 > 0 } + [1440]
        for i in 0..<(points.count - 1) {
            let start = points[i], end = points[i + 1]
            let period = periods.last(where: { $0.start <= start }) ?? periods.last!
            let index = periods.firstIndex(where: { $0.id == period.id }) ?? 0
            let rect = NSRect(x: CGFloat(start) / 1440 * bar.width, y: bar.minY,
                              width: CGFloat(end - start) / 1440 * bar.width, height: bar.height)
            let color = [NSColor.systemBlue, .systemIndigo, .systemTeal, .systemPurple][index % 4]
            color.withAlphaComponent(isEnabled ? (period.id == selectedID ? 0.85 : 0.45) : 0.2).setFill()
            rect.fill()
            if rect.width > 50 {
                let title = NSAttributedString(string: period.title, attributes: [.font: NSFont.systemFont(ofSize: 12, weight: .medium), .foregroundColor: NSColor.white])
                title.draw(at: NSPoint(x: rect.midX - title.size().width / 2, y: rect.midY - 7))
            }
        }
        for hour in [0, 6, 12, 18, 24] {
            let title = NSAttributedString(string: String(format: "%02d:00", hour), attributes: [.font: NSFont.monospacedDigitSystemFont(ofSize: 10, weight: .regular), .foregroundColor: NSColor.secondaryLabelColor])
            let x = min(bar.width - title.size().width, max(0, CGFloat(hour) / 24 * bar.width - title.size().width / 2))
            title.draw(at: NSPoint(x: x, y: 4))
        }
        NSColor.separatorColor.setStroke()
        for period in periods where periods.count > 1 {
            let x = CGFloat(period.start) / 1440 * bar.width
            let line = NSBezierPath(); line.move(to: NSPoint(x: x, y: bar.minY)); line.line(to: NSPoint(x: x, y: bar.maxY)); line.lineWidth = 3; line.stroke()
        }
    }
    override func mouseDown(with event: NSEvent) {
        guard isEnabled, !periods.isEmpty else { return }
        let point = convert(event.locationInWindow, from: nil)
        guard bar.contains(point) else { return }
        let minute = Int(point.x / max(1, bar.width) * 1440)
        let boundary = periods.count > 1 ? periods.min(by: { abs($0.start - minute) < abs($1.start - minute) }) : nil
        if let boundary, abs(CGFloat(boundary.start - minute) / 1440 * bar.width) < 8 {
            draggingID = boundary.id
            selectedID = boundary.id
        } else { selectedID = (periods.last(where: { $0.start <= minute }) ?? periods.last!).id }
        sendAction(action, to: target)
    }
    override func mouseDragged(with event: NSEvent) {
        guard isEnabled, let draggingID else { return }
        let point = convert(event.locationInWindow, from: nil)
        let minute = min(1439, max(0, Int((point.x / max(1, bar.width) * 1440 / 5).rounded()) * 5))
        guard !periods.contains(where: { $0.id != draggingID && $0.start == minute }) else { return }
        selectedID = draggingID
        editedStart = minute
        sendAction(action, to: target)
    }
    override func mouseUp(with event: NSEvent) { draggingID = nil }
}

final class SettingsBackgroundView: NSView {
    override func draw(_ dirtyRect: NSRect) {
        NSColor.windowBackgroundColor.setFill()
        dirtyRect.fill()
    }
}

final class SettingsDocumentView: NSView {
    override var isFlipped: Bool { true }
}

let app = NSApplication.shared
let controller = MenuBarController()
app.setActivationPolicy(.accessory)
app.delegate = controller
app.run()
