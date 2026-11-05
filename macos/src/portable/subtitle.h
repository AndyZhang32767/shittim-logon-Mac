// shittim-logon / render / subtitle.h
//
// Where the subtitle panel goes, how big its text is, and how much of it has been
// typed. Geometry and arithmetic only -- no Windows, no DirectWrite, no spine --
// so `render/bin/regression.exe` can hold the whole policy to account in a second
// with nothing installed.
//
// ---------------------------------------------------------------------------
// Where the numbers come from
//
// The reference renderer's desktop original and its iPad port. The two agree, so
// the constants below are the third copy, written as fractions of the stage's
// height rather than as pixels:
//
//     WINDOW_WIDTH 1014, WINDOW_HEIGHT 1051      the reference's own viewport
//     LOWER_PANEL_SIZE 530 x 112                 -> 0.5043 H x 0.1066 H
//     SUBTITLE_PANEL_MARGIN 18 x 14
//     SUBTITLE_FONT_SIZE 24, SUBTITLE_MIN_FONT_SIZE 16
//     SUBTITLE_LINE_HEIGHT_RATIO 1.25
//     SUBTITLE_PANEL_TOP_MARGIN 24
//     VOICE_TYPEWRITER_CHARS_PER_SECOND 34
//
// A fraction of the height is the convention `ui.h` already uses for every text it
// draws (the clock is `H * 0.120`, the date `H * 0.0278`), and it is the right one
// here for the same reason: the character is framed to the screen's height, so a
// panel sized off the height keeps the same size relative to *her* on every
// display, which a panel sized off the width does not.
//
// ---------------------------------------------------------------------------
// Two deliberate departures from the reference
//
// **The panel is anchored to the character, not to the bottom of the screen.**
// The reference centres it horizontally and parks it 313 px up from the bottom.
// Put that on a 1920x1080 logon screen and it lands at x 695..1225, y 655..767 --
// inside the credential hole (`CredentialHole` in overlay.cpp gives x 770..1150,
// y 400..890 there), which in `Phase::Present` has been cut out of this window's
// region and handed back to Windows. Not "overlapping the password box": we cannot
// draw a pixel there at all, so the reference's placement would render the
// subtitle as two thin strips either side of a rectangle. That is arithmetic off
// the two functions, not something anybody had to see first.
//
// So it goes under her, centred on her, at about the height of her waist (see
// kAnchorDownFrac) -- the owner's call, and the only anchor available that is
// guaranteed clear of the column, because `CredentialHole` already clamps itself
// away from her.
//
// **No backdrop blur.** The reference blurs what is behind the panel and lays
// `PANEL_BG` over it. This draws a flat black scrim instead. Two reasons, and the
// second is the one that decided it: `docs/full-scene.md` carries the reference
// research's A-grade rule that there is no gaussian anywhere in this interface,
// and a backdrop blur wants a second render pass on machines that may have no
// discrete GPU at all. Owner's call.
//
// The alpha is `PANEL_BG`'s own 0.48 rounded up, because losing the blur loses the
// one thing it was doing for legibility -- flattening the detail behind the text.
// That rounding is a judgement, not a measurement: it wants looking at on a real
// screen against the day room, which is the brightest thing this panel ever sits
// on. See kScrimAlpha.
//
// **The panel is only as tall as its text.** The reference floors the height at
// `LOWER_PANEL_SIZE.y` and grows upward from there. That floor is right for what
// the reference draws -- a fixed blurred card parked at the bottom of a 1014x1051
// window, where furniture that resized itself on every line would be the thing you
// looked at. What this draws is a scrim that follows the character, and there the
// same floor is 115 px of black at 1080p around a line that needs 60.
//
// It was not a near miss on a few long lines: at 1080p **every** line in
// `voicelines.h` came out on the floor, so the floor was setting the height of
// every subtitle this project has ever shown, and the ladder above it never ran.
// The height now comes from the text -- `lines * fontPx * 1.25` plus the margins --
// and `regression.cpp` case 14 pins that against the real corpus rather than
// against a synthetic string.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace subtitle {

// The reference viewport every fraction below was divided by.
inline constexpr float kReferenceHeight = 1051.0f;

