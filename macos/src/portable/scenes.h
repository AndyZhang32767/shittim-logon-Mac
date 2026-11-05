// shittim-logon / adapter / scenes.h
//
// Which scene the logon screen shows, and which character stands in front of it:
// the config format, the parser, and the table that maps a name to a set of Spine
// animation tracks.
//
// **The real table is not in this repository.** What is here is the mechanism with
// a placeholder table in it. The actual rows are a list of one particular game's
// animation names and how they combine, which is a catalogue of somebody else's
// assets rather than anything this project wrote, and it is left out for the same
// reason no skeleton or atlas byte is here. Everything that makes the mechanism
// worth reading -- the grammar, the parser, the defaults, the failure behaviour --
// is unchanged.
//
// Two things the shape of this file is trying to say, both learned the hard way:
//
//   * A scene is not arithmetic. It is tempting to write `night_N -> Idle_(N-1)`
//     and be done. That held until a companion character turned out to appear in
//     exactly two of nine scenes, as a specific pairing rather than a property of
//     the room -- and an earlier version that assumed one companion per room played
//     two of them at once, putting the same character on screen twice. So the table
//     is a table, and Resolve() is an exact match with no parsing in it.
//
//   * Nothing may assume an animation exists. spine-cpp's setAnimation *aborts the
//     process* on an unknown name. On a logon screen that abort lands somewhere
//     nobody can see it and nobody can dismiss it, so every play goes through a
//     lookup that refuses instead. Two exports of the same character were not even
//     the same runtime version here -- one was a 3.8 export that the 4.2 runtime
//     rejects outright -- and a build that assumed otherwise failed loudly, which
//     was the only mercy in it.
//
// The parser is deliberately free of Spine and of Windows: text in, entries out, so
// it can be tested with no assets, no VM and no logon screen.

#pragma once

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// The subtitle panel's own types, for the style block the settings carry. It is
// arithmetic and colour and nothing else -- no Windows, no spine -- so including it
// here does not cost render_still.exe or regression.exe anything they did not
// already have.
#include "subtitle.h"

