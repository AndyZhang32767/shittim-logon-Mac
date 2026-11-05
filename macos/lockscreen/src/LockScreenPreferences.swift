import Foundation

struct LockScenePeriod: Codable, Equatable, Identifiable {
    var id: String = UUID().uuidString
    var name: String
    var start: Int
    var scenes: [String]
    var customMusic: Bool? = nil
    var musicSourceID: String? = nil
    var musicPath: String {
        "period-music/" + (musicSourceID ?? id).utf8.map { String(format: "%02x", $0) }.joined() + ".mp3"
    }
    var title: String { name.isEmpty ? String(format: "%02d:%02d", start / 60, start % 60) : name }
}

struct LockScreenPreferences: Codable, Equatable {
    static let scenes = (1...4).map { "day_\($0)" } + (1...5).map { "night_\($0)" }
    var automatic = true
    var fixedScene = "night_3"
    var voiceVolume = 45
    var bgmEnabled = false
    var bgmVolume = 40
    // Optional keys keep preferences written by earlier builds readable.
    var frameRateLimit: Int? = nil
    var subtitleScale: Int? = nil
    var subtitleOpacity: Int? = nil
    var subtitleCorner: Int? = nil
    var subtitleBorderWidth: Int? = nil
    var subtitleBackgroundColor: String? = nil
    var subtitleTextColor: String? = nil
    var subtitleBorderColor: String? = nil
    var subtitlesEnabled: Bool? = nil
    var sceneSubtitles: Bool? = nil
    var characterSubtitles: Bool? = nil

    var normalizedFrameRateLimit: Int {
        guard let value = frameRateLimit else { return 60 }
        return value <= 0 ? 0 : min(480, max(24, value))
    }
    func showsSubtitles(foreground: Bool) -> Bool {
        (subtitlesEnabled ?? true) && (foreground ? characterSubtitles ?? true : sceneSubtitles ?? true)
    }

    static let file: URL = {
        let dir = getpwuid(getuid()).flatMap { entry in
            entry.pointee.pw_dir.map { String(cString: $0) }
        } ?? NSHomeDirectory()
        return URL(fileURLWithPath: dir).appendingPathComponent(
            "Library/Application Support/ShittimLogon/LockScreenExchange/preferences.json")
    }()

    static func load() -> Self? {
        guard let data = try? Data(contentsOf: file),
              var prefs = try? JSONDecoder().decode(Self.self, from: data),
              scenes.contains(prefs.fixedScene) else { return nil }
        prefs.voiceVolume = min(100, max(0, prefs.voiceVolume))
        prefs.bgmVolume = min(100, max(0, prefs.bgmVolume))
        return prefs
    }

    func save() throws {
        try FileManager.default.createDirectory(at: Self.file.deletingLastPathComponent(),
                                               withIntermediateDirectories: true)
        try JSONEncoder().encode(self).write(to: Self.file, options: .atomic)
    }

    var periods: [LockScenePeriod]? = nil

    var effectivePeriods: [LockScenePeriod] {
        if let periods {
            var starts = Set<Int>()
            var ids = Set<String>()
            let valid = periods.filter { (0..<1440).contains($0.start) && starts.insert($0.start).inserted && ids.insert($0.id).inserted }
                .sorted { $0.start < $1.start }
            if !valid.isEmpty { return valid }
        }
        let filtered = Self.scenes.filter { enabledScenes?.contains($0) ?? true }
        let enabled = filtered.isEmpty ? Self.scenes : filtered
        let start = nightStart.flatMap { (0..<1440).contains($0) ? $0 : nil } ?? 1080
        let end = nightEnd.flatMap { (0..<1440).contains($0) ? $0 : nil } ?? 360
        if start == end { return [LockScenePeriod(id: "legacy-all", name: "全天", start: 0, scenes: enabled)] }
        return [LockScenePeriod(id: "legacy-day", name: "白天", start: end, scenes: enabled.filter { $0.hasPrefix("day_") }),
                LockScenePeriod(id: "legacy-night", name: "夜晚", start: start, scenes: enabled.filter { $0.hasPrefix("night_") })]
            .sorted { $0.start < $1.start }
    }

    func period(at date: Date = Date(), calendar: Calendar = .current) -> LockScenePeriod {
        let schedule = effectivePeriods
        let parts = calendar.dateComponents([.hour, .minute], from: date)
        let now = (parts.hour ?? 0) * 60 + (parts.minute ?? 0)
        return schedule.last(where: { $0.start <= now }) ?? schedule.last!
    }

    mutating func splitLongestPeriod() -> String? {
        var schedule = effectivePeriods
        let lengths = schedule.indices.map { i in
            schedule.count == 1 ? 1440 : (schedule[(i + 1) % schedule.count].start - schedule[i].start + 1440) % 1440
        }
        guard let i = lengths.indices.max(by: { lengths[$0] < lengths[$1] }), lengths[i] >= 60 else { return nil }
        let added = LockScenePeriod(name: "时段 \(schedule.count + 1)", start: (schedule[i].start + lengths[i] / 2) % 1440, scenes: schedule[i].scenes, customMusic: schedule[i].customMusic, musicSourceID: schedule[i].musicSourceID ?? schedule[i].id)
        schedule.append(added)
        periods = schedule.sorted { $0.start < $1.start }
        return added.id
    }

    var automaticSelection: String? = nil

    var nightStart: Int? = nil
    var nightEnd: Int? = nil
    var enabledScenes: [String]? = nil

    func pool(at date: Date = Date(), calendar: Calendar = .current) -> [String] {
        if periods != nil {
            let selected = period(at: date, calendar: calendar)
            let matching = Self.scenes.filter { selected.scenes.contains($0) }
            if !matching.isEmpty { return matching }
            let fallback = Self.scenes.filter { scene in effectivePeriods.contains { $0.scenes.contains(scene) } }
            return fallback.isEmpty ? Self.scenes : fallback
        }
        let filtered = Self.scenes.filter { enabledScenes?.contains($0) ?? true }
        let active = filtered.isEmpty ? Self.scenes : filtered
        let start = nightStart.flatMap { (0..<1440).contains($0) ? $0 : nil } ?? 18 * 60
        let end = nightEnd.flatMap { (0..<1440).contains($0) ? $0 : nil } ?? 6 * 60
        let parts = calendar.dateComponents([.hour, .minute], from: date)
        let now = (parts.hour ?? 0) * 60 + (parts.minute ?? 0)
        if start == end { return active }
        let night = start < end ? (start..<end).contains(now) : now >= start || now < end
        let matching = active.filter { $0.hasPrefix(night ? "night_" : "day_") }
        return matching.isEmpty ? active : matching
    }

    func scene(at date: Date = Date(), calendar: Calendar = .current) -> String {
        guard automatic else { return fixedScene }
        let candidates = pool(at: date, calendar: calendar)
        if let automaticSelection, candidates.contains(automaticSelection) { return automaticSelection }
        return candidates.first ?? fixedScene
    }

    mutating func drawScene(at date: Date = Date(), calendar: Calendar = .current) {
        if automatic { automaticSelection = pool(at: date, calendar: calendar).randomElement() }
    }
}