inline constexpr float kPanelWidthFrac  = 530.0f / kReferenceHeight;
// The reference's fixed panel. Not the floor of ours any more (see the header) --
// it survives as the floor of the *ceiling*, so that a stage too short to have a
// top margin still gets a workable panel.
inline constexpr float kPanelHeightFrac = 112.0f / kReferenceHeight;
inline constexpr float kMarginXFrac     =  18.0f / kReferenceHeight;
inline constexpr float kMarginYFrac     =  14.0f / kReferenceHeight;
inline constexpr float kFontFrac        =  24.0f / kReferenceHeight;
inline constexpr float kFontMinFrac     =  16.0f / kReferenceHeight;
// How close to the top of the stage the panel may grow before it stops growing and
// starts clipping. `SUBTITLE_PANEL_TOP_MARGIN` in the reference.
inline constexpr float kTopMarginFrac   =  24.0f / kReferenceHeight;

inline constexpr float kLineHeightRatio = 1.25f;
inline constexpr float kCharsPerSecond  = 34.0f;
// `max(0.4, hold)` in the reference: a line with no hold of its own still stays up
// long enough to be read after the audio has stopped.
inline constexpr float kMinHold         = 0.40f;
// The iPad port's `.easeOut(duration: 0.12)`. The desktop simply shows and hides.
inline constexpr float kFadeSeconds     = 0.12f;

// Black, not `PANEL_BG`. See the header.
inline constexpr float kScrimAlpha = 0.55f;
// `PANEL_TEXT`, kept exactly.
inline constexpr float kTextR = 0.98f, kTextG = 0.96f, kTextB = 1.00f, kTextA = 0.96f;

// ---------------------------------------------------------------------- the style
//
// What the panel is painted with, and the one thing about it that also changes its
// geometry.
//
// Straight alpha, 0..1, the way D2D's `ColorF` takes it. Every colour here can be
// made to disappear by setting its alpha to zero, and that is the only switch the
// border has -- a border with no colour is not drawn, so somebody who wants one
// turns it on by choosing a colour rather than by finding a second setting.
//
// **Every default below is the constant that was hardcoded beside it before this
// struct existed**, so a machine that has never been told otherwise draws exactly
// what it drew before. That is not politeness. This updates silently on other
// people's logon screens, and a new setting whose default restyles the first screen
// they see every morning is a change they did not agree to. Owner's rule, 2026-09-11,
// and it is a rule about every setting added from here on rather than about this one.
//
// `sceneconfig.h` writes the same values into the config file as hex, which makes two
// copies of them; `regression.cpp` case 22 is what stops the two drifting apart.
struct Rgba {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
    // The same threshold `DrawSubtitle` skips a whole draw at, so "invisible here"
    // and "not drawn there" cannot disagree.
    bool invisible() const { return a <= 0.004f; }
};

// `#RRGGBBAA`, which is what the config file spells and what the log prints.
//
// Always eight digits, including the alpha, including when the alpha is FF: this is
// the form a person is going to copy back into `scenes.txt` after reading it out of
// a log, and a shorter spelling would invite them to drop the pair that this whole
// setting exists for.
//
// `scenes::ParseColor(ToHex(c))` is `c` for every colour that came from a config
// file, because both ends round the same way over the same 256 steps. Case 22 holds
// that, and holds the defaults here against the strings `sceneconfig.h` ships.
// A scale in the config file's own spelling.
//
// `std::to_string(1.0f)` is "1.000000", and this number goes into a file a person
// opens in Notepad. Two decimals, with the trailing zeroes taken off but never the
// first one -- "1.0" reads as a multiplier and "1" reads as an integer setting,
// which this is not.
//
// Only for the fractional keys. `voice_subtitle_border_width` and
// `voice_subtitle_corner` are whole numbers parsed by `scenes::ParseCount`, which
// refuses "1.0" outright, so those are spelled with std::to_string(int).
inline std::string ToText(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", (double)v);
    std::string s = buf;
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.push_back('0');
    return s;
}

inline std::string ToHex(const Rgba &c) {
    static const char *d = "0123456789ABCDEF";
    const float v[4] = { c.r, c.g, c.b, c.a };
    std::string out = "#";
    for (int i = 0; i < 4; i++) {
        float f = v[i];
        f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
        const int n = (int)std::lround(f * 255.0f);
        out.push_back(d[(n >> 4) & 0xF]);
        out.push_back(d[n & 0xF]);
    }
    return out;
}