namespace scenes {

// ------------------------------------------------------------------ the config
//
// One scene per line. A leading '+' means active; everything else is inert and is
// there so somebody can see what they could turn on. Blank lines and lines starting
// with '#' are ignored.
//
//     night_1
//     night_2
//     +night_3
//     day_1
//     +day_2
//
// At each logon one active scene is chosen at random. Activating only night_* is
// how somebody who wants only the night scenes says so.
//
// The parser is deliberately free of spine and of Windows: it is pure text in,
// entries out, so render/bin/regression.exe can test it with no assets, no VM and
// no logon screen -- which is the only kind of test this project trusts to run
// before every change.

struct Entry {
    std::string name;
    bool        active = false;
};

// ------------------------------------------------------------------ settings
//
// The same file also carries `key=value` lines. One per line, no sections, no
// quoting, because the person editing it found this repository through a video and
// should not have to learn a format to change what they see.
//
//     clock_over_character=false
//     force_24_hour=true
//     clock_offset_x=0
//     clock_offset_y=0
//     experimental=false
//     follow_time_of_day=true
//     character_antialias=auto
//     character_offset_x=0
//
// Shown with the values they actually default to, which is what a fresh file gets.
// This block said `false` for both of the last two long after they were flipped, and
// a stale comment about a default is worse than none: it is the first place anybody
// looks to answer "what does it do out of the box".
//
// A line is a setting if it contains '='; anything else is a scene. That is the
// whole grammar, and it means a scene name can never be mistaken for a setting or
// the other way round -- no scene name contains '=' and no key is a bare word.

// How hard the foreground character is antialiased.
//
// She is drawn into a target twice the screen's size and averaged down, which is 4x
// supersampling of her layer and nothing else's. Why nothing cheaper works on her is
// in overlay/src/spine_layer.h beside `fgSS`: the edge that aliases is *inside* her
// texture, so it is neither a geometry edge for MSAA to find nor minification for a
// mip chain to fix.
//
// It is a dial rather than a fixed quality setting because the right answer depends
// on how large she lands, and the two ends of that are far apart:
//
//   1920x1080   she is drawn at roughly her artwork's own size, her outline lands on
//               whole pixels, and without the supersample it steps down her coat in
//               single pixels with no intermediate value.
//   3840x2160   she is drawn about twice that size, so the artwork is magnified and
//               the texture filter has already spread her edge across two screen
//               pixels. Averaging a 2x render on top of an edge that already has no
//               aliasing left in it is a second blur, and it reads as soft.
//
// That second row is a user report, not a measurement this project took: it is why
// this setting exists, and the material is not what is short.
enum class CharacterAA {
    Auto,   // by the height of the screen -- see AutoCharacterSuper
    Off,
    On,
};

// Where `auto` stops supersampling her, in pixels of screen height.
//
// **Deliberately high enough that it only ever changes a 4K screen.** Everything this
// project has measured was measured with the supersample on, and 2560x1440 -- where
// she lands about a third larger than her artwork -- has never been looked at either
// way. Putting the line just under 2160 keeps every screen that was measured on the
// behaviour it was measured with, and moves only the one that was reported. Somebody
// at 1440p who thinks she is soft has `character_antialias=off` and does not need a
// guess made on their behalf.
inline constexpr int kAutoAaOffHeight = 2000;

inline int AutoCharacterSuper(int screenHeightPx) {
    return screenHeightPx >= kAutoAaOffHeight ? 1 : 2;
}

// The supersample factor a setting asks for on a screen this tall. 1 is off.
inline int CharacterSuper(CharacterAA aa, int screenHeightPx) {
    if (aa == CharacterAA::Off) return 1;
    if (aa == CharacterAA::On)  return 2;
    return AutoCharacterSuper(screenHeightPx);
}

// How far the clock may be moved from where the composition puts it, as a fraction
// of the screen. Wide, because this one is insurance against a typo rather than a
// judgement about a picture: half a screen in either direction is already further
// than anybody sensibly wants, and `50` typed for `0.50` is the failure being
// caught -- see ParseFrac.
inline constexpr float kClockOffsetLimit = 0.5f;

// How far the character may be moved from where the framing puts her, as a fraction
// of the screen. Clamped for the same reason clock_offset_y is -- see ParseFrac --
// and tighter than the clock's, because moving her is what walks her into the
// credential column: a quarter of the screen is already past it.
inline constexpr float kCharacterOffsetLimit = 0.25f;

// How often she says something while the room is idle, in seconds, and the range
// the config file will accept.
//
// **30 rather than the reference wallpaper's 15.** A wallpaper is looked at; a logon
// screen is walked past, and a machine locked in a room somebody is working in is
// the normal case rather than the exception. The floor is the reference's own
// interval, so nobody is prevented from having what the wallpaper has; the ceiling
// is high enough -- most of three hours -- that "on, but effectively never" is
// expressible without inventing a second setting to say it with.
//
// Spent in **stepped** seconds, never on the wall clock. The overlay does not step
// while the display is off (`DisplayIsUsable`) or while Windows' own lock screen is
// up on the other desktop (R17), and a countdown that kept running through either
// would be a machine talking to a dark room. R46 is what a clock that ran while
// nothing was drawn cost the last time.
inline constexpr int kVoiceIdleIntervalDefault = 30;
inline constexpr int kVoiceIdleIntervalMin     = 15;
inline constexpr int kVoiceIdleIntervalMax     = 10000;

// Which voice pack she speaks from: the **name** of one, not a path.
//
// `bgm_track`'s rule, adopted here for the same reasons and with the same character
// set. `factory` is the pack that ships as `assets\voice.pak`; any other id is
// `assets\voice-<id>.pak`, which is the whole of what it takes to ship a second
// language; `custom` is one imported through the settings app, which lives at
// `%ProgramData%\ShittimLogon\voice-custom.pak` -- see overlay/src/voiceslot.h.
//
// **A pack changes what is heard, never what is said or when.** Every pack holds the
// same clip names, because the names are `voice::AllClipNames()` and that table is what
// the schedule, the subtitles and the expressions are all driven from: a pack in
// another language is the same 75 entries with different recordings behind them. One
// that is missing a name is a line that silently never plays, which is why both
// `render/make-voicepack.ps1` and `voicebake::BakeVoicePack` refuse to produce one
// without naming what is absent.
//
// It is independent of `voice_subtitle_language`: which language is *heard* and which
// language is *read* are two choices, and somebody who wants Korean audio under Chinese
// subtitles is not misconfigured.
inline constexpr const char *kVoicePackFactory = "factory";
inline constexpr const char *kVoicePackCustom  = "custom";
inline constexpr size_t kVoicePackMaxLen = 32;

inline bool VoicePackIsCustom(const std::string &id) { return id == kVoicePackCustom; }

// ---------------------------------------------------------------------------
// Background music
//
// The second thing here that makes a noise, and the one that keeps making it: her
// voice is a line every thirty seconds, this runs for as long as the screen is up.
// Off by default for exactly the reason the voice is -- see `Settings::voice`.

// Which track plays: the **name** of one, not a path.
//
// `custom` is the one somebody imported for themselves, which lives at
// `%ProgramData%\ShittimLogon\bgm-custom.pak` -- copied there and decoded by the
// settings app, never referenced where it came from. overlay/src/bgmpack.h has the
// three reasons a path was the wrong thing to record, and none of them has an
// exception.
//
// Anything else names one of the tracks that shipped: `factory` is `assets\bgm.pak`,
// and any other id is `assets\bgm-<id>.pak`. **A name rather than the two-state enum
// this started as**, because a second shipped track should be a file added to a
// package and a line in a config file, not also a change to this header, the overlay,
// the settings app and a regression case.
//
// The character set is deliberately narrow -- lowercase letters, digits, `-`, `_`,
// `.` -- so that a value read out of a config file cannot be a path, a UNC name or a
// relative traversal. `ParseBgmTrack` enforces it and reports anything else as an
// unreadable value rather than trying to make sense of it.
inline constexpr const char *kBgmTrackFactory = "factory";
inline constexpr const char *kBgmTrackCustom  = "custom";
inline constexpr size_t kBgmTrackMaxLen = 32;

inline bool BgmTrackIsCustom(const std::string &id) { return id == kBgmTrackCustom; }

// 0..100, on the same squared curve the voice uses.
//
// Lower than the voice's 50 because it is a bed rather than a line: at equal settings
// the music would be the louder of the two for the whole screen, and what it is for is
// being there rather than being listened to. Both dials are in the settings app and
// this is only where they start.
inline constexpr int kBgmVolumeDefault = 40;

// What the music drops to while she is speaking, as a percentage of its own volume.
//
// **A second coefficient rather than a share of the first**, and the two are set
// independently: `bgm_volume` is how loud the music is in the room, and this is how
// far it gets out of the way of a voice line. A person who wants the music loud and
// the ducking deep is asking for two different things, and one dial cannot express
// both.
//
// 35 is where the constant was when the ducking was not a setting. 100 switches it
// off, which is a legitimate answer on a machine where the voice is off anyway.
inline constexpr int kBgmDuckDefault = 35;

// The ceiling on how many frames a second the scene is drawn at. 0 is no ceiling.
//
// **This exists because there was never a real one.** `--fps 60` names the waitable
// timer's period, and in the tier that draws, the timer is not what the loop waits on
// -- DCompositionWaitForCompositorClock is, so the rate has always been the display's
// refresh rate. Measured on the owner's machine 2026-09-11: 164 consecutive samples
// between 160 and 181 fps against a 180 Hz panel, out of a process started with
// `--fps 60`. R56. On a 60 Hz panel the two answers coincide, which is why every
// number this project has recorded looked right.
//
// 0 keeps exactly that -- one frame per compositor tick, which is what a machine with
// headroom should do and what 1.2.1 shipped. A non-zero value is held against a
// deadline no message can reset, so it is a ceiling in the sense the name claims.
//
// The floor is not 1. Below film rate the room stops reading as an animation and
// starts reading as a fault, and somebody who typed `frame_rate_limit=5` into a file
// was not asking for that. The ceiling is above any panel sold.
inline constexpr int kFrameRateLimitMin =  24;
inline constexpr int kFrameRateLimitMax = 480;

// `frame_clock`: which clock the frame loop paces on, for the one machine in a
// hundred that is worse off with R80's answer than without it.
//
// On Windows 11 this changes nothing -- the compositor clock is there and is used
// either way. It is a Windows 10 setting, and what it decides is R80:
//
//   Auto    the compositor clock where Windows has one, and the display's vertical
//           blank where it does not. On Windows 10 the frame rate follows the panel,
//           so a 165 Hz screen costs 2.75 times what it did, and `frame_rate_limit`
//           is the answer to that in the ordinary way.
//   Timer   Windows 10 back on the flat 60 fps stopwatch every build before 1.4.1
//           used, with the phase that dropped one refresh in R80's report.
//
// The reason a setting exists at all rather than just the fix: R80 removes a flicker
// this process cannot see -- the refresh it goes missing from is one DWM or the
// driver dropped -- and **no lab has shown that committing on the blank stops it**.
// The evidence for the phase is strong and the evidence for the cure is not yet in.
// Somebody whose machine is worse off needs an answer that is not "install 1.4.0".
enum class FrameClockPref {
    Auto,
    Timer,
};

// `auto` and `timer`, with the words a person is likely to reach for first. An
// unrecognised value leaves the default alone and is reported, as ParseBool does:
// `auto` is the conservative answer, and silently landing on the stopwatch would be
// the flicker coming back on a machine that never asked for it.
inline FrameClockPref ParseFrameClock(const std::string &v, FrameClockPref fallback,
                                      bool *understood = nullptr) {
    std::string s;
    for (char c : v) s.push_back((char)std::tolower((unsigned char)c));
    if (understood) *understood = true;
    if (s == "auto" || s == "display" || s == "vblank") return FrameClockPref::Auto;
    if (s == "timer" || s == "60" || s == "legacy")     return FrameClockPref::Timer;
    if (understood) *understood = false;
    return fallback;
}

// `render_scale`: the fraction of the screen the scene is drawn at. 1 is the screen
// itself and is what ships; below it every full-screen target in the GPU path is
// built smaller and the draw that puts the layer into the compositor's surface
// scales it back up (overlay/src/spine_layer.h, `renderScale`).
//
// The only lever this renderer has that is about the *cost of a frame*:
// `frame_rate_limit` draws the same frame less often, `character_antialias=off` gives
// back one pass. Measured 2026-09-15 on the one lab guest with no GPU partition,
// against itself, minutes apart: 0.75 drew 1.70x the frames of 1, 0.5 drew 3.56x
// (docs/gpu-path.md). Those are ratios on a CPU rasteriser, not anybody's frame
// rate, and they are why the values the settings app offers are these two.
//
// The floor is a quarter: below it a 1080p scene is narrower than 480 px, past the
// point where anything about the picture is being offered. Above 1 is refused rather
// than clamped -- that direction is whole-scene supersampling, which the owner has
// declined (2026-09-12), and a value that silently became 1 would look like the
// setting not working.
inline constexpr float kRenderScaleMin = 0.25f;
inline constexpr float kRenderScaleMax = 1.0f;

// What the settings app's four-way 渲染质量 control writes (owner's call, 2026-09-16:
// "质量 / 均衡 / 性能 / 自定义" rather than a list of fractions, which read as a puzzle).
// 质量 is 1, the screen. 性能 is 0.75, the value the lab measured at 1.70x. 均衡 is
// "slightly lower" -- 0.9 draws 81% of the pixels and, at 1080p and 1440p, lands on
// even target sizes without rounding. 自定义 exposes a slider from 50% to 100%; the
// file's own band stays kRenderScaleMin..Max, wider than the slider on purpose, so a
// value typed below the slider's floor is still honoured rather than snapped.
inline constexpr float kRenderScaleBalanced    = 0.90f;
inline constexpr float kRenderScalePerformance = 0.75f;
inline constexpr float kRenderScaleCustomMin   = 0.50f;

// The config file's spelling of a scale: `1`, `0.9`, `0.75`, `0.62` -- what the
// paragraph in the file shows and what a person would type. Two decimals, trailing
// zeros dropped, 1 written as `1`.
inline std::string RenderScaleText(float s) {
    if (s >= 1.0f) return "1";
    char b[16];
    std::snprintf(b, sizeof b, "%.2f", (double)s);
    std::string t = b;
    while (t.size() > 1 && t.back() == '0') t.pop_back();
    if (!t.empty() && t.back() == '.') t.pop_back();
    return t;
}

struct Settings {
    // Draw the clock in front of the seated character instead of behind her.
    //
    // The clock lives *inside* the room: it is composited at the character's own
    // depth, with her silhouette subtracted from its alpha, so she stands in front
    // of the digits the way she would stand in front of anything else in the room.
    // That is the effect, and in three of the nine scenes it costs some of the time.
    // Turning this on skips the subtraction and nothing else -- same clock, same
    // position, same light -- so the time is always whole.
    //
    // Off by default: the occlusion is the composition working, the text stays
    // legible through it, and whether that trade is worth it is the owner's call
    // rather than this file's.
    //
    // This key used to be `disable_char_layer`, which switched off the entire
    // foreground layer. Nobody wanted a classroom with nobody in it; what people
    // wanted was to read the clock. The old key also had a bug that made it worse
    // than useless -- see the test card note in overlay/src/dcomp.h.
    bool  clockOverCharacter = false;
    // Show a 24-hour clock regardless of the system's format.
    //
    // **On by default, and that is a deliberate break from "follow Windows".** The
    // scene is the thing people saw in the video and asked for, and in it the clock
    // is 24-hour; a `PM` hanging off the end of it reads badly at that size and in
    // that typeface. Following the system format is the technically correct default
    // and the wrong one for what this is. Owner's call, 2026-09-07.
    //
    // Set it to false to follow Windows' own time format and language. See
    // localeclock.h.
    bool  force24Hour = true;
    // Show the weekday in the date line.
    //
    // On, Chinese, Japanese, Korean and English get a date picture localeclock.h writes
    // itself, weekday included. Off is the person's long date from Windows for every
    // language, weekday or not -- the path every build before this one took. Languages
    // outside the four get that path either way.
    //
    // Off by default: a new setting does not change an installed machine's look. The
    // owner's call, 2026-09-18, after a field report from a Japanese region, whose
    // Windows long date has no weekday. R86.
    bool  showWeekday = false;
    // Added to the clock's position, as a fraction of the screen's width and height.
    // Positive x is right and positive y is down, the same sign convention the
    // character offsets use. Resolution-independent, so both survive a monitor change.
    //
    // x moves it off the centre the composition put it on, and that centre is not an
    // accident: the room is drawn behind the digits and the character stands in front
    // of them. It is here because the middle is the wrong place on some screens and
    // not on others -- an ultrawide, or a machine whose credential column lands where
    // the time does -- and that is a judgement about a picture this file cannot make.
    float clockOffsetX = 0.0f;
    float clockOffsetY = 0.0f;
    // Opt in to work that has never run on hardware this project owns: Windows
    // Hello coexistence and Surface-shaped screens. Off by default because the
    // honest state of both is "unmeasured", and the people who turn it on are the
    // ones who have volunteered to find out.
    bool  experimental = false;
    // Pick day scenes between 06:00 and 18:00 and night scenes outside it, instead
    // of choosing from everything active. This is the reference wallpaper's own
    // rule: day between 06:00 and 18:00, night outside it.
    //
    // On by default, which the other four settings are not. Every scene ships active,
    // and without this a machine unlocked at three in the morning has a four-in-nine
    // chance of a noon classroom over open water. The conservative default for the
    // others is off; here it is on.
    bool  followTimeOfDay = true;
    // Set NoLockScreen=1, so a lock goes straight to the credential screen.
    //
    // The seamless handover depends on it: without it Windows draws its own lock
    // screen, with its own clock, over our wallpaper first, and the person sees that
    // before they see any of this. It is a machine-wide policy under
    // HKLM\SOFTWARE\Policies\Microsoft\Windows\Personalization, so it is written
    // here rather than only by the installer -- turning it off in the config should
    // put the machine back without needing to uninstall.
    bool  noLockScreen = true;
    // Windows blurs the lock-screen picture behind the credential screen, and since
    // that picture is now the scene's own room (sceneconfig::SetLockScreenImage) the
    // blur is a real choice rather than an accident: it is the difference between the
    // room the overlay hands over and the room Windows takes on.
    //
    // **On by default, which is Windows' own behaviour.** Turning it off is a
    // machine-wide policy write, and the crisper handover is not worth making that
    // decision on somebody's behalf. Owner's call, 2026-09-07.
    bool  logonBlur = true;
    // Let Windows sign the user back in by itself after a restart.
    //
    // Automatic Restart Sign-On signs the last interactive user in as soon as the
    // machine comes back up -- to finish setting up an update -- and then locks it.
    // The credential screen a person then walks up to is an **unlock**, and R41
    // established, by counting three weeks of one machine's Winlogon channel, that
    // Windows writes its `AuthenticateUser` events for a new interactive logon and
    // for nothing else. So the opening cannot play there: not late, not lost -- the
    // trigger does not exist on that path, and there is no replacement with any
    // runway behind it (an unlock is over in 4-36 ms).
    //
    // That is the whole of "重启后第一次登录没有动画", reported three times now, and
    // it is the one sign-in people most want the opening on. Turning ARSO off makes
    // that sign-in a real logon again, with a profile to load and a shell to start
    // -- a wait the opening exists to cover.
    //
    // **Off by default, which is not Windows' behaviour**, and the second setting
    // here that is (see noLockScreen). The cost is stated where somebody deciding
    // can read it: Windows can no longer finish an update's setup on its own after
    // a restart, so the first sign-in afterwards does that work instead. Turning it
    // back on restores the machine and gives up the opening on that path.
    bool  restartAutoSignIn = false;
    // Draw the drifting particles across the whole screen, and keep the whole screen.
    //
    // This is the shape of a trade that cannot be avoided, so it is offered as a
    // choice rather than decided here. Measured 2026-09-07: on the Winlogon desktop
    // there is no window arrangement that draws a pixel *and* lets a click through it.
    // A DirectComposition window swallows clicks over its whole rectangle whatever its
    // alpha; a layered window with per-pixel alpha does the same, measured against a
    // control in the same session; a window region passes clicks and removes the
    // drawing with them. Drawing and input are one thing here.
    //
    // So the screen has to be divided, and the only question is where:
    //
    //   on  (default)  The scene keeps the whole screen and the particles drift across
    //                  all of it. Windows' credential box and corner buttons are
    //                  reachable through cut-outs, but a menu that opens from one of
    //                  those buttons lands back on the scene's side and takes no
    //                  clicks -- so it has to be driven from the keyboard.
    //   off            The particles are switched off and the right half of the screen
    //                  is handed to Windows outright. Everything over there works,
    //                  menus included. **The character stays** -- she is left of centre
    //                  and loses nothing, unless `character_offset_x` has moved her
    //                  across the middle, which is the one way to make that false:
    //                  the region takes the drawing with the input, so whatever of
    //                  her is right of centre is not drawn at all.
    //
    // Owner's call, 2026-09-07. Naming it after the effect rather than after the
    // region is deliberate: what somebody gives up is the full-screen effect, and that
    // is the sentence they should be reading when they decide.
    bool  fullscreenFx = true;
    // Whether the credential screen is drawn at all, or handed to Windows whole.
    //
    // The master over `fullscreenFx`: off is the person asking for a stock Windows
    // password screen. The room and the wake reaction still play as the lock screen
    // gives way, but once the foreground would begin (fx::Phase::Entering onward) the
    // whole monitor goes to Windows -- the character does not arrive, no particles are
    // drawn, and every pixel takes its clicks. That is a step past `fullscreenFx` off,
    // which keeps the character on the left and hands back only the right half.
    // overlay/src/overlay.cpp:ApplyInputRegion is where it happens; the config app
    // greys `fullscreenFx` while this is off, because there is then nothing for it to
    // decide.
    //
    // On by default, which is every build before this one: a new setting does not
    // change an installed machine's look.
    bool  credentialScene = true;
    // Pin the credential screen's background, so Windows never has to bake it again.
    //
    // R63 measured, 2026-09-16, on a Home lab machine (26200.9445) with nothing of ours
    // running: `PersonalizationCSP\LockScreenImagePath` is the input to a bake that
    // starts *with* the LogonUI composition, and a screen whose content differs from
    // what is stored opens with the password box on an empty background -- black on
    // Home. Three arms, one instrument, one machine:
    //
    //   nothing changed          no dark phase; picture and UI arrive in the same fade
    //   only the bytes changed   ~0.3 s of password box on black (the value was pinned)
    //   the value moved          ~0.4 s
    //
    // So the cost is not the registry write. It is that **something had to be baked at
    // all**, and rotating the picture by rewriting the file behind a pinned path -- the
    // obvious way to keep rotation and lose the black -- buys exactly the same screen.
    //
    // On, nothing moves. Two things have to stop, not one:
    //
    //   * `Requeue` stops rotating, so the value keeps naming the picture Windows has
    //     already baked and `SetLockScreenImage`'s read-before-write turns every later
    //     pass into a registry read.
    //   * `ActiveNow` stops consulting the clock. Gating only the rotation left a hole
    //     that defeated the setting on the default configuration: `followTimeOfDay` is
    //     **on** by default and invalidates the queue twice a day, and an invalidated
    //     queue moves and writes through the `!eligible` path, which no rotation gate
    //     touches. One write is one bake is one credential screen -- twice a day, on the
    //     machines that turned this on because their background was black.
    //
    // The background is then correct on every trigger, including a fast-startup resume --
    // which this project cannot test, because the lab's firmware offers no hibernation
    // (see R63).
    //
    // **The scene stops rotating with it, and that is the point rather than a side
    // effect.** full-scene.md's promise is that what the room dissolves to is the same
    // room; a queue rotating under a pinned picture would dissolve room Y into Windows'
    // blur of room X. Pinning both keeps the performance honest, and the settings app
    // states the cost: no rotation and no time-of-day switching while this is on.
    //
    // A scene switched off or fallen out of season still moves the queue, and pays one
    // screen for it. That is a cost somebody chose by editing their own settings, and
    // drawing a scene they have just disabled is worse.
    //
    // Off by default: an escape hatch for machines whose credential background comes up
    // black or a flat colour, not a change to anybody else's machine.
    bool  lockBackground = false;
    // Patting her on the head while she is in the foreground: hold the left button
    // on her head and move the pointer sideways. See render/src/headpat.h.
    //
    // On by default because it costs nothing when nobody does it -- the hit test is
    // one rectangle against one point, on the frames she is on screen at all -- and
    // because a character standing in front of you who does not react to being
    // touched is the sort of thing people find and then assume is broken.
    //
    // A switch rather than a constant because it is the first thing in this project
    // that *consumes* a click on the logon screen. Nothing of Windows' is underneath
    // her (the credential hole is clamped away from her, and the press has to land
    // inside the head box), but "the logon screen ate my click" is a report this
    // project has had before and it is worth being able to answer it with one line
    // in a text file rather than with a build.
    bool  headpat = true;
    // Whether the fade over the account corner is disabled.
    //
    // On a machine with more than one account, Windows draws a column of account rows
    // in the bottom-left corner. This window covers them, and a click reaches Windows
    // only where the window region has been cut (R29), so the rows are reachable only
    // if that corner is handed over. R58 hands it over for the whole credential screen
    // and fades our own content out across it, which is what makes the handover
    // invisible.
    //
    // **The overlay decides, from the account count, at every lock** (2026-09-12,
    // overlay/src/accounts.h): several accounts, the corner is handed over and faded;
    // one, it is kept and the character is whole. True here keeps it whatever the count
    // says. See nativeui::AllowedZones.
    //
    // This replaced `account_switch` the same day, at the owner's call, and the old key
    // is retired rather than migrated: a file that still says `account_switch=false` is
    // accepted and ignored (see ParseSettings), so it does not carry over to this one.
    //
    // Default false, and deliberately: true makes the account rows on a multi-account
    // machine take no clicks, which is R54 exactly -- a real defect that was reported
    // from a real machine. The escape hatch in the bottom-right still reaches
    // everything either way.
    bool  disableAccountFade = false;
    // Whether the 收起 button is drawn, bottom-right of the credential screen.
    //
    // The escape hatch (R58): one press takes the overlay off the screen for the rest
    // of the current logon screen, and the next lock brings it back. From 1.3.0-beta1
    // build 3 it was drawn on every credential screen with no key at all, on the
    // argument that a control whose job is to be reachable from the logon screen
    // should not need a settings app visited first.
    //
    // Default false, the owner's call (2026-09-12): on nearly every screen there is
    // nothing to dismiss, and there it is one more object stacked above Windows' own
    // three. Turning this on is how a machine with a sign-in surface the handover does
    // not cover (R66: picture password, smartcard, a security key) gets the one-press
    // way out back. Ctrl+Alt+F11 is on every screen regardless of this.
    bool  dismissButton = false;
    // Withhold the keystroke that wakes the room, so it does not also land in the
    // password box hidden behind the scene. R75, overlay/src/keyhook.h.
    //
    // While the room is on screen the password box is focused but invisible, so the key
    // that wakes the scene reaches a box nobody can see. With this on, a low-level
    // keyboard hook takes **that one key** for the wake and does not pass it to the box.
    // Every key after it is the person's password, submit key included, and reaches the
    // box at once -- while the room is still leaving, rather than when the entrance
    // ends. Withholding for the whole ~2.3 s entrance was the first version of this and
    // was wrong in both directions: it destroyed the password of anybody who typed
    // during the animation, and of anybody who woke the room with the mouse.
    //
    // A key pressed at a dark panel lights the panel and is neither: with this on it is
    // withheld too -- it would otherwise be a character in a box behind a panel that is
    // off -- but it is not the one key and it is not a wake; the room is idle when the
    // panel comes on and the next press is the wake. (That it is not a wake holds with
    // this off as well: DisplayCameBack discards its raw copy. The owner's rule,
    // 2026-09-16, reversing R53's "the press that woke the panel is kept".)
    //
    // On by default, the owner's call (2026-09-16) and the third deliberate exception
    // to "a new setting does not change an installed machine's look" (after
    // dismiss_button): a machine upgrading gains the withholding without visiting the
    // settings app. Off restores the old behaviour, where the first keys land in the
    // box. Only bare printing, editing and navigation keys are taken; system chords
    // (Ctrl/Alt/Win, the Ctrl+Alt+F11 escape, Ctrl+Alt+Del), bare modifiers, the
    // function keys, Escape and Tab are always left to Windows. See keyhook::IsWakeKey.
    bool  swallowWakeKey = true;
    // Hold the screen on while the logon screen is up, instead of letting it blank.
    //
    // A locked console blanks on `VIDEOCONLOCK` -- "console lock display off timeout",
    // 60 s on a laptop by default -- and that timeout is not the battery plan's ordinary
    // idle one: turning display sleep off does not reach it. The request people made is
    // to be able to leave the room on screen and look at it.
    //
    // **Measured before it was built, on the lab machine, 2026-09-15.** Three arms, each a
    // lock plus 150 s of silence, with a probe registering GUID_CONSOLE_DISPLAY_STATE:
    // no request at all went dark after 50 s; `PowerRequestDisplayRequired` held by
    // SYSTEM on `WinSta0\Winlogon` -- which is where the overlay runs -- did not. The
    // control arm is what makes the other two mean anything; see
    // `lab/Test-LockedDisplayRequest.ps1` and `results/locked-display-request/`.
    //
    // Off by default: a new setting does not change what an installed machine does, and
    // what this one changes is a panel staying lit in a room somebody has walked out of.
    bool  keepDisplayOn = false;
    // ...and keep holding it when the machine is running on battery.
    //
    // Separate from the switch above because the cost is not the same question. Holding
    // the display on is the scene rendering continuously as well -- R21 is the measurement
    // of what that costs on a laptop -- and a machine on mains power is the case the
    // request was made for.
    //
    // **Unverified on battery.** Every arm of the measurement above ran on a Hyper-V
    // guest, which reports AC and has no battery at all, so whether a display request
    // survives the DC power policy is not something this project has measured. Real
    // hardware is the only way to answer it.
    //
    // Off by default, which is the conservative reading of an unmeasured case.
    bool  keepDisplayOnBattery = false;
    // Which display the scene is drawn on.
    //
    //   primary  (default)  The display Windows calls the primary one, which is where
    //                       LogonUI draws the password box.
    //   cursor              Whichever display the pointer is on when the screen
    //                       appears. Chosen once, not followed.
    //   2, 3, ...           A 1-based index into the displays as Windows enumerates
    //                       them, which is not necessarily left-to-right.
    //   \.\DISPLAY2       The device name, for when the index moves around.
    //
    // The scene occupies **one** display and the others are left to Windows, which
    // draws the lock-screen picture on them. That is the fix for the two-monitor bug
    // (overlay/src/stage.h): the composition used to be sized to every display at
    // once, so the room spanned the bezel, the clock was cut in half by it, and the
    // character landed on top of the credential box.
    //
    // Changing this away from `primary` moves the room and leaves the password box
    // where Windows put it -- on the primary -- so the two end up on different
    // screens. That is a legitimate thing to want (the display you look at is not
    // always the one Windows calls first) and it is not the default, because most
    // people want the room where they are about to type.
    std::string logonMonitor = "primary";
    // How hard the foreground character's edges are smoothed. See CharacterAA: the
    // default is `auto`, which is the measured behaviour everywhere except a 4K
    // screen, where it is off.
    CharacterAA characterAA = CharacterAA::Auto;
    // Moved from where the framing puts her, as a fraction of the screen's width and
    // height. Positive x is right, positive y is down -- the same sign convention as
    // the clock offsets, which are the only other things in this file that move
    // anything.
    //
    // A translation and nothing else. The solve that frames her decides how large she
    // is (render/src/scene.h, frameCharacter), and these move the result, so nudging
    // her out from behind the credential column does not also change her size.
    float characterOffsetX = 0.0f;
    float characterOffsetY = 0.0f;
    // Voice interaction: she speaks in the idle room, reacts to being woken, and
    // answers a tap while she is standing in the foreground. The lines and the
    // scene-to-voice mapping are in render/src/voicelines.h.
    //
    // **Off by default, and it is the only thing this project does that makes a
    // noise.** A logon screen is shared with whatever room the machine is in, at
    // whatever hour somebody walks up to it, and a decoration that talks is not one
    // a person should have to discover in order to switch it off. Owner's call.
    bool voice = false;
    // 0..100. There is one bus and it does not need naming: nothing else here makes
    // a sound.
    int  voiceVolume = 50;
    // Which speaker she comes out of: an MMDevice endpoint id, or empty for `auto`.
    //
    // Empty is the default and means "follow the machine", but *not* the way 1.2.1
    // meant it. The overlay runs as SYSTEM, and SYSTEM's default output device is not
    // the one the person in the chair chose -- on the machine R61 was measured on it
    // was a virtual Steam device, and at the boot screen it was a monitor, because the
    // headset had not finished enumerating when the endpoint was opened. So `auto` now
    // resolves through the signed-in person's own default and a remembered copy of it;
    // overlay/src/audiodev.h has the order and the measurements.
    //
    // A value here is an explicit choice and is honoured even when that device is
    // unplugged: she goes quiet and the subtitles carry on, rather than the sound
    // moving to a speaker nobody asked for.
    std::string voiceDevice;
    // Whether `voiceDevice` is a preference rather than a pin: used while it is
    // connected, and resolved as `auto` while it is not. Off by default, so every file
    // written before this existed keeps the pin described above. The installer's 声音
    // page writes it on -- somebody choosing a speaker there is choosing the one they
    // use, not asking for silence while it is unplugged. See audiodev::Resolve.
    bool voiceDeviceFallback = false;
    // Draw what she is saying, under her. See render/src/subtitle.h.
    //
    // The master switch, and then the two halves of the screen it applies to. The room
    // talks to whoever walks past a locked machine; the foreground character only
    // answers something the person did. Reported by users of 1.2 as two different
    // things to want, and they are -- see `voice::CueIsRoom`.
    //
    // Both halves default to on, so a file that has never heard of them behaves as it
    // always did.
    bool voiceSubtitle = true;
    bool voiceSubtitleScene = true;        // the room: entry, idle, the wake's yelp
    bool voiceSubtitleCharacter = true;    // hers: the greeting, and a tap on her
    // What that panel is painted with, and how big its text is.
    //
    // One struct rather than six loose fields, because all six travel together: they
    // are read here, carried through voicerun::Options, and handed to DrawSubtitle as
    // a unit. Its defaults are the values that were hardcoded before it existed, so a
    // config file that says nothing about the subtitle draws the panel that shipped.
    subtitle::Style voiceSubtitleStyle;
    // Which language that panel is in. Chinese by default, which is what every install
    // showed before this existed; the voice is Japanese either way. See
    // subtitle::Language, and render/src/voicetext.h for where the Japanese comes from.
    subtitle::Language voiceSubtitleLanguage = subtitle::Language::Chinese;
    // Seconds between idle lines. See kVoiceIdleIntervalDefault above for why it is
    // twice the reference's, and for why it is counted in stepped seconds.
    int  voiceIdleInterval = kVoiceIdleIntervalDefault;
    // Which voice pack she speaks from: `factory`, `custom`, or the id of another one
    // that shipped. A name, and there is no path in this feature either -- see
    // kVoicePackFactory, which also has why this does not change the subtitles.
    std::string voicePack = kVoicePackFactory;
    // Background music, looped under the room for as long as the screen is up.
    //
    // **Off by default, and the argument is the voice's**: a logon screen is shared
    // with whatever room the machine is in, and this one does not stop after a line.
    // It plays out of the speaker `voiceDevice` names -- one output device for
    // everything this software plays, because "which speaker does this machine use" is
    // one question -- and it stops whenever the room is not in front of anybody, which
    // includes the display being off and Windows' own lock screen being up. See
    // overlay/src/bgm.h.
    bool bgm = false;
    // 0..100. Its own dial rather than a share of the voice's: they are two levels a
    // person balances against each other and their room.
    int  bgmVolume = kBgmVolumeDefault;
    // Which track: `factory`, `custom`, or the id of another one that shipped. See
    // kBgmTrackFactory -- a name, and there is no path anywhere in this feature.
    std::string bgmTrack = kBgmTrackFactory;
    // 0..100. How loud the music is while a voice line is playing, as a percentage of
    // `bgmVolume` -- not of the voice's. See kBgmDuckDefault: the two levels are
    // separate settings because they are two separate decisions.
    int  bgmDuck = kBgmDuckDefault;
    // Frames per second the scene may be drawn at; 0 is no ceiling. See
    // kFrameRateLimitMin above for what the value means, and R56 for why it is here.
    //
    // **0 by default, which is the behaviour that shipped.** Lowering it is somebody
    // saying their machine cannot afford the refresh rate it has, and that is a
    // judgement about their hardware -- this project owns one GPU and cannot make it
    // on their behalf.
    int  frameRateLimit = 0;
    // Fraction of the screen the scene is drawn at; 1 is the screen. See
    // kRenderScaleMin above for the band and where the two offered values come from.
    //
    // **1 by default, which is bit-identical to every build before it existed**: the
    // GPU path takes an early return at 1 rather than arithmetic that rounds back to
    // the screen's size. Lowering it is somebody saying their machine cannot afford
    // the pixels it has, the same judgement `frameRateLimit` leaves to them.
    float renderScale = 1.0f;
    // Which clock the frame loop paces on. See FrameClockPref.
    //
    // **Auto by default, which is what R80 shipped.** `Timer` exists because R80's
    // own evidence stops short of the machine it was reported from: the flicker it
    // removes is a refresh that DWM or the driver dropped, which nothing here can
    // see, and no lab has shown that committing on the blank stops it. If pacing on
    // the display costs a machine more than the flicker did, this is how that machine
    // gets the old loop back without going back a version.
    FrameClockPref frameClock = FrameClockPref::Auto;
};

// Case-insensitive, so `False` and `FALSE` behave. Anything that is not a
// recognised false is true only if it is a recognised true -- an unreadable value
// leaves the default alone rather than silently meaning "on", because every one of
// these defaults is the conservative answer.
inline bool ParseBool(const std::string &v, bool fallback, bool *understood = nullptr) {
    std::string s;
    for (char c : v) s.push_back((char)std::tolower((unsigned char)c));
    if (understood) *understood = true;
    if (s == "true" || s == "1" || s == "yes" || s == "on") return true;
    if (s == "false" || s == "0" || s == "no" || s == "off") return false;
    if (understood) *understood = false;
    return fallback;
}

// One of the three words, or the two supersample factors spelled as numbers, since
// `--fg-ss 1` and `--fg-ss 2` are what the command line calls the same two states.
// An unrecognised word leaves the default alone and is reported, exactly as ParseBool
// does -- `auto` is the conservative answer here and silently landing on `on` at 4K
// would be the setting appearing not to work.
inline CharacterAA ParseCharacterAA(const std::string &v, CharacterAA fallback,
                                    bool *understood = nullptr) {
    std::string s;
    for (char c : v) s.push_back((char)std::tolower((unsigned char)c));
    if (understood) *understood = true;
    if (s == "auto") return CharacterAA::Auto;
    if (s == "on"  || s == "true"  || s == "yes" || s == "2") return CharacterAA::On;
    if (s == "off" || s == "false" || s == "no"  || s == "1" || s == "0")
        return CharacterAA::Off;
    if (understood) *understood = false;
    return fallback;
}

// A track name, lowercased, or the fallback when the value is not one.
//
// What it accepts is a *shape*, not a list: this header is compiled into
// render_still.exe and regression.exe, neither of which has an install directory to
// look in, so whether a named track exists is not a question that can be asked here.
// `bgm::Run::OpenTrack` is where a name with no file behind it falls back to the track
// that shipped, with a line in the log -- the same division `voice_device` and
// `voice_subtitle_font` already follow.
//
// What it does enforce is that the value cannot be a path. A path typed in here is the
// mistake somebody makes after reading the key name and not the paragraph above it,
// and the whole of this feature rests on no path ever being recorded -- so it is
// refused and reported rather than half-understood.
inline std::string ParseBgmTrack(const std::string &v, const std::string &fallback,
                                 bool *understood = nullptr) {
    std::string s;
    for (char c : v) s.push_back((char)std::tolower((unsigned char)c));
    if (understood) *understood = true;
    // The words the settings app never writes but a person might.
    if (s == "vendor" || s == "default") return kBgmTrackFactory;
    if (s == "own" || s == "user") return kBgmTrackCustom;
    if (!s.empty() && s.size() <= kBgmTrackMaxLen) {
        bool clean = true;
        for (char c : s)
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == '-' || c == '_' || c == '.'))
                clean = false;
        // A dot is allowed inside a name and refused as one: `.` and `..` are
        // directories, and this value is pasted into a file name.
        if (clean && s != "." && s != "..") return s;
    }
    if (understood) *understood = false;
    return fallback;
}

