#!/usr/bin/env python3
"""Compile the real settings controls with isolated storage, exercise them, render pages."""
import argparse
import json
import re
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path, default=Path('/tmp/shittim-settings-verification'))
args = parser.parse_args()
here = Path(__file__).resolve().parents[1]
args.output.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='shittim-settings-test-') as temporary:
    temp = Path(temporary)
    source = (here/'src/MenuBarMain.swift').read_text().split('let app = NSApplication.shared')[0]
    # The harness needs access to the production controls in the same generated file.
    source = source.replace('private ', 'fileprivate ')
    source = re.sub(r'fileprivate var voiceSetting: URL \{.*?\n    \}',
                    'fileprivate var voiceSetting: URL { URL(fileURLWithPath: '+json.dumps(str(temp/'voice'))+') }',
                    source, flags=re.S)
    source = re.sub(r'fileprivate var project: URL \{.*?\n    \}',
                    'fileprivate var project: URL { URL(fileURLWithPath: '+json.dumps(str(here))+') }', source, flags=re.S)
    prefs = (here/'src/LockScreenPreferences.swift').read_text()
    prefs = re.sub(r'static let file: URL = \{.*?\n    \}\(\)',
                   'static let file = URL(fileURLWithPath: '+json.dumps(str(temp/'preferences.json'))+')', prefs, flags=re.S)
    source += r'''
let app = NSApplication.shared
app.setActivationPolicy(.accessory)
let controller = MenuBarController()
controller.installApplicationMenu()
let settingsShortcut = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: .command, timestamp: 0, windowNumber: 0, context: nil, characters: ",", charactersIgnoringModifiers: ",", isARepeat: false, keyCode: 43)!
assert(NSApp.mainMenu!.performKeyEquivalent(with: settingsShortcut))
assert(controller.settingsWindow?.isVisible == true)
func require(_ condition: @autoclosure () -> Bool, _ message: String) {
    if !condition() { fatalError(message) }
}
controller.modePicker.selectItem(at: 1)
controller.settingsChanged(controller.modePicker)
require(controller.scenePicker.isEnabled, "fixed scene must be editable")
require(!controller.nightStartField.isEnabled, "time fields must follow automatic mode")
controller.scenePicker.selectItem(at: 2)
controller.settingsChanged(controller.scenePicker)
require(LockScreenPreferences.load()?.fixedScene == "day_3", "scene did not persist")
controller.voiceSlider.integerValue = 37
controller.settingsChanged(controller.voiceSlider)
controller.bgmSlider.integerValue = 62
controller.settingsChanged(controller.bgmSlider)
require(LockScreenPreferences.load()?.voiceVolume == 37, "voice volume did not persist")
require(LockScreenPreferences.load()?.bgmVolume == 62, "music volume did not persist")
controller.frameRatePicker.selectItem(at: 2)
controller.settingsChanged(controller.frameRatePicker)
require(LockScreenPreferences.load()?.normalizedFrameRateLimit == 30, "frame cap did not persist")
controller.subtitlesSwitch.state = .off
controller.settingsChanged(controller.subtitlesSwitch)
require(!controller.sceneSubtitlesSwitch.isEnabled, "subtitle dependencies not applied")
require(LockScreenPreferences.load()?.showsSubtitles(foreground: false) == false, "subtitle setting did not persist")
controller.subtitlesSwitch.state = .on
controller.settingsChanged(controller.subtitlesSwitch)
controller.sceneSubtitlesSwitch.state = .off
controller.settingsChanged(controller.sceneSubtitlesSwitch)
require(LockScreenPreferences.load()?.showsSubtitles(foreground: false) == false, "room subtitle setting ignored")
require(LockScreenPreferences.load()?.showsSubtitles(foreground: true) == true, "foreground subtitle setting changed unexpectedly")
controller.voiceSwitch.state = .on
controller.settingsChanged(controller.voiceSwitch)
require(FileManager.default.fileExists(atPath: controller.voiceSetting.path), "voice flag missing")
controller.voiceSwitch.state = .off
controller.settingsChanged(controller.voiceSwitch)
require(!FileManager.default.fileExists(atPath: controller.voiceSetting.path), "voice flag retained")
controller.modePicker.selectItem(at: 0)
controller.settingsChanged(controller.modePicker)
controller.nightStartField.stringValue = "19:30"
controller.settingsChanged(controller.nightStartField)
require(LockScreenPreferences.load()?.effectivePeriods.contains(where: { $0.id == controller.selectedPeriodID && $0.start == 1170 }) == true, "time did not persist")
let existingCount = controller.preferences.effectivePeriods.count
controller.addScenePeriod()
require(controller.preferences.effectivePeriods.count == existingCount + 1, "add period failed")
controller.periodName.stringValue = "测试时段"
controller.settingsChanged(controller.periodName)
require(LockScreenPreferences.load()?.effectivePeriods.contains(where: { $0.name == "测试时段" }) == true, "period name did not persist")
controller.removeScenePeriod()
require(controller.preferences.effectivePeriods.count == existingCount, "remove period failed")
for index in controller.preferences.effectivePeriods.indices {
    controller.periodPicker.selectItem(at: index)
    controller.periodSelected()
    for button in controller.sceneChecks {
        button.state = .off
        controller.settingsChanged(button)
    }
}
require(controller.preferences.effectivePeriods.flatMap { $0.scenes }.count == 1, "last scene must remain enabled across periods")
controller.settingsWindow?.performClose(nil)
controller.showSettings()
require(controller.voiceSlider.integerValue == 37, "reopen lost settings")
require(controller.settingsTabs.numberOfTabViewItems == 9, "expected five original navigation pages and four detail pages")
controller.openSubtitleAppearance()
require(controller.settingsTabs.selectedTabViewItem?.identifier as? String == "字幕外观", "subtitle detail route failed")
controller.subtitleOpacity.integerValue = 72
controller.settingsChanged(controller.subtitleOpacity)
require(LockScreenPreferences.load()?.subtitleOpacity == 72, "subtitle appearance did not persist")
controller.backToSound()
controller.openAdvanced()
require(controller.settingsTabs.selectedTabViewItem?.identifier as? String == "高级设置", "advanced detail route failed")
controller.openDiagnostics()
require(controller.diagnosticsStatus.stringValue.contains("菜单栏进程"), "diagnostics not populated")
controller.backToScenes()
controller.preferences = LockScreenPreferences()
controller.selectedPeriodID = ""
controller.refreshSettings()
controller.settingsWindow?.makeFirstResponder(nil)
DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) {
    let window = controller.settingsWindow!
    let root = window.contentView!
    let output = URL(fileURLWithPath: OUTPUT_PATH)
    for (appearanceName, appearance) in [("light", NSAppearance.Name.aqua), ("dark", .darkAqua)] {
        window.appearance = NSAppearance(named: appearance)
        for width in [840, 940] {
            window.setContentSize(NSSize(width: width, height: 690))
            for index in 0..<controller.settingsTabs.numberOfTabViewItems {
                let parent = [0,0,2,2,4,5,5,5,8][index]
                controller.showDetailPage(index, parent: parent)
                root.layoutSubtreeIfNeeded()
                let scroll = controller.settingsTabs.selectedTabViewItem!.view as! NSScrollView
                scroll.contentView.scroll(to: .zero)
                scroll.reflectScrolledClipView(scroll.contentView)
                root.displayIfNeeded()
                require(controller.settingsTabs.indexOfTabViewItem(controller.settingsTabs.selectedTabViewItem!) == index,
                        "navigation did not select page")
                require(controller.navigation.filter { $0.state == .on }.count == 1, "ambiguous navigation selection")
                let rep = root.bitmapImageRepForCachingDisplay(in: root.bounds)!
                root.cacheDisplay(in: root.bounds, to: rep)
                let name = "\(appearanceName)-\(width)-\(index).png"
                try! rep.representation(using: .png, properties: [:])!.write(to: output.appendingPathComponent(name))
                if let document = scroll.documentView, document.bounds.height > scroll.contentView.bounds.height {
                    scroll.contentView.scroll(to: NSPoint(x: 0, y: document.bounds.height - scroll.contentView.bounds.height))
                    scroll.reflectScrolledClipView(scroll.contentView)
                    root.displayIfNeeded()
                    let bottom = root.bitmapImageRepForCachingDisplay(in: root.bounds)!
                    root.cacheDisplay(in: root.bounds, to: bottom)
                    try! bottom.representation(using: .png, properties: [:])!.write(to: output.appendingPathComponent(name.replacingOccurrences(of: ".png", with: "-bottom.png")))
                }
            }
        }
    }
    print("PASS settings: Command-comma, mode dependencies, scene/time/audio/frame/subtitle persistence, last-scene guard, reopen, nine-page navigation; 36 renders")
    NSApp.terminate(nil)
}
app.run()
'''.replace('OUTPUT_PATH', json.dumps(str(args.output.resolve())))
    (temp/'main.swift').write_text(source)
    (temp/'LockScreenPreferences.swift').write_text(prefs)
    subprocess.run(['swiftc', '-target', 'arm64-apple-macos26.0', str(temp/'main.swift'),
                    str(temp/'LockScreenPreferences.swift'), '-framework', 'AppKit', '-o', str(temp/'check')], check=True)
    subprocess.run([str(temp/'check')], check=True, timeout=60)