// How far the font ladder may be scaled, and why the ceiling is where it is.
//
// **The ceiling is a measurement.** `kAnchorDownFrac` hangs the panel on the
// character rather than on the screen, and case 16 holds two properties against the
// nine measured boxes: the top edge clears the top third, which is where faces are,
// and the bottom edge stays on her. The panel is only as tall as its text, so the
// font size is the thing that decides both.
//
// Walked over the whole of `voicelines.h` at 1080p, the worst panel the corpus can
// produce is 91 px at 1.0, 106 px at 1.25 and 113 px at 1.375 -- and 1.375 is where
// `night_5`, whose drawn box is only 267 px tall, lands at 0.34 of the box against
// case 16's 0.35. So 1.25 is not a cautious number with room behind it. It is the
// last step that passes, and the next one fails on a real scene.
//
// **The floor is a judgement**, and is labelled as one: 0.75 puts the ladder's bottom
// rung at 12 px on a 1080p screen, and Han below that is a smudge rather than small
// text. Nothing measured says 0.75 rather than 0.7.
//
// `Solve` deliberately does **not** clamp to these. Parsing clamps
// (`scenes::ParseScale`), so no config file gets past them; leaving `Solve` honest is
// what lets case 22 hand it 1.375 and watch the face check fail, which is the only
// way to hold the ceiling to its reason instead of to a constant.
inline constexpr float kScaleMin = 0.75f;
inline constexpr float kScaleMax = 1.25f;

// ---------------------------------------------------------------- the language
//
// Which text the panel shows. **This chooses the subtitle, not the recording**: what
// is heard is `voice_pack`, and the two are independent -- Korean audio under Chinese
// subtitles is a combination somebody may want. render/src/voicetext.h has the other
// two languages and where each came from.
//
// Chinese first and Chinese by default, because it is what shipped: an install that
// has never heard of `voice_subtitle_language` keeps its lines, its typeface and its
// size ceiling exactly as they were.
enum class Language { Chinese, Japanese, Korean };

// The config file's spelling: the two-letter codes, which are what somebody editing
// by hand is most likely to guess.
inline const char *LanguageKey(Language lang) {
    switch (lang) {
        case Language::Japanese: return "ja";
        case Language::Korean:   return "ko";
        default:                 return "zh";
    }
}

// The locale DirectWrite is handed alongside the text.
//
// **Empty for Chinese, because empty is what shipped** -- ui.h says why it was empty
// in the first place, and a new setting does not get to restyle an install that never
// touched it. Japanese needs the name. Han characters the two languages share have
// regional glyph forms, and DirectWrite's fallback chooses the face from the locale,
// so on a machine whose UI language is Chinese a Japanese line would otherwise come
// out with the Chinese forms of characters like 直 and 骨.
//
// Korean gets its own for a smaller reason, and asking for it costs nothing: the
// corpus is Hangul and punctuation, which no locale disagrees about. It is named so
// that a line which does reach a Han character -- none do today -- is not drawn with
// whatever form the machine's UI language happens to imply.
inline const wchar_t *LocaleName(Language lang) {
    switch (lang) {
        case Language::Japanese: return L"ja-jp";
        case Language::Korean:   return L"ko-kr";
        default:                 return L"";
    }
}

// The ceiling for Japanese: lower, and measured the same way kScaleMax was.
//
// Japanese lines run longer than the Chinese ones. The longest is 37 characters
// against the Chinese corpus's 24. At 1.0 both corpora still top out
// at two lines, so the worst panel is the same 91 px at 1080p and nothing about the
// default size changes. At 1.10 that line wraps to three, the worst panel jumps from
// 93 px to 130, and night_5 -- the scene that sets kScaleMax too -- has it over her
// face. 1.05 is the last step of the settings app's 0.05 slider that passes, and case
// 25 holds it from both sides, as case 22 does for Chinese.
inline constexpr float kScaleMaxJapanese = 1.05f;