// A voice-pack name, lowercased, or the fallback when the value is not one.
//
// `ParseBgmTrack`'s rules applied to the other named-pack setting, and for its reasons:
// what this enforces is a *shape*, because whether `assets\voice-ko.pak` exists is a
// question about an install and this header is compiled into regression.exe, which has
// no install directory to ask. `voicerun::Run::Begin` is where a name with no file
// behind it falls back to the pack that shipped, with a line in the log.
//
// What it does enforce is that the value cannot be a path, which is the whole of what
// keeps a config file every account on the machine can write from naming a file
// somewhere else on it.
//
// A second function rather than a shared one: the two settings accept the same shape
// today and are free to stop doing so, and a helper between them would make a change to
// one a silent change to both.
inline std::string ParseVoicePack(const std::string &v, const std::string &fallback,
                                  bool *understood = nullptr) {
    std::string s;
    for (char c : v) s.push_back((char)std::tolower((unsigned char)c));
    if (understood) *understood = true;
    // Empty is the pack that shipped rather than an unreadable value: it is what
    // `voice_pack=` with nothing after it means, and the conservative answer is the one
    // file that is always there. The other three are words the settings app never
    // writes and a person might.
    if (s.empty() || s == "vendor" || s == "default") return kVoicePackFactory;
    if (s == "own" || s == "user") return kVoicePackCustom;
    if (s.size() <= kVoicePackMaxLen) {
        bool clean = true;
        for (char c : s)
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == '-' || c == '_' || c == '.'))
                clean = false;
        // A dot is allowed inside a name and refused as one, exactly as it is for a
        // track: `.` and `..` are directories, and this value is pasted into a file name.
        if (clean && s != "." && s != "..") return s;
    }
    if (understood) *understood = false;
    return fallback;
}

