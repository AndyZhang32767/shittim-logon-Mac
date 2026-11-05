import Foundation
@main struct PreferencesTest {
  static func main() {
    var cal = Calendar(identifier: .gregorian)
    cal.timeZone = TimeZone(secondsFromGMT: 0)!
    func date(_ h: Int, _ m: Int) -> Date {
      cal.date(from: DateComponents(year: 2026, month: 11, day: 5, hour: h, minute: m))!
    }
    var p = LockScreenPreferences()
    assert(p.automatic)
    for (h,m,night) in [(0,0,true),(5,59,true),(6,0,false),(17,59,false),(18,0,true),(23,59,true)] {
      let pool = p.pool(at: date(h,m),calendar: cal)
      assert(pool.count == (night ? 5 : 4))
      assert(pool.allSatisfy { $0.hasPrefix(night ? "night_" : "day_") })
    }
    p.automaticSelection = "night_5"
    assert(p.scene(at: date(6,0),calendar: cal).hasPrefix("day_"))
    p.enabledScenes = ["night_5"]
    assert(p.pool(at: date(12,0),calendar: cal) == ["night_5"])
    p.enabledScenes = nil; p.nightStart = 8*60; p.nightEnd = 10*60
    assert(p.pool(at: date(8,0),calendar: cal).allSatisfy { $0.hasPrefix("night_") })
    assert(p.pool(at: date(10,0),calendar: cal).allSatisfy { $0.hasPrefix("day_") })
    p.nightEnd = p.nightStart
    assert(p.pool(at: date(12,0),calendar: cal).count == 9)
    p.enabledScenes = []; assert(p.pool(at: date(12,0),calendar: cal).count == 9)
    p.automatic = false; p.fixedScene = "night_3"
    assert(p.scene(at: date(12,0),calendar: cal) == "night_3")
    var scheduled = LockScreenPreferences()
    scheduled.periods = scheduled.effectivePeriods
    assert(scheduled.pool(at: date(5,59), calendar: cal).allSatisfy { $0.hasPrefix("night_") })
    assert(scheduled.pool(at: date(6,0), calendar: cal).allSatisfy { $0.hasPrefix("day_") })
    assert(scheduled.pool(at: date(18,0), calendar: cal).allSatisfy { $0.hasPrefix("night_") })
    let added = scheduled.splitLongestPeriod()!
    assert(scheduled.effectivePeriods.count == 3)
    let addedPeriod = scheduled.effectivePeriods.first { $0.id == added }!
    assert(!addedPeriod.scenes.isEmpty)
    scheduled.periods = [LockScenePeriod(name: "晨间", start: 300, scenes: []),
                         LockScenePeriod(name: "晚间", start: 900, scenes: ["night_5"])]
    assert(scheduled.pool(at: date(6,0), calendar: cal) == ["night_5"])
    assert(scheduled.period(at: date(0,0), calendar: cal).name == "晚间")
    assert(scheduled.period(at: date(5,0), calendar: cal).name == "晨间")
    scheduled.periods = [LockScenePeriod(name: "bad", start: -1, scenes: [])]
    assert(scheduled.effectivePeriods.count == 2)
    assert(p.normalizedFrameRateLimit == 60)
    for (input, expected) in [(0,0),(-1,0),(1,24),(24,24),(120,120),(999,480)] {
      p.frameRateLimit = input
      assert(p.normalizedFrameRateLimit == expected)
    }
    assert(p.showsSubtitles(foreground: false) && p.showsSubtitles(foreground: true))
    p.sceneSubtitles = false
    assert(!p.showsSubtitles(foreground: false) && p.showsSubtitles(foreground: true))
    p.subtitlesEnabled = false
    assert(!p.showsSubtitles(foreground: true))
    print("PASS scene selection: time boundaries, custom intervals, fallback, stale selection, fixed mode")
  }
}