// And for Korean, measured with the same instrument rather than reasoned from the
// Japanese one -- which would have got it wrong in the unobvious direction.
//
// The Korean corpus is the longest of the three by character count: 42 against
// the Japanese 37 and the Chinese 24. That predicts a
// **lower** ceiling and the measurement says the opposite. Characters are the wrong
// unit across scripts, because the panel is sized by the lines `Solve` wraps to, and
// Korean is spaced -- it breaks at word gaps and packs tighter. Walking the settings
// app's 0.05 slider: Japanese jumps from 93 px to 130 at 1.10 when its longest line
// takes a third row, and night_5 -- the scene that sets kScaleMax and
// kScaleMaxJapanese both -- has it over a face. Korean holds at 98 px through 1.15 and
// only jumps to 141 at 1.20. So 1.15 is the last step that passes, two above the
// Japanese one. Case 25 holds it from both sides, as case 22 does for Chinese.
inline constexpr float kScaleMaxKorean = 1.15f;

inline float ScaleMax(Language lang) {
    switch (lang) {
        case Language::Japanese: return kScaleMaxJapanese;
        case Language::Korean:   return kScaleMaxKorean;
        default:                 return kScaleMax;
    }
}

// Where the subtitle's typeface comes from, as the config file spells it.
//
// **Words, like `bgm_track`, and for the same reason**: the typeface that ships and the
// one somebody imports are both files this software put where the logon screen can
// read them, so the file records which one and never where it came from. See
// overlay/src/subtitlefont.h.
//
//   factory  `assets\subtitle-font.ttf`, beside the overlay. The default -- and what an
//            empty value means, including in every file written before these words
//            existed, where empty meant the system UI font. The owner moved every
//            install onto the shipped face on 2026-09-12, knowingly: it changes how an
//            upgraded screen looks, which a new setting here otherwise does not get to.
//   system   the system UI font, which is what an empty value drew until then.
//   custom   `%ProgramData%\ShittimLogon\subtitle-font-custom.ttf`, copied there by the
//            settings app. overlay/src/fontslot.h.
//
// Anything else is what this setting held before it had words -- an installed family
// name, or a path to a font file -- and still works, so a file somebody wrote by hand
// keeps drawing what it drew. `FontSourceOf` below tells the five apart.
inline constexpr const char *kFontFactory = "factory";
inline constexpr const char *kFontSystem  = "system";
inline constexpr const char *kFontCustom  = "custom";

struct Style {
    Rgba  background{ 0.0f, 0.0f, 0.0f, kScrimAlpha };
    // Transparent, so the shipped panel has no border at all.
    Rgba  border{ 0.0f, 0.0f, 0.0f, 0.0f };
    Rgba  text{ kTextR, kTextG, kTextB, kTextA };
    // Both in DIPs, like every other piece of furniture this project draws, and
    // unlike the panel itself -- which is sized off the stage's height, because it
    // has to stay the same size relative to *her* rather than to Windows' layout
    // units. A border and a corner are edge treatments and belong to the screen's
    // own scale: 1 px means 1 px at 100%, which is the A-grade rule the corner hint
    // already follows.
    float borderWidth = 1.0f;
    float corner = 0.0f;        // 0 is a square corner, which is what shipped
    float scale = 1.0f;
    // Which typeface: one of the three words above, or a family name or a font file
    // path. Whatever the face, DirectWrite's fallback chain stays behind it, so a
    // character it does not carry -- the lines are Chinese, Japanese and English, and a
    // few musical notes -- comes from a system face rather than as a box.
    //
    // Narrow, UTF-8, because that is what the config file holds; widened once, where
    // it meets DirectWrite. overlay/src/subtitlefont.h is where it is resolved, and
    // where the reason a wrong name must not fail quietly is written down.
    std::string font = kFontFactory;
};

// The scale `s` is drawn at in `lang`: what the file says, held under that language's
// ceiling.
//
// Held here rather than when the file is parsed, on purpose. `voice_subtitle_scale` is
// one number for both languages, and a file that says 1.25 and then says `ja` has not
// asked for its 1.25 to be thrown away: switch back to Chinese and it should be 1.25
// again, which it can only be if nothing rewrote it. So the file keeps what was written
// and every place that sizes a panel asks through this.
inline float ScaleFor(const Style &s, Language lang) {
    const float hi = ScaleMax(lang);
    return s.scale > hi ? hi : s.scale;
}