// A fraction of the screen, clamped to +/- `limit`.
//
// strtof rather than atof, because atof cannot report that it read nothing: a
// `clock_offset_y=up` would silently become 0 and look exactly like it had worked.
//
// The clamp is not politeness. Every one of these moves something by a fraction of
// the screen, and `50` typed for `0.50` moves it off the screen -- which looks
// exactly like the overlay having failed to draw, and is the failure this project can
// least afford somebody diagnosing from a photograph.
//
// NaN is rejected rather than clamped, and it has to be checked for by name: strtof
// accepts the word "nan", and every comparison the clamp makes against a NaN is false,
// so it would pass straight through and poison a camera solve downstream.
inline float ParseFrac(const std::string &v, float limit, float fallback,
                       bool *understood = nullptr) {
    const char *b = v.c_str();
    char *end = nullptr;
    const float f = std::strtof(b, &end);
    if (end == b || *end != '\0' || f != f) {
        if (understood) *understood = false;
        return fallback;
    }
    if (understood) *understood = true;
    return f < -limit ? -limit : (f > limit ? limit : f);
}

// `#RRGGBBAA`, and the three shorter spellings of the same idea.
//
// Accepted: `#RGB`, `#RGBA`, `#RRGGBB`, `#RRGGBBAA`, upper or lower case, with the
// `#` optional. **Alpha is the last pair and it is optional; leaving it off means
// opaque.** That is CSS's rule, and somebody editing this file in Notepad is far
// more likely to have met CSS than to have met any convention this project could
// invent. The short forms double each nibble, also as CSS does, so `#08F` and
// `#0088FF` are the same colour.
//
// Anything else leaves the fallback alone and is reported, which is the rule every
// other parser here follows: a value nobody can read must not silently become a
// colour, because the two failures that would produce -- an invisible subtitle and a
// black one -- both look like the feature being broken rather than like a typo.
inline subtitle::Rgba ParseColor(const std::string &v, subtitle::Rgba fallback,
                                 bool *understood = nullptr) {
    std::string h;
    for (char c : v) {
        if (c == '#' && h.empty()) continue;
        h.push_back((char)std::tolower((unsigned char)c));
    }
    const size_t n = h.size();
    if (n != 3 && n != 4 && n != 6 && n != 8) {
        if (understood) *understood = false;
        return fallback;
    }
    int nib[8] = { 0 };
    for (size_t i = 0; i < n; i++) {
        const char c = h[i];
        if (c >= '0' && c <= '9')      nib[i] = c - '0';
        else if (c >= 'a' && c <= 'f') nib[i] = 10 + (c - 'a');
        else {
            if (understood) *understood = false;
            return fallback;
        }
    }
    int comp[4] = { 0, 0, 0, 255 };
    if (n <= 4) {
        for (size_t i = 0; i < n; i++) comp[i] = nib[i] * 17;   // 0xF -> 0xFF
    } else {
        for (size_t i = 0; i < n / 2; i++) comp[i] = nib[i * 2] * 16 + nib[i * 2 + 1];
    }
    if (understood) *understood = true;
    subtitle::Rgba out;
    out.r = (float)comp[0] / 255.0f;
    out.g = (float)comp[1] / 255.0f;
    out.b = (float)comp[2] / 255.0f;
    out.a = (float)comp[3] / 255.0f;
    return out;
}

// A multiplier clamped to [lo, hi].
//
// ParseFrac's clamp is symmetric about zero, which is right for an offset and wrong
// for a scale: the useful range here is a band around 1.0 and neither end of it is
// the negative of the other. See subtitle::kScaleMin and kScaleMax for where the two
// ends come from -- the ceiling is measured off the nine character boxes and the
// floor is a legibility judgement.
inline float ParseScale(const std::string &v, float lo, float hi, float fallback,
                        bool *understood = nullptr) {
    const char *b = v.c_str();
    char *end = nullptr;
    const float f = std::strtof(b, &end);
    if (end == b || *end != '\0' || f != f) {
        if (understood) *understood = false;
        return fallback;
    }
    if (understood) *understood = true;
    return f < lo ? lo : (f > hi ? hi : f);
}

// `zh` or `ja`, and the other spellings somebody editing by hand will reach for.
//
// ASCII is lowercased, so `ZH` and `ja-JP` behave. The languages' own names are read
// too -- 中文 and 日文 are what the settings app shows, and a person who read them there
// will type them here. Empty is the default, as it is for `voice_device`. Anything
// else leaves the fallback alone and is reported, like every parser in this file: a
// typo that quietly meant Chinese would look like the setting not working.
//
// The Han spellings are written as escapes so this header means the same bytes to a
// compiler that is not reading it as UTF-8.
inline subtitle::Language ParseLanguage(const std::string &v, subtitle::Language fallback,
                                        bool *understood = nullptr) {
    std::string s;
    for (char c : v) s.push_back((char)std::tolower((unsigned char)c));
    if (understood) *understood = true;
    if (s.empty() || s == "zh" || s == "zh-cn" || s == "cn" || s == "chinese" ||
        s == "\xe4\xb8\xad\xe6\x96\x87")                                    // 中文
        return subtitle::Language::Chinese;
    if (s == "ja" || s == "ja-jp" || s == "jp" || s == "japanese" ||
        s == "\xe6\x97\xa5\xe6\x96\x87" ||                                  // 日文
        s == "\xe6\x97\xa5\xe8\xaf\xad" ||                                  // 日语
        s == "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e")                        // 日本語
        return subtitle::Language::Japanese;
    // `kr` is here beside `ko` on purpose. ko is the language code and what the
    // settings app writes; kr is the country, and it is what the asset dump, the voice
    // pack and half the internet call this -- somebody editing by hand will type it.
    if (s == "ko" || s == "ko-kr" || s == "kr" || s == "korean" ||
        s == "\xe9\x9f\xa9\xe6\x96\x87" ||                                  // 韩文
        s == "\xe9\x9f\xa9\xe8\xaf\xad" ||                                  // 韩语
        s == "\xed\x95\x9c\xea\xb5\xad\xec\x96\xb4")                        // 한국어
        return subtitle::Language::Korean;
    if (understood) *understood = false;
    return fallback;
}