// Does `want` name a font file rather than an installed family?
//
// **The extension decides, and nothing else.** A rule that guessed from backslashes
// would make `Segoe UI\Bold` a path, and a font file in a directory whose name has
// no extension a family -- neither of which anybody could predict from one sentence
// of documentation. So: .ttf, .otf, .ttc and .otc are files, and every other string
// is a family name that either exists on this machine or is reported as missing.
inline bool FontIsFile(const std::string &want) {
    static const char *kExt[] = { ".ttf", ".otf", ".ttc", ".otc" };
    for (const char *e : kExt) {
        const size_t n = std::char_traits<char>::length(e);
        if (want.size() < n) continue;
        bool same = true;
        for (size_t i = 0; i < n && same; i++) {
            const char a = want[want.size() - n + i];
            const char lower = (a >= 'A' && a <= 'Z') ? (char)(a - 'A' + 'a') : a;
            same = lower == e[i];
        }
        if (same) return true;
    }
    return false;
}

enum class FontSource { Factory, System, Custom, Family, File };

// Which of the five `want` names. See kFontFactory for what each one is.
//
// The words are matched without regard to case, because somebody editing scenes.txt
// writes `Factory` as often as `factory`; the two older spellings are told apart by
// `FontIsFile`, which is the rule they always had. Only the whole value is a word --
// `factory font` is a family name that this machine will be asked for.
//
// A family that happens to be called one of the words loses to the word. None of them
// is a face Windows or any common package installs -- `System` is a bitmap font that
// DirectWrite does not enumerate -- so this costs nobody a font.
inline FontSource FontSourceOf(const std::string &want) {
    std::string s;
    for (char c : want) s.push_back((c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c);
    // The words the settings app never writes but a person might, as for bgm_track.
    if (s.empty() || s == kFontFactory || s == "vendor" || s == "default")
        return FontSource::Factory;
    if (s == kFontSystem) return FontSource::System;
    if (s == kFontCustom || s == "own" || s == "user") return FontSource::Custom;
    return FontIsFile(want) ? FontSource::File : FontSource::Family;
}

// How far the panel keeps away from a rectangle that belongs to Windows. One
// margin unit, so it reads as deliberate clearance rather than as a near miss.
inline constexpr float kCutGapFrac = kMarginXFrac;

// How far down the character's drawn box the panel is centred, as a fraction of
// that box's height.
//
// This was 0.33, on the reasoning that the box runs from her hair to whatever she
// is sitting on, so the middle of it is the chest and a third down is the waist.
// The reasoning is backwards and it took a real logon screen to say so. Drawn over
// a full render of all nine scenes, a third down lands on the chin: across her
// sleeping face in `day_1`, across her jaw in `night_1`, across the collar in
// `day_4` and `night_4`.
//
// 0.55 is the waist, measured the same way. It is also what makes the two anchors
// agree: the foreground panel hangs on the `Hip` bone, and that bone sits 0.51 down
// one character's drawn box and 0.46 down the other's, so a room anchor at 0.55
// puts the panel on the same part of her before and after she arrives -- which is
// what the 0.33 was for, and the one thing it did not do.
//
// `regression.cpp` case 16 holds it against the nine measured boxes: the panel's
// top edge must clear the top third of every one of them, which is where faces are.
inline constexpr float kAnchorDownFrac = 0.55f;

struct Box {
    int left = 0, top = 0, right = 0, bottom = 0;
    int  w() const { return right - left; }
    int  h() const { return bottom - top; }
    bool empty() const { return w() <= 0 || h() <= 0; }
    bool intersects(const Box &o) const {
        return left < o.right && o.left < right && top < o.bottom && o.top < bottom;
    }
};

// ------------------------------------------------------------------ measuring
//
// How many lines `text` wraps to at `fontPx` in `maxWidthPx`.
//
// A callback, because the overlay can ask DirectWrite -- which knows the real
// advances of the real face -- and `regression.exe` cannot and must not. What is
// tested here is the *policy*: that the ladder terminates, that it takes the
// largest size that fits, that the panel grows upward from a fixed bottom edge and
// stops at the top margin. That policy is wrong or right independently of whether
// a glyph is 12 px or 13 px wide.
//
// `Estimate` below is both the fallback the overlay uses when a measurement fails
// and the measurer the tests use, so on a machine where DirectWrite does not
// answer, the shipped path and the tested path are the same function.
using Measure = int (*)(const char *text, float fontPx, float maxWidthPx, void *ctx);

// `_estimated_codepoint_width`, ported verbatim. CJK is square, ASCII is 0.58 em,
// space and below is 0.35 em, everything else 0.9 em.
inline float CodepointWidth(uint32_t cp, float fontPx) {
    if (cp <= 32) return fontPx * 0.35f;
    if ((cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7AF) ||
        (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE10 && cp <= 0xFE6F) ||
        (cp >= 0xFF00 && cp <= 0xFFEF))
        return fontPx;
    if (cp >= 33 && cp <= 126) return fontPx * 0.58f;
    return fontPx * 0.9f;
}

// Minimal UTF-8 decode. Malformed input yields one codepoint per byte, which is
// wrong by exactly the amount that makes a line a character wider than it should
// be -- and this is an estimator.
inline std::vector<uint32_t> Decode(const char *text) {
    std::vector<uint32_t> out;
    if (!text) return out;
    for (const unsigned char *p = (const unsigned char *)text; *p;) {
        uint32_t cp = *p;
        int extra = 0;
        if (cp >= 0xF0)      { cp &= 0x07u; extra = 3; }
        else if (cp >= 0xE0) { cp &= 0x0Fu; extra = 2; }
        else if (cp >= 0xC0) { cp &= 0x1Fu; extra = 1; }
        p++;
        for (int i = 0; i < extra && (*p & 0xC0) == 0x80; i++, p++)
            cp = (cp << 6) | (uint32_t)(*p & 0x3F);
        out.push_back(cp);
    }
    return out;
}

// `_estimate_wrapped_line_count`, ported verbatim -- including the rule that a
// single glyph wider than the whole line still occupies one line rather than
// looping forever.
inline int Estimate(const char *text, float fontPx, float maxWidthPx, void * = nullptr) {
    int lines = 1;
    float width = 0.0f;
    for (uint32_t cp : Decode(text)) {
        if (cp == 10) { lines++; width = 0.0f; continue; }
        if (cp == 13) continue;
        const float cw = CodepointWidth(cp, fontPx);
        if (width > 0.0f && width + cw > maxWidthPx) { lines++; width = cw; }
        else width += cw;
    }
    return lines;
}

// How many codepoints long the text is, which is what the typewriter counts.
inline int Length(const char *text) { return (int)Decode(text).size(); }

// ------------------------------------------------------------------ the ladder

struct Solved {
    float fontPx    = 0.0f;
    int   lines     = 1;
    int   panelW    = 0;
    int   panelH    = 0;
    // The text does not fit even at the minimum size. The reference top-aligns and
    // clips in that case rather than shrinking further or growing further.
    bool  clipped   = false;
    bool  topAlign  = false;
};

// The reference's `_apply_subtitle_layout`, with the text as the floor and the
// stage's top margin as the ceiling.
//
// Two properties this has to keep, and both have been got wrong by somebody
// simplifying a loop like it:
//
//   * it stops at the **first** size that fits, walking down from the largest, so
//     the result is the largest fitting size and not merely a fitting one;
//   * it always returns, including for a size at which one glyph does not fit on a
//     line at all. `Estimate` guarantees progress; a measurer that does not would
//     hang the frame loop on the logon screen.
//
// The height it reports is the height the text is actually drawn at, which is a
// promise `ui.h` has to keep on its side: it sets DirectWrite's line spacing to
// this same `kLineHeightRatio` rather than letting the face's own metrics decide.
// Without that the two disagree by the difference between 1.25 em and whatever the
// system UI font's line height happens to be -- which the old fixed floor used to
// absorb, and a box that hugs its text does not.
//
// `scale` multiplies both ends of the ladder, so it moves the size the text is drawn
// at without touching the panel's width or the margins. It is last in the list and
// defaulted because the three call sites that do not care about it were written
// before it existed, and reordering them would be churn with no reader on the end.
inline Solved Solve(const char *text, int stageH,
                    Measure measure = &Estimate, void *ctx = nullptr,
                    float scale = 1.0f) {
    Solved s;
    const float H = (float)stageH;
    s.panelW = (int)std::lround(kPanelWidthFrac * H);
    const int baseH   = (int)std::lround(kPanelHeightFrac * H);
    const int marginY = (int)std::lround(kMarginYFrac * H);
    const int marginX = (int)std::lround(kMarginXFrac * H);
    const int maxH    = (std::max)(baseH, stageH - (int)std::lround(kTopMarginFrac * H));
    const float maxW  = (float)(s.panelW - marginX * 2);

    // Not a clamp to [kScaleMin, kScaleMax] -- see the note over them. This is the
    // narrower thing `std::lround` needs in order to be defined at all, and a NaN
    // reaching it would be a crash rather than a badly sized subtitle.
    const float sc = (scale > 0.0f && scale == scale) ? scale : 1.0f;
    const float top = kFontFrac * H * sc, bottom = kFontMinFrac * H * sc;
    s.panelH = (int)std::ceil(bottom * kLineHeightRatio) + marginY * 2;
    s.fontPx = bottom;
    s.lines  = 1;
    // Whole pixels, so the ladder is a finite set and two runs at the same stage
    // height cannot land on different sizes.
    for (int px = (int)std::lround(top); px >= (int)std::lround(bottom); px--) {
        const int lines = (std::max)(1, measure(text, (float)px, maxW, ctx));
        const int need = (int)std::ceil((float)lines * (float)px * kLineHeightRatio) + marginY * 2;
        const bool last = px == (int)std::lround(bottom);
        if (need <= maxH || last) {
            s.fontPx  = (float)px;
            s.lines   = lines;
            s.panelH  = (std::min)(need, maxH);
            s.clipped = need > maxH;
            break;
        }
    }
    s.topAlign = s.clipped;
    return s;
}

// ---------------------------------------------------------------- the placement

struct Placement {
    Box  panel;
    bool visible = false;
    // It had to be moved out of a rectangle that belongs to Windows. Logged once,
    // because "the subtitle is not where the character is" and "the subtitle is
    // missing" are two different reports and this is the line that tells them
    // apart.
    bool movedForCut = false;
    // It had to be pushed down off the speaker's face. Logged for the same reason:
    // "the panel is not at her waist" is a report, and this is the sentence that
    // answers it.
    bool movedForFace = false;
};

// The panel, centred on `anchorX` and vertically centred on `anchorY`, kept inside
// the stage and out of every rectangle that has been handed back to Windows.
//
// The anchor is the character's own: `anchorX` from the centre of her drawn box and
// `anchorY` from the `Hip` bone, which is what "about her waist" resolves to in a
// rig this project already reads bones out of (`headpat::Rig` anchors its head box
// on `Head_Rot` and `Hip` for the same reason -- a box in absolute units drifts off
// a character the moment anything rescales her, and this overlay rescales her on
// every screen it runs on).
//
// The caller samples the anchor **once, when the line starts**, and holds it for
// the life of the line. A panel that followed the live bone would breathe with her.
//
// The order of the escapes is the order of the costs. Sideways first, because she
// is left of the credential column and the column is clamped away from her, so
// there is nearly always room; upward second; and if neither works the panel is not
// drawn at all. Half a subtitle either side of a rectangle nobody can see is worse
// than none, and this is the one place in the project where a partial draw is a
// realistic outcome rather than a theoretical one.
inline Placement Place(const Solved &s, int anchorX, int anchorY, const Box &stage,
                       const Box *cuts, int cutCount, const Box *face = nullptr) {
    Placement p;
    const int H   = stage.h();
    const int gap = (int)std::lround(kCutGapFrac * (float)H);
    const int edge = (int)std::lround(kMarginXFrac * (float)H);

    Box b;
    b.left   = anchorX - s.panelW / 2;
    b.right  = b.left + s.panelW;
    b.top    = anchorY - s.panelH / 2;
    b.bottom = b.top + s.panelH;

    // Off her face, and downwards only.
    //
    // `kAnchorDownFrac` is a fraction of her drawn box, and for somebody drawn as a
    // bust -- the companion peeking in at `night_3`, the one peeking over the wall
    // at `day_2` -- 0.55 of that box is her mouth. Both had the panel drawn across
    // the face. `scene::faceWorldBounds` is where the face actually is, and this is
    // the one thing the panel is not allowed to cover: the eyes are the part of her
    // a reader is looking at while the line is being read.
    //
    // Downwards because upwards is her hair and her halo, and because on the two
    // scenes that need it there is open room below and nothing else there. It runs
    // before the stage clamp and before the cut escapes, so both of those still get
    // the last word -- a push that would leave the panel off the bottom of the
    // screen is pulled back by `clampToStage`, and one that would land it in the
    // credential column is then moved out of it like any other.
    if (face && !face->empty() && b.intersects(*face)) {
        const int d = (face->bottom + gap) - b.top;
        if (d > 0) { b.top += d; b.bottom += d; p.movedForFace = true; }
    }

    auto clampToStage = [&](Box &r) {
        if (r.right > stage.right - edge) { const int d = r.right - (stage.right - edge); r.left -= d; r.right -= d; }
        if (r.left < stage.left + edge)   { const int d = (stage.left + edge) - r.left;   r.left += d; r.right += d; }
        if (r.bottom > stage.bottom - edge) { const int d = r.bottom - (stage.bottom - edge); r.top -= d; r.bottom -= d; }
        if (r.top < stage.top + edge)     { const int d = (stage.top + edge) - r.top;     r.top += d; r.bottom += d; }
    };
    auto hits = [&](const Box &r) {
        for (int i = 0; i < cutCount; i++) if (r.intersects(cuts[i])) return i;
        return -1;
    };

    clampToStage(b);
    if (hits(b) < 0) { p.panel = b; p.visible = true; return p; }

    // Sideways. Bounded by the number of cuts -- each pass clears at least the
    // leftmost rectangle it was inside, so it cannot cycle.
    Box side = b;
    for (int pass = 0; pass <= cutCount; pass++) {
        const int i = hits(side);
        if (i < 0) break;
        const int shift = side.right - (cuts[i].left - gap);
        side.left -= shift;
        side.right -= shift;
        if (side.left < stage.left + edge) break;
    }
    if (side.left >= stage.left + edge && hits(side) < 0) {
        p.panel = side; p.visible = true; p.movedForCut = true; return p;
    }

    // Upward, from where it started rather than from where the sideways attempt
    // left it: those are two independent escapes and chaining them puts the panel
    // in a corner neither of them chose.
    Box up = b;
    for (int pass = 0; pass <= cutCount; pass++) {
        const int i = hits(up);
        if (i < 0) break;
        const int shift = up.bottom - (cuts[i].top - gap);
        up.top -= shift;
        up.bottom -= shift;
        if (up.top < stage.top + edge) break;
    }
    if (up.top >= stage.top + edge && hits(up) < 0) {
        p.panel = up; p.visible = true; p.movedForCut = true; return p;
    }

    return p;   // visible stays false
}

// ---------------------------------------------------------------- the typewriter
//
// One line's worth of state. Driven on **stepped** seconds, like everything else
// that has to stop when the screen does: `arrival::Hold` is the precedent and R46
// is what a wall clock cost the last time one was used for this.
struct Typewriter {
    int   total   = 0;      // codepoints in the line
    float elapsed = 0.0f;   // stepped seconds since the line began
    float hold    = 0.0f;   // seconds to stay up after the last character
    bool  done    = false;

    void Begin(const char *text, float audioSeconds) {
        total   = Length(text);
        elapsed = 0.0f;
        done    = false;
        // Up for at least as long as the audio, and never less than kMinHold after
        // the typing catches up -- the reference floors it for the same reason.
        const float typing = (float)total / kCharsPerSecond;
        hold = (std::max)(kMinHold, audioSeconds - typing);
    }

    void Step(float dt) {
        elapsed += dt;
        if (elapsed >= (float)total / kCharsPerSecond + hold) done = true;
    }

    int visible() const {
        const int n = (int)std::floor(elapsed * kCharsPerSecond);
        return n < 0 ? 0 : (n > total ? total : n);
    }

    // 0 while fading in, 1 while up, back to 0 over kFadeSeconds once done. The
    // same curve serves the hand-over fade: `Cancel` sets `done` and the panel goes
    // out on the ramp it would have used anyway.
    float alpha() const {
        if (elapsed < kFadeSeconds) return elapsed / kFadeSeconds;
        if (!done) return 1.0f;
        const float since = elapsed - ((float)total / kCharsPerSecond + hold);
        const float a = 1.0f - since / kFadeSeconds;
        return a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
    }

    bool gone() const { return done && alpha() <= 0.0f; }

    // The password was submitted, or the screen is ending. Finish now on the same
    // ramp rather than cutting: `enter.h` fires on submit, seconds before this
    // process exits, so there is room for the fade.
    void Cancel() {
        if (done) return;
        done = true;
        elapsed = (float)total / kCharsPerSecond + hold;
    }
};

}  // namespace subtitle