// A whole number, clamped to [lo, hi].
//
// The same idea as ParseFrac's clamp and it exists for a smaller version of the same
// reason: `voice_idle_interval=0` is a line every frame and `1` is a line every
// second, and both of those are a machine somebody has to reinstall to quieten
// rather than a setting they got slightly wrong.
//
// strtol rather than atoi, so a value that is not a number at all leaves the default
// alone and is reported, instead of silently becoming 0 -- which for this particular
// setting is the loudest possible failure.
inline int ParseCount(const std::string &v, int lo, int hi, int fallback,
                      bool *understood = nullptr) {
    const char *b = v.c_str();
    char *end = nullptr;
    const long n = std::strtol(b, &end, 10);
    if (end == b || *end != '\0') {
        if (understood) *understood = false;
        return fallback;
    }
    if (understood) *understood = true;
    return n < lo ? lo : (n > hi ? hi : (int)n);
}

// 0, or a rate inside [kFrameRateLimitMin, kFrameRateLimitMax].
//
// Not `ParseCount(val, 0, kFrameRateLimitMax, ...)`, because that leaves 5 as 5. The
// two ends of this range do not mean the same kind of thing -- 0 is "no ceiling" and
// 24 is "the lowest ceiling worth having" -- so a value between them is rounded *up*
// to the floor rather than down to "off". That is the direction that keeps a picture
// on the screen when somebody mistypes.
inline int ParseFrameRateLimit(const std::string &v, int fallback,
                               bool *understood = nullptr) {
    const int n = ParseCount(v, 0, kFrameRateLimitMax, fallback, understood);
    if (n <= 0) return 0;
    return n < kFrameRateLimitMin ? kFrameRateLimitMin : n;
}

// A fraction in (0, 1]. Below the floor is raised to it, as `frame_rate_limit` is:
// somebody who wrote 0.1 wanted less, and a quarter is the least this will draw.
// Zero, negatives and anything above 1 are refused and named rather than clamped --
// 0 is not a size, and above 1 is the supersampling this project does not offer, so
// a value there landing quietly on 1 would be the setting appearing not to work.
inline float ParseRenderScale(const std::string &v, float fallback,
                              bool *understood = nullptr) {
    const char *b = v.c_str();
    char *end = nullptr;
    const float f = std::strtof(b, &end);
    if (end == b || *end != '\0' || f != f || f <= 0.0f || f > kRenderScaleMax) {
        if (understood) *understood = false;
        return fallback;
    }
    if (understood) *understood = true;
    return f < kRenderScaleMin ? kRenderScaleMin : f;
}

// Trims ASCII space and tab from both ends. Not locale-aware on purpose: these are
// scene names, and a scene name with a non-breaking space in it is a typo either way.
inline std::string trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

// Reads the `key=value` lines. Unknown keys are collected rather than dropped so the
// caller can name them in the log: a misspelled setting that silently does nothing
// is indistinguishable from a setting that does not work.
inline Settings ParseSettings(const std::string &text,
                              std::vector<std::string> *unknown = nullptr,
                              std::vector<std::string> *badValue = nullptr) {
    Settings s;
    std::string line;
    for (size_t i = 0; i <= text.size(); i++) {
        if (i != text.size() && text[i] != '\n') { line.push_back(text[i]); continue; }
        const std::string t = trim(line);
        line.clear();
        if (t.empty() || t[0] == '#') continue;
        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;          // a scene, not a setting

        std::string key = trim(t.substr(0, eq));
        const std::string val = trim(t.substr(eq + 1));
        for (char &c : key) c = (char)std::tolower((unsigned char)c);

        bool ok = true;
        if (key == "clock_over_character") s.clockOverCharacter = ParseBool(val, s.clockOverCharacter, &ok);
        else if (key == "force_24_hour")   s.force24Hour      = ParseBool(val, s.force24Hour, &ok);
        else if (key == "show_weekday")    s.showWeekday      = ParseBool(val, s.showWeekday, &ok);
        else if (key == "experimental")    s.experimental     = ParseBool(val, s.experimental, &ok);
        else if (key == "follow_time_of_day") s.followTimeOfDay = ParseBool(val, s.followTimeOfDay, &ok);
        else if (key == "no_lock_screen")  s.noLockScreen     = ParseBool(val, s.noLockScreen, &ok);
        else if (key == "logon_blur")      s.logonBlur        = ParseBool(val, s.logonBlur, &ok);
        else if (key == "restart_auto_sign_in")
            s.restartAutoSignIn = ParseBool(val, s.restartAutoSignIn, &ok);
        else if (key == "fullscreen_fx")   s.fullscreenFx     = ParseBool(val, s.fullscreenFx, &ok);
        else if (key == "credential_scene") s.credentialScene = ParseBool(val, s.credentialScene, &ok);
        else if (key == "lock_background") s.lockBackground   = ParseBool(val, s.lockBackground, &ok);
        else if (key == "headpat")         s.headpat          = ParseBool(val, s.headpat, &ok);
        else if (key == "disable_account_fade")
            s.disableAccountFade = ParseBool(val, s.disableAccountFade, &ok);
        else if (key == "dismiss_button")
            s.dismissButton = ParseBool(val, s.dismissButton, &ok);
        else if (key == "swallow_wake_key")
            s.swallowWakeKey = ParseBool(val, s.swallowWakeKey, &ok);
        else if (key == "keep_display_on")
            s.keepDisplayOn = ParseBool(val, s.keepDisplayOn, &ok);
        else if (key == "keep_display_on_battery")
            s.keepDisplayOnBattery = ParseBool(val, s.keepDisplayOnBattery, &ok);
        // Retired 2026-09-12 (R58) and deliberately not migrated: accepted so a file that
        // still carries it is not reported as holding an unknown setting, and otherwise
        // ignored. sceneconfig::Pick says in the log that it is there.
        else if (key == "account_switch")  continue;
        // Not validated here. Whether "2" or "\.\DISPLAY2" names a display that
        // exists is a question about the machine, not about the file, and it is
        // answered where the displays are enumerated -- which also has a log to say
        // so in. An empty value means the default rather than "no display".
        else if (key == "logon_monitor")   s.logonMonitor = val.empty() ? "primary" : val;
        else if (key == "clock_offset_x")
            s.clockOffsetX = ParseFrac(val, kClockOffsetLimit, s.clockOffsetX, &ok);
        else if (key == "clock_offset_y")
            s.clockOffsetY = ParseFrac(val, kClockOffsetLimit, s.clockOffsetY, &ok);
        // The foreground character: how hard her edges are smoothed, and where she
        // stands. Both are read here and applied in overlay/src/overlay.cpp; neither
        // reaches the still that render_still.exe bakes, because the still is the
        // room and she is not in it.
        else if (key == "character_antialias")
            s.characterAA = ParseCharacterAA(val, s.characterAA, &ok);
        else if (key == "character_offset_x")
            s.characterOffsetX = ParseFrac(val, kCharacterOffsetLimit, s.characterOffsetX, &ok);
        else if (key == "character_offset_y")
            s.characterOffsetY = ParseFrac(val, kCharacterOffsetLimit, s.characterOffsetY, &ok);
        // Voice interaction. `voice` gates every one of the others: a machine with
        // it off never opens an audio device, so the three below cost nothing there.
        else if (key == "voice")          s.voice         = ParseBool(val, s.voice, &ok);
        else if (key == "voice_subtitle") s.voiceSubtitle = ParseBool(val, s.voiceSubtitle, &ok);
        else if (key == "voice_subtitle_scene")
            s.voiceSubtitleScene = ParseBool(val, s.voiceSubtitleScene, &ok);
        else if (key == "voice_subtitle_character")
            s.voiceSubtitleCharacter = ParseBool(val, s.voiceSubtitleCharacter, &ok);
        // The panel's paint. Every one of these defaults to what shipped, so a file
        // with none of them in it is the panel as it was; see subtitle::Style.
        else if (key == "voice_subtitle_background")
            s.voiceSubtitleStyle.background = ParseColor(val, s.voiceSubtitleStyle.background, &ok);
        else if (key == "voice_subtitle_border")
            s.voiceSubtitleStyle.border = ParseColor(val, s.voiceSubtitleStyle.border, &ok);
        else if (key == "voice_subtitle_text")
            s.voiceSubtitleStyle.text = ParseColor(val, s.voiceSubtitleStyle.text, &ok);
        else if (key == "voice_subtitle_border_width")
            s.voiceSubtitleStyle.borderWidth =
                (float)ParseCount(val, 0, 4, (int)s.voiceSubtitleStyle.borderWidth, &ok);
        // Not validated here, and deliberately -- the same rule `voice_device`
        // follows. This file is compiled into render_still.exe and regression.exe,
        // and neither of those may ask DirectWrite what fonts a machine has; the one
        // that can is `subtitlefont::Resolved::Resolve`, and it has a log to say so
        // in. Kept as written, so an empty value stays empty and is read as the
        // factory typeface where it is resolved -- subtitle::FontSourceOf.
        else if (key == "voice_subtitle_font") s.voiceSubtitleStyle.font = val;
        else if (key == "voice_subtitle_corner")
            s.voiceSubtitleStyle.corner =
                (float)ParseCount(val, 0, 16, (int)s.voiceSubtitleStyle.corner, &ok);
        // Clamped to the band `subtitle.h` measured, not to a round number: 1.375 is
        // where the panel starts covering a face on night_5.
        else if (key == "voice_subtitle_scale")
            s.voiceSubtitleStyle.scale = ParseScale(val, subtitle::kScaleMin, subtitle::kScaleMax,
                                                    s.voiceSubtitleStyle.scale, &ok);
        // Not held under the Japanese ceiling here, even when this file says `ja`:
        // the scale is kept as written and lowered where it is drawn. subtitle::ScaleFor.
        else if (key == "voice_subtitle_language")
            s.voiceSubtitleLanguage = ParseLanguage(val, s.voiceSubtitleLanguage, &ok);
        else if (key == "voice_volume")
            s.voiceVolume = ParseCount(val, 0, 100, s.voiceVolume, &ok);
        // Not validated here, and deliberately: this file is compiled into
        // render_still.exe and regression.exe, neither of which may open an audio
        // device to find out whether an endpoint id names anything. `audiodev::Resolve`
        // is where a name that this machine does not have becomes a line in the log.
        // `auto` is spelled out as well as empty because that is the word the settings
        // app shows and somebody editing by hand will write it.
        else if (key == "voice_device")
            s.voiceDevice = (val == "auto") ? std::string() : val;
        else if (key == "voice_device_fallback")
            s.voiceDeviceFallback = ParseBool(val, s.voiceDeviceFallback, &ok);
        else if (key == "voice_idle_interval")
            s.voiceIdleInterval = ParseCount(val, kVoiceIdleIntervalMin, kVoiceIdleIntervalMax,
                                             s.voiceIdleInterval, &ok);
        else if (key == "voice_pack")
            s.voicePack = ParseVoicePack(val, s.voicePack, &ok);
        else if (key == "bgm") s.bgm = ParseBool(val, s.bgm, &ok);
        else if (key == "bgm_volume")
            s.bgmVolume = ParseCount(val, 0, 100, s.bgmVolume, &ok);
        else if (key == "bgm_track")
            s.bgmTrack = ParseBgmTrack(val, s.bgmTrack, &ok);
        else if (key == "bgm_duck")
            s.bgmDuck = ParseCount(val, 0, 100, s.bgmDuck, &ok);
        else if (key == "frame_rate_limit")
            s.frameRateLimit = ParseFrameRateLimit(val, s.frameRateLimit, &ok);
        else if (key == "render_scale")
            s.renderScale = ParseRenderScale(val, s.renderScale, &ok);
        else if (key == "frame_clock")
            s.frameClock = ParseFrameClock(val, s.frameClock, &ok);
        else {
            if (unknown) unknown->push_back(key);
            continue;
        }
        if (!ok && badValue) badValue->push_back(key + "=" + val);
    }
    return s;
}

inline std::vector<Entry> ParseConfig(const std::string &text) {
    std::vector<Entry> out;
    std::string line;
    // Hand-rolled rather than std::getline on a stringstream, so that a file with
    // CRLF, LF, or a missing final newline all parse the same. A config edited in
    // Notepad on the machine it runs on will be CRLF; one edited here will not.
    for (size_t i = 0; i <= text.size(); i++) {
        if (i == text.size() || text[i] == '\n') {
            const std::string t = trim(line);
            line.clear();
            if (t.empty() || t[0] == '#') continue;
            // A line with '=' is a setting; ParseSettings has it. Skipped here so a
            // key never enters the scene pool -- otherwise `experimental=true` would
            // be reported as an unknown scene every boot.
            if (t.find('=') != std::string::npos) continue;
            Entry e;
            if (t[0] == '+') {
                e.active = true;
                e.name = trim(t.substr(1));
            } else {
                e.name = t;
            }
            // '+' on its own is not a scene. Dropped rather than added as an empty
            // name, so a stray keystroke cannot become an entry that never matches
            // and quietly reduces the pool.
            if (!e.name.empty()) out.push_back(e);
            continue;
        }
        line.push_back(text[i]);
    }
    return out;
}

// ------------------------------------------------------------------ the scenes

enum class TimeOfDay { Night, Day };

struct Resolved {
    bool        ok = false;
    TimeOfDay   when = TimeOfDay::Night;
    // The name it resolved from, carried back rather than remembered separately by
    // every caller. The scene chosen for the next logon has to be written to a file
    // and turned into a still's filename, and both want the name, not the parts.
    std::string name;
    std::string room;        // room skeleton, without extension
    std::string character;   // foreground skeleton, without extension
    int         idle = 0;    // N in Idle_%02d on track 1
    // N in Idle_%02d on track 4, or 0 for nobody. A companion is a
    // specific pairing, not a fixture of the room.
    int         companion = 0;
    // How bright this room settles. Both renderers must apply it; see Entryv::gain.
    float       gain = 1.0f;
};

// The scene table.
//
// These are the rows the shipped assets support, matched against assets/thumb-day_*,
// thumb-night_* by rendering each combination and comparing. The published repository
// carries placeholder rows (see NOTICE.md there); this port has the assets, so it has
// the real ones.
//
// Companions are explicit: night_3 uses Idle_11, day_1 uses Idle_11,
// and day_2 uses Idle_12 (the head peeking above the wall). Other rows have
// no companion track. The mapping is verified against the supplied thumbnails
// and the Windows reference video; the published adapter has placeholder rows.
//
// `gain` is a property of the scene, applied identically by both renderers: the day
// room reads overexposed at 1.0 and is held 5% down.
//
// The `character` field is unused by the current still/live path (the character is
// the foreground layer of the composition, drawn from arona_spr/ NP0035_spr), but it
// stays because the table is the one place a scene's parts are written down.
struct Entryv {
    const char *name;
    TimeOfDay   when;
    const char *room;        // room skeleton, without extension
    const char *character;   // foreground skeleton, without extension
    int         idle;        // N in Idle_%02d on track 1
    int         companion;   // N in Idle_%02d on track 4; 0 for nobody
    // How bright this room settles once the screen is ours. 1.0 is the artwork's own
    // light. A property of the scene rather than a flag on either renderer, because
    // BOTH have to apply it and apply it identically: one renderer bakes the picture
    // the OS shows, the other draws the live room over it, and the two register to
    // zero pixels. A gain applied in one and not the other is a visible step in
    // brightness at the handover.
    float       gain;
};

inline const std::vector<Entryv> &Table() {
    static const std::vector<Entryv> t = {
        { "night_1", TimeOfDay::Night, "arona_workpage_nighttime_2", "arona_spr", 0,  0, 1.00f },
        { "night_2", TimeOfDay::Night, "arona_workpage_nighttime_2", "arona_spr", 1,  0, 1.00f },
        { "night_3", TimeOfDay::Night, "arona_workpage_nighttime_2", "arona_spr", 1, 11, 1.00f },
        { "night_4", TimeOfDay::Night, "arona_workpage_nighttime_2", "arona_spr", 2,  0, 1.00f },
        { "night_5", TimeOfDay::Night, "arona_workpage_nighttime_2", "arona_spr", 3,  0, 1.00f },
        { "day_1",   TimeOfDay::Day,   "arona_workpage_daytime_2",   "arona_spr", 0, 11, 0.95f },
        { "day_2",   TimeOfDay::Day,   "arona_workpage_daytime_2",   "arona_spr", 0, 12, 0.95f },
        { "day_3",   TimeOfDay::Day,   "arona_workpage_daytime_2",   "arona_spr", 1,  0, 0.95f },
        { "day_4",   TimeOfDay::Day,   "arona_workpage_daytime_2",   "arona_spr", 2,  0, 0.95f },
    };
    return t;
}

// Exact match against the table. Not parsed into a prefix and a number any more:
// the mapping stopped being arithmetic the moment the companion became a dimension,
// and a parser that still looked like arithmetic would invite the next person to
// "simplify" it back into one.
inline Resolved Resolve(const std::string &name) {
    Resolved r;
    for (const Entryv &e : Table()) {
        if (name != e.name) continue;
        r.ok = true;
        r.name = e.name;
        r.when = e.when;
        r.room = e.room;
        r.character = e.character;
        r.idle = e.idle;
        r.companion = e.companion;
        r.gain = e.gain;
        return r;
    }
    return r;
}

// Every scene this build knows about, in table order. Used to seed the config on
// first run so that somebody opening it sees the whole menu rather than having to
// be told the names.
inline std::vector<std::string> AllNames() {
    std::vector<std::string> out;
    for (const Entryv &e : Table()) out.push_back(e.name);
    return out;
}

// The active entries that also resolve, in file order. Unknown names are dropped by
// the caller with a log line -- returning them would push the "is this real" test
// into the frame loop, where a wrong answer is a crash on the logon screen.
inline std::vector<Resolved> Active(const std::vector<Entry> &entries,
                                    std::vector<std::string> *rejected = nullptr) {
    std::vector<Resolved> out;
    for (const Entry &e : entries) {
        if (!e.active) continue;
        Resolved r = Resolve(e.name);
        if (r.ok) out.push_back(r);
        else if (rejected) rejected->push_back(e.name);
    }
    return out;
}

// The filename a scene's still is written to and read back by.
//
// Here, in the one header both sides share, because three things have to agree on it
// or the picture visibly breaks: lab\Bake-SceneStills.ps1 writes it, SetWallpaperFor
// points Windows' lock screen at it, and the overlay covers the transition with it.
// They were three separate format strings and the third was never updated when
// per-scene stills arrived, so the cover stayed at the generic `room-WxH.png` --
// which is byte-identical to night_3's still and differs from every *day* still by a
// mean of 80 per channel. Every day scene was covered by the night classroom for the
// length of the transition.
//
// The PowerShell baker still holds a fourth copy; a .ps1 and a header cannot share a
// constant. It is the one that is checked by eye.
inline std::string StillName(const std::string &scene, int width, int height) {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "room-%s-%dx%d.png", scene.c_str(), width, height);
    return buf;
}

// The pre-per-scene name, kept as a fallback for a machine whose stills were baked
// before the scene table existed.
inline std::string StillName(int width, int height) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "room-%dx%d.png", width, height);
    return buf;
}

// ------------------------------------------------------- one still, any screen
//
// What size to bake a still at, given the screen it will be shown on.
//
// **The answer is always 16:9**, and that is the whole point. The world rect above
// is authored 2880x1620 -- exactly 16:9 -- so a still baked at 16:9 crops nothing.
// Uniform-covering an uncropped still onto any screen then produces *exactly* the
// same world rectangle that roomViewport(W,H) returns for that screen, at every
// resolution and every aspect. The proof is two lines: with Sw = 2880m, Sh = 1620m,
//
//     k = max(Dw/Sw, Dh/Sh) = (1/m) * max(Dw/2880, Dh/1620) = s/m
//     visible world = (Dw/k)*(2880/Sw) x (Dh/k)*(1620/Sh) = Dw/s x Dh/s
//
// which is roomViewport's own answer. regression.exe checks it rather than trusting
// the algebra.
//
// So the still stopped being a per-screen artefact. It used to be baked at the
// screen's exact size because the cover was drawn stretched to fill, which is only
// correct when the sizes already match -- and that made a display change (a laptop
// docked to a monitor, a Surface rotated) leave the machine with no usable still at
// all. Now the size below is chosen for *sharpness only*: the smallest 16:9 image
// that still covers this screen without being upscaled. Getting it wrong costs
// resampling, never geometry.
//
// A 1920x1080 panel bakes 1920x1080, a 4K panel bakes 3840x2160, and two 1080p
// monitors side by side (3840x1080) bake 3840x2160 -- because covering a 32:9 strip
// from a 16:9 source is driven by the width.
inline void StillSize(int screenW, int screenH, int *outW, int *outH) {
    if (screenW < 1) screenW = 1;
    if (screenH < 1) screenH = 1;
    // One integer multiplier of 16x9, not a scale applied to each axis separately.
    //
    // The difference is the whole correctness of this: rounding the two axes on
    // their own gave 1366x770 for a 1366x768 laptop, which is 1.774 and not 16:9,
    // and a bake that is not exactly the world's aspect crops something -- so the
    // second cover cannot restore it and the identity above stops holding. Measured
    // as a 6 px error at 1366x768 and 1.5 px at 3440x1440 before this was integer.
    const int m = (int)std::ceil((std::max)(screenW / 16.0, screenH / 9.0));
    *outW = 16 * (m < 1 ? 1 : m);
    *outH = 9  * (m < 1 ? 1 : m);
}

// The part of a source image that a uniform cover of it onto dstW x dstH shows.
//
// Centred on both axes. Shared rather than written twice: the overlay draws the
// cover with it, and regression.exe proves the identity above with it, so the two
// cannot drift apart -- which is exactly how the still filename ended up spelled
// three different ways once before.
inline void CoverSrc(int srcW, int srcH, int dstW, int dstH,
                     double *x, double *y, double *w, double *h) {
    if (srcW < 1 || srcH < 1 || dstW < 1 || dstH < 1) {
        *x = *y = 0.0; *w = srcW; *h = srcH;
        return;
    }
    // Which axis fills. The other one is the one that gets cropped.
    if ((double)dstW / dstH > (double)srcW / srcH) {
        *w = srcW;
        *h = (double)srcW * dstH / dstW;
    } else {
        *h = srcH;
        *w = (double)srcH * dstW / dstH;
    }
    *x = (srcW - *w) * 0.5;
    *y = (srcH - *h) * 0.5;
}

}  // namespace scenes
