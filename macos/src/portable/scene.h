// shittim-logon / render / scene.h
//
// The pieces of scene handling that the offline renderer and the secure-desktop
// overlay both need: the camera, the Spine-to-rasteriser bridge, and the rules for
// telling the character apart from the room she is standing in.
//
// It lives in render/ rather than overlay/ because this is where it can be run
// against a file and looked at. The overlay includes it so that what ships is the
// same code that produced the frames someone actually inspected -- a second
// implementation for the "real" target is how the two quietly drift apart.

#pragma once

#include "image.h"
#include "raster.h"
// For `kAnchorDownFrac` alone, and only in the probe below: the line that says
// where the subtitle would hang has to be the same number the overlay uses, or it
// is a second measurement of the same thing and they will disagree one day.
#include "subtitle.h"

#include <spine/spine.h>
#include <spine/SkeletonRenderer.h>

#include <cctype>
#include <cstdio>
#include <algorithm>
#include <string>
#include <vector>

namespace scene {

// The wallpaper's camera: ortho2d(-1440, 90, 2880, 1620), in Spine's own y-up
// world. The defaults are the room's; the foreground character is framed
// separately, because a camera that suits a wallpaper puts her feet well below a
// 16:9 logon screen.
struct Viewport {
    float left = -1440.0f, bottom = 90.0f, width = 2880.0f, height = 1620.0f;
};

// The room's camera for a target of W x H, as a uniform cover of the world rect.
//
// The world above is authored 16:9, and drawSkeleton scales x and y independently
// (`sx = W/vp.width`, `sy = H/vp.height`). On 16:9 those are equal and nobody ever
// noticed. On anything else the room stretches -- 2736x1824 on a 3:2 Surface is
// 18% of vertical stretch -- while frameCharacter, which derives its width from
// W/H, does not stretch at all. The two halves of the same scene then disagree
// about where a desk is, and the character stands next to furniture that has moved.
//
// Uniform cover fixes both halves at once, and it is also the rule Windows applies
// to LockScreenImage. That is the second reason for it: stage 1's baked still and
// stage 3's live room then crop identically, so the seam between the still and the
// animation stays invisible on every aspect rather than only on 16:9.
//
// On 16:9 this returns exactly the constant viewport above, so nothing already
// measured or baked at 16:9 moves by a pixel.
inline Viewport roomViewport(int W, int H) {
    const Viewport world;
    if (W <= 0 || H <= 0) return world;
    const float cx = world.left   + world.width  * 0.5f;
    const float cy = world.bottom + world.height * 0.5f;
    // px per world unit, the larger of the two so the short axis is the one that
    // fills and the long axis is the one that gets cropped.
    const float s = (std::max)((float)W / world.width, (float)H / world.height);
    Viewport vp;
    vp.width  = (float)W / s;
    vp.height = (float)H / s;
    vp.left   = cx - vp.width  * 0.5f;
    vp.bottom = cy - vp.height * 0.5f;
    return vp;
}

inline sl::Blend toBlend(spine::BlendMode m) {
    switch (m) {
    case spine::BlendMode_Additive: return sl::Blend::Additive;
    case spine::BlendMode_Multiply: return sl::Blend::Multiply;
    case spine::BlendMode_Screen:   return sl::Blend::Screen;
    default:                        return sl::Blend::Normal;
    }
}

// Refuses rather than asserts. spine-cpp's setAnimation aborts the process on an
// unknown name, and this code runs on the logon screen, where aborting is a crash
// in front of the credential UI.
inline bool playIfPresent(spine::AnimationState &state, spine::SkeletonData &data,
                          int track, const char *name, bool loop) {
    if (!data.findAnimation(name)) return false;
    state.setAnimation(track, name, loop);
    return true;
}

// ------------------------------------------------------- slot classification
//
// The room and the character are one skeleton, so anything that treats the
// character as a unit -- the glow, hiding her at the handover -- has to separate
// them first. Ported from the reference implementation together with
// the reasons each rule exists, because every one of them is there because
// something specific went wrong without it.

inline std::string lower(const std::string &s) {
    std::string o = s;
    for (char &c : o) c = (char)std::tolower((unsigned char)c);
    return o;
}

// Classify on the attachment, never on the slot. Slot names do not carry the
// BG_/pose prefixes, and classifying on them is what put a 1747x280 backdrop
// strip inside the character's glow on the reference's first attempt.
inline std::string attachmentPath(spine::Attachment *att) {
    if (!att) return "";
    if (auto *r = dynamic_cast<spine::RegionAttachment *>(att))
        return r->getPath().length() ? r->getPath().buffer() : r->getName().buffer();
    if (auto *m = dynamic_cast<spine::MeshAttachment *>(att))
        return m->getPath().length() ? m->getPath().buffer() : m->getName().buffer();
    return att->getName().buffer();
}

// A drop shadow, and the fifth naming rule in this file to be wrong.
//
// `shadow` was on the stage-dressing list below from the day the partition was
// written, and docs/known-risks.md states the reason in one line: "a shadow belongs
// to the floor." It is where the shadow lands, and it is not whose it is. Every
// shadow these four skeletons contain belongs to a person:
//
//   `A_00_Shadow_00`, `A_00_Shadow_01`  bound to `Actor_00`      -- her own root bone
//   `A_00_Desk_shadow`                  bound to `Actor_00`      -- hers, on the desk
//   `A_02_Character_Shadow`             bound to `Actor_02`
//   `A_02_F_B_Ribborn_Shadow`           bound to `A_02_Torso3`
//   `Black01_Shadow` (day)              bound to `Back_Actor_hip2`
//   `B_00_Black01_Shadow` (night)       bound to `Actor_01_foot`
//
// The room's own shadows are the ones that hang off `BG` -- and in these exports
// there are none. `A_00_Desk` is scenery and is on `BG`; `A_00_Desk_shadow` is the
// shadow she casts onto it and is on her, which is why the `desk` in its name loses
// to the `shadow`.
//
// What that cost is R49: her shadow was baked into the wallpaper still, so it sat
// on the wall and on the desk through the arrival beat before anyone was there to
// cast it, stayed put while she moved, and was still there after the wake carried
// her off. R46 saw the same thing from the other side -- "the room, the desks and
// the characters' own drop shadows, with nobody sitting in them" -- and read it as
// correct behaviour under an unfinished beat.
//
// So the name says *that* it is a shadow and nothing more. Whose it is comes off
// the bone, in classify(). See the ownership pass there.
inline bool isShadow(const std::string &raw) {
    return lower(raw).find("shadow") != std::string::npos;
}

// The same question, asked of `light`, and it has the same answer.
//
// `light` was on the dressing list for "floor glow sprites", and two of them really
// are that -- `BG_Waterlight_01` and `BGF/Black_Waterlight_01`, the ripple over the
// whole floor, both bound to `BG`. The rest are not:
//
//   `C_00_Light`        (night_1) bound to `Actor_00`        additive, 148x265 px
//   `D_00_Light`        (night_4) bound to `Actor_02`        additive, 134x151 px
//   `F_01_Light_00`     (night_5) bound to `Actor_03_00`     additive, 229x267 px
//   `BG_E_Actor_light`  (night_3) bound to `Actor_E_0_Hip`   additive, 131x156 px
//   `A_02_L_Halo_Light` (day_4)   bound to `A_02_B_L_Hair_2`
//
// Those are the glow *around a person* -- the light off her halo, thrown on the wall
// behind her -- and they were baked into the wallpaper with nobody in front of them.
// It reads on screen as a white smear in the shape of somebody who is not there,
// which is how it was reported, and day_4 is the proof: `A_02_L_Halo_01` sits on the
// same bone, classifies as character, leaves with her, and the light directly under
// it stayed.
//
// `BG_E_Actor_light` is why this cannot be another prefix rule. It is `BG_` art
// bound to a character's hip: by every name in it, it is the room's.
inline bool isGlow(const std::string &raw) {
    return lower(raw).find("light") != std::string::npos;
}

// Neither a person's nor the room's until the skeleton has been asked. A shadow and
// a glow are both *cast* on something, and the thing they land on is not the thing
// they belong to -- which is the one sentence both of the rules above are.
inline bool isUnowned(const std::string &raw) {
    return isShadow(raw) || isGlow(raw);
}

// Her face, so that the subtitle can be kept off it.
//
// **The fraction was a proxy and the proxy was wrong.** `kAnchorDownFrac` hangs the
// panel 0.55 down the character's drawn box, and `regression.exe` case 16 asserted
// that the panel's top edge stays below 0.35 of that box -- "a face is in the top
// third of a drawn character". That is true of somebody drawn full length and false
// of the two companions who are drawn as a bust:
//
//   night_3  chr B peeking   box y 244..400   face y 301..332   -- 0.37..0.56 down
//   day_2    chr A peeking   box y 241..312   face y 284..310   -- 0.61..0.97 down
//
// Her box starts at her halo and ends at her hand, so a third of the way down is
// above her eyes. Both of them had the panel drawn across the face while the
// assertion passed, and it passed because it was reasoning about the box rather than
// looking at the head. Reported by the owner 2026-09-11, off the placement pictures,
// an hour after the box itself was fixed and a day after the panel moved onto the
// room's own people at all.
//
// So the face is read off the skeleton. In these four exports the parts of a face
// are the slots whose names carry `emotion` -- eyes, brows and mouth, the group the
// expression animations switch -- and `emotion` alone would have been enough on all
// nine scenes. `nose` and `flush` are in the list because they are unambiguously
// parts of a face and it costs nothing to include the two slots that carry them;
// they widen the box by a pixel or two in the day room and by nothing anywhere else.
//
// A name rule, and the sixth in this file, so the same rule as all the others
// applies: **it fails open.** `night_5` has no such slots at all -- both characters
// are drawn from behind, watching the sky, and there is no face on screen to avoid
// -- and a scene that yields no face box gets exactly the placement it had before
// this existed. `regression.exe` case 23 carries the nine measurements so that an
// export which stops matching is a failing assertion rather than a subtitle over
// somebody's eyes.
inline bool isFacePart(const std::string &raw) {
    const std::string s = lower(raw);
    return s.find("emotion") != std::string::npos ||
           s.find("nose") != std::string::npos ||
           s.find("flush") != std::string::npos;
}

// Staging that ships inside a pose group but is not part of her: the desk and
// chair she sits at.
//
// The reference also treats a trailing `_base\d*` as dressing -- a ground base
// plate under the character. **That rule is wrong for this skeleton and is not
// here.** `B_00_base1` and `B_00_base2` measure 46x27 px at y 227..254, which is
// directly above her head, and `E_00_base1` is the same thing above the
// companion's: in these assets "base" is the *halo*. Filing it as dressing leaves
// two haloes hanging in mid-air over an empty classroom after the wake.
//
// Nothing in this skeleton is an actual ground plate, so there is nothing to lose
// by dropping the rule. If a scene ever ships one, it needs a test that looks at
// where the sprite is rather than at what it is called.
//
// Furniture only, and furniture is the one thing on the original list that really
// is named for what it is. A shadow or a glow is never dressing here, whatever else
// its name says -- `A_00_Desk_shadow` is hers, and would otherwise be caught by the
// `desk`.
//
// ---------------------------------------------------------------------------
// The flowerpot, 2026-09-11
//
// `pot` is the third piece of furniture, and the one that was missed, because it is
// the one that ships *inside a pose group*: `G_00_Pot_Night` in the night room and
// `A_03_Pot` in the day one. Both carry a group prefix, so `partGroup` answers, and
// the rule that answers after it is `isSceneAttachment`'s -- "every pose group is a
// character", which is correct and is what rescued the companion from being baked
// into the wallpaper. Between them they filed a flowerpot as a person.
//
// It is one slot per room, it is the same slot in all nine scenes, and it sits on
// its own top-level bone (`Actor_04 <- All_Layer`, `Actor_03 <- All_Layer`) that
// nothing else uses. Three things came of it, and the third is what made anybody
// look:
//
//   * the baked wallpaper has no flowerpot on that desk -- only the shadow it
//     casts, which is on `BG` and stayed. That is the picture Windows itself
//     draws, so it is what a dismissed overlay and the first frames of every
//     screen show;
//   * the pot is in `charLayer`, so it is in the exit flash's silhouette: it
//     glows white and dissolves into particles alongside her, and after the wake
//     the desk is bare;
//   * `characterWorldBounds` counted it, which dragged the subtitle anchor left
//     in six of the nine scenes -- night_1 37 px, night_2 114, night_3 114,
//     night_4 132, day_3 112, and **night_5 250 px at 1920x1080**, where it put
//     the panel at x 694 for a pair standing at 830..1059.
//
// A name rule again, in a file whose own lesson is that a rule about a name is a
// rule about one artist's habit -- so it is the weakest half of this fix. The
// half that does not depend on a name is `describeClassification`'s `alone`
// column: a character slot that is the only character part anywhere under its own
// top-level bone is a prop, whatever it is called, and the sweep prints it now
// rather than waiting for somebody to notice a missing pot.
inline bool isStageDressing(const std::string &raw) {
    std::string s = lower(raw);
    if (isUnowned(s)) return false;
    auto has = [&](const char *n) { return s.find(n) != std::string::npos; };
    return has("desk") || has("chair") || has("pot");
}

// Pose groups are the leading `B_00`, `C_01` ... prefix.
// A..F, and the 'A' is the whole reason this comment exists.
//
// The range used to start at 'B', which was an inference from the only skeleton
// anyone had looked at. The daytime room names its character `A_01_Head_01`,
// `A_01_halo`, `A_01_F_Torso` -- so with 'B' as the floor, dominantGroup found
// nothing at all there: `dominant group '?', character slots -1..-1 of 297`. Every
// consequence of that is silent. The room/character partition becomes empty, so the
// baked still keeps the character in it and the overlay draws her again on top --
// the "two of her on screen" failure render_still.cpp already documents -- and the
// exit flash has no silhouette to cut.
//
// Extending it cannot disturb the night room, and that is checked rather than
// asserted: the only `A_` attachment there is `A_00_Desk`, which isStageDressing
// already removes before partGroup is reached, so the dominant group stays 'B' with
// the same 109..347 span. render_still --probe 1 on both rooms is the test.
//
// 'G' was left out of the first widening, on the grounds that nobody had looked at
// what the night room's `G_` attachments were. Looking at them settled it: in
// Idle_04 the figure standing on the left is `G_01_R_Leg`, `G_01_Torso_Original`,
// `G_01_B_Hair_01`, `G_01_Skirt_` -- an entire person, classified as scenery, baked
// into the still, and therefore still sitting there after the live one walks off.
// The scene-pair sweep is what caught it: night_5 removed 1,280 px where the other
// night idles removed twelve times that.
//
// The range is now A..G because that is what these four skeletons contain. It is
// still a range, and a range is still a guess about the next export -- the check
// that matters is the sweep in tools, not the bound here.
// Two shapes, because these exports use two.
//
//   `A_01_Head_01`, `B_00_Skirt`, `G_01_R_Leg`   -- one letter, underscore, digit
//   `Black01_B_Hair_01`, `Black01_Leg`           -- letters, digits, underscore
//
// The second was missed entirely, and it is the day room's companion, whose
// every part is named `Black01_...`. She was filed as scenery, baked into the
// wallpaper, and left without a silhouette for the exit flash. What hid it is that
// `Black01_chair_07_cover` and `Black01_Shadow` -- real scenery with the same prefix
// -- were being removed correctly all along, by isStageDressing.
//
// This is the third naming rule in this file to be written against one export and
// break on another (`_base` meaning ground plate, the A..F letter range, and now
// this). The pattern is worth naming: **a rule about a name is a rule about one
// artist's habit.** The check that catches these is not a better rule, it is
// Check-ScenePartition.ps1 rendering every scene and comparing what came out.
inline char partGroup(const std::string &s) {
    if (s.size() < 3) return 0;

    // letter '_' digit
    const char c = (char)std::toupper((unsigned char)s[0]);
    if (c >= 'A' && c <= 'G' && s[1] == '_' && std::isdigit((unsigned char)s[2]))
        return c;

    // letters digits '_'
    size_t i = 0;
    while (i < s.size() && std::isalpha((unsigned char)s[i])) i++;
    if (i == 0) return 0;                       // must start with letters
    const size_t digitsAt = i;
    while (i < s.size() && std::isdigit((unsigned char)s[i])) i++;
    if (i == digitsAt) return 0;                // and must have digits after them
    if (i >= s.size() || s[i] != '_') return 0; // and an underscore after those
    // Grouped under its first letter. Only the "does it have a group at all" answer
    // is load-bearing -- isSceneAttachment ignores which one -- so a collision with
    // the single-letter groups costs nothing but a less interesting probe line.
    const char g = (char)std::toupper((unsigned char)s[0]);
    return (g >= 'A' && g <= 'G') ? g : 'A';
}

// Which pose group has the most attached parts.
//
// NOT used to decide what is a character -- see isSceneAttachment. Kept because it
// is the reference implementation's rule and because knowing the count per group is
// what showed the rule was wrong here.
inline char dominantGroup(spine::Skeleton &sk) {
    int counts[8] = {0};
    char best = 0; int bestN = 0;
    for (size_t i = 0; i < sk.getSlots().size(); i++) {
        std::string s = attachmentPath(sk.getSlots()[i]->getAttachment());
        if (s.empty() || isStageDressing(s) || isUnowned(s)) continue;
        char g = partGroup(s);
        if (!g) continue;
        // Indexed from 'A', not 'B'. With the range widened, `g - 'B'` is -1 for the
        // day room's every character part -- a write one int before the array.
        int &c = counts[g - 'A'];
        if (++c > bestN) { bestN = c; best = g; }
    }
    return best;
}

// `group` is accepted and ignored. It is kept in the signature because the
// reference implementation's rule ends `return g !== group` -- "anything not in the
// dominant pose group is scene" -- and dropping that test is a deliberate change
// that needs to stay visible.
//
// That rule assumes one character whose other poses are still attached. This room
// has *two* characters: the seated one (pose group B, 48 slots) and the companion
// that `Idle_11` brings in (group E, 41 slots). Both are on stage with visible
// alpha at the same time. Under the reference's rule B wins the count, every one of
// E's 41 slots is filed as scenery, and the consequences are exactly what showed up
// on screen: the companion's hair, torso, neck and ribbons get baked into the
// background still and stay sitting there after the wake has carried her off.
//
// Treating every pose group as character is also what the source material says
// should happen. FINDINGS records keyframe #23 of the reference recording with
// *both characters flashing in the same frame*, each with its own tint -- so the
// companion is meant to leave alongside her, not stay behind.
//
// Parts of a genuinely unshown pose are not a problem: the animation holds them at
// alpha 0, so they draw nothing and contribute nothing to the glow.
inline bool isSceneAttachment(spine::Attachment *att, char /*group*/,
                              const char *slotName = nullptr) {
    if (!att) return true;
    std::string s = attachmentPath(att);
    std::string ls = lower(s), ln = lower(att->getName().buffer());
    if (ls.rfind("bg_", 0) == 0 || ls.rfind("bg/", 0) == 0) return true;
    if (ln.rfind("bg_", 0) == 0 || ln.rfind("bg/", 0) == 0) return true;
    // There used to be a rule here reading "anything named `a_<digit>` is scenery".
    // It was true of the only skeleton it was written against -- the night room's
    // sole `A_` attachment is `A_00_Desk` -- and it is redundant even there, because
    // isStageDressing already removes anything with "desk" in it. In the day room it
    // is a catastrophe: that room names its entire character `A_01_...`, so the rule
    // filed every part of her as background and classify() returned no character
    // slots at all. Removed, and the night room's classification is unchanged by it
    // (`dominant group 'B', character slots 109..347 of 381`, checked both ways).
    //
    // The general lesson, which this file has now learned twice: a rule keyed on a
    // name prefix is a rule about one export. `_base` meaning "ground plate" was the
    // first, and in these assets it is the halo.

    // The pose group comes from the attachment, per the reference's rule -- slot
    // names do not reliably carry the BG_ prefixes, and classifying on them is what
    // once put a full-width backdrop strip inside the character's glow.
    //
    // But exactly one slot in this skeleton breaks the other way. Slot 312 is
    // `B_00_Skirt_Pattern_Original` and its attachment is plain
    // `Skirt_Pattern_Original` -- the group prefix is on the slot and not on the
    // art. With the attachment alone it has no group, falls through to scenery,
    // gets baked into the background, and stays behind when she leaves: a black
    // skirt draped over her chair after the wake has carried her off.
    //
    // So the slot name is a fallback for the group test *only*, and only when the
    // attachment yields nothing. The background and stage-dressing rules above and
    // below still run on the attachment, so this cannot promote scenery.
    char g = partGroup(s);
    if (!g && slotName) g = partGroup(slotName);
    if (!g) return true;
    // A shadow or a glow answers "scenery" here and may be taken back by classify()'s
    // ownership pass, which is the only place that can see the bone. Scenery is the
    // answer to fall back on for an export this build has never been run against: one
    // left lying in an empty room is a smaller fault than a wall that walks off with
    // her, and it is the fault this code shipped with for a year.
    return isStageDressing(s) || isUnowned(s);
}

// Which slots are her, and where she sits in the draw order.
//
// The second half of that is the part it is easy to miss. Splitting the skeleton
// into "her" and "everything else" is not enough to composite correctly, because
// some of "everything else" belongs *in front of* her -- the desk she is sitting
// at. The reference implementation handles this with a draw-order split around the
// last character slot, and so does this: everything after `maxIdx` is drawn over
// her, whatever it is.
//
// Recomputed per frame, because the visible pose group changes with the animation.
struct Classification {
    std::vector<bool> isChar;
    int maxIdx = -1, minIdx = -1;
    char group = 0;
};

// The fourth naming rule to break, and the last one this file will write.
//
// The day room's distant companion has two slots -- `R_Ribbon_Pattern_01` and
// `L_Ribbon _Pattern_01` -- whose names carry no group and whose art is `BGF/...`,
// which is neither `BG_` nor `BG/` and so survives the background test. Every other
// part of her is `Black00_...` and classifies correctly. So she was removed from the
// still and her two hair ribbons were not: two white strips hanging in the sky
// outside the window, above an empty chair, baked into the lock-screen wallpaper.
// Reported against a shipped build.
//
// Names have now been wrong four times (`_base` as a ground plate, the A..F letter
// range, `a_<digit>` as scenery, and this), and the comment at the top of this file
// has twice said what the answer is: **a rule about a name is a rule about one
// artist's habit**. So the last word is not a name at all.
//
// A ribbon on somebody's head is bound to a bone on their head. `R_Ribbon_Pattern_01`
// hangs off `Black00_F_Ribbon`, which is a bone the character slot `Black00_F_Ribbon`
// is already bound to; the room's real scenery hangs off `BG <- All_Layer`. That is
// the difference, it is in the skeleton rather than in a string, and it survives
// whatever the next export decides to call things.
//
// Two guards, because a closure over a hierarchy is one shared bone away from
// swallowing the whole room:
//
//   * the root is never a character bone -- everything descends from it;
//   * a bone that a *scenery* slot also uses is never a character bone. `BG` is the
//     case that matters: were one character part ever bound there, without this the
//     entire classroom would be promoted with it.
//
// And the promotion cannot reach past the two rules that were already right: art
// under `BG_`/`BG/` and anything isStageDressing names stays scenery, so the desk
// she leans on does not leave with her.
inline Classification classify(spine::Skeleton &sk) {
    Classification c;
    c.group = dominantGroup(sk);
    const size_t n = sk.getSlots().size();
    c.isChar.resize(n);
    for (size_t i = 0; i < n; i++) {
        spine::Slot *slot = sk.getSlots()[i];
        c.isChar[i] = !isSceneAttachment(slot->getAttachment(), c.group,
                                         slot->getData().getName().buffer());
    }

    // Which bones each side of the partition is bound to.
    const size_t nb = sk.getBones().size();
    std::vector<bool> charBone(nb, false), sceneBone(nb, false);
    for (size_t i = 0; i < n; i++) {
        spine::Slot *slot = sk.getSlots()[i];
        if (!slot->getAttachment()) continue;      // a slot with nothing in it is nobody's
        // Nor is an unowned one. All three of the day room's shadows hang off
        // `Actor_00`, and `C_00_Light` hangs off the night room's, so counting them
        // as scenery here would mark those characters' own root bones as the room's
        // -- and the pass below, which asks exactly that question, would then agree
        // with the answer it was trying to check.
        if (isUnowned(attachmentPath(slot->getAttachment()))) continue;
        const int b = slot->getBone().getData().getIndex();
        if (b < 0 || (size_t)b >= nb) continue;
        (c.isChar[i] ? charBone : sceneBone)[b] = true;
    }
    if (nb) charBone[0] = false;                   // the root belongs to everything

    auto stillScenery = [&](spine::Attachment *att) {
        if (!att) return true;
        const std::string path = attachmentPath(att);
        if (isStageDressing(path) || isUnowned(path)) return true;
        const std::string ls = lower(path), ln = lower(att->getName().buffer());
        return ls.rfind("bg_", 0) == 0 || ls.rfind("bg/", 0) == 0 ||
               ln.rfind("bg_", 0) == 0 || ln.rfind("bg/", 0) == 0;
    };

    // A promoted slot's own bone becomes a character bone, so a chain of them --
    // ribbon on a ribbon -- resolves. Bounded by the slot count: each pass promotes
    // at least one slot or stops.
    for (bool again = true; again; ) {
        again = false;
        for (size_t i = 0; i < n; i++) {
            if (c.isChar[i]) continue;
            spine::Slot *slot = sk.getSlots()[i];
            if (stillScenery(slot->getAttachment())) continue;
            for (spine::Bone *b = slot->getBone().getParent(); b; b = b->getParent()) {
                const int bi = b->getData().getIndex();
                if (bi < 0 || (size_t)bi >= nb) break;
                if (!charBone[bi] || sceneBone[bi]) continue;
                c.isChar[i] = true;
                const int own = slot->getBone().getData().getIndex();
                if (own >= 0 && (size_t)own < nb && own != 0) charBone[own] = true;
                again = true;
                break;
            }
        }
    }

    // ------------------------------------------- whose shadow, whose glow is it
    //
    // The ancestor rule above cannot answer this one. `A_00_Shadow_00` is bound
    // *directly* to `Actor_00`, and `Actor_00` is the character's own root bone --
    // no slot of hers is bound to it, they are all on `A_00_Hip` and below. Walking
    // up from the shadow therefore leaves her hierarchy on the first step and lands
    // on `All_Layer`, which is above the whole room. `C_00_Light` and `D_00_Light`
    // sit exactly the same way on the night room's.
    //
    // The relation that does hold is the other direction: **it hangs off the bone the
    // character hangs off.** Which needs a guard, because `All_Layer` and the root
    // are above her too, and "anything of hers below this bone" would promote the
    // classroom. `Actor_00` carries her and nothing else; `All_Layer` carries `BG`,
    // and `BG` is where the walls and the floor hang.
    //
    // So, from the slot's own bone upwards: the first bone with any of her under it
    // owns it, and the room under a bone ends the walk. Anything that reaches the
    // root without meeting either stays scenery -- which is what keeps the floor
    // ripple, `BG_Waterlight_01` and `BGF/Black_Waterlight_01`, in the room: they are
    // on `BG`, and the walk ends before it starts. Everything else in these four
    // skeletons resolves in one step or none.
    //
    // This does not feed back into `charBone`. A shadow and a glow are leaves --
    // nothing hangs off one -- so there is no chain to resolve, and keeping the
    // promotion out of the map means one mis-read slot cannot carry a bone, and the
    // room under it, along with it.
    if (nb) {
        // What the room hangs off, as opposed to what merely got filed as scenery.
        //
        // `sceneBone` is the wrong map for this and using it promoted **nothing at
        // all** on the first attempt: the chair each seated character sits on --
        // `Black01_chair_07` on `Back_Actor_hip`, `B_00_B_chair_chr` on `Actor_01` --
        // hangs off her hip, because a chair a character animates with is parented to
        // her. So "some scenery is under this bone" is true of nearly every bone
        // either character owns, and every shadow in both rooms stayed put.
        //
        // What is actually structural is scenery with no pose group at all, or drawn
        // from `BG_`/`BG/` art: `Black_class_room`, `BG_floor`, `sea`, `BG_class_room`
        // -- the walls and the floor. Those hang where the room hangs, and there are
        // several on `BG` in both skeletons, which is the bone that has to stop the
        // walk.
        //
        // Unowned slots are excluded from this too, and `BG_E_Actor_light` is why:
        // it is `BG_` art bound to a character's hip, so it would seed `underRoom`
        // against its own bone and block itself. The candidates have to stay out of
        // every map until the walk has run.
        auto roomStructure = [&](spine::Attachment *att) {
            if (!att) return false;
            const std::string path = attachmentPath(att);
            if (isUnowned(path)) return false;
            if (partGroup(path) == 0) return true;
            const std::string ls = lower(path), ln = lower(att->getName().buffer());
            return ls.rfind("bg_", 0) == 0 || ls.rfind("bg/", 0) == 0 ||
                   ln.rfind("bg_", 0) == 0 || ln.rfind("bg/", 0) == 0;
        };

        std::vector<bool> underChar(nb, false), underRoom(nb, false);
        auto mark = [&](spine::Bone *from, std::vector<bool> &m) {
            for (spine::Bone *b = from; b; b = b->getParent()) {
                const int j = b->getData().getIndex();
                if (j < 0 || (size_t)j >= nb) break;
                m[j] = true;
            }
        };
        for (size_t bi = 0; bi < nb; bi++)
            if (charBone[bi]) mark(sk.getBones()[bi], underChar);
        for (size_t i = 0; i < n; i++) {
            if (c.isChar[i]) continue;
            spine::Slot *slot = sk.getSlots()[i];
            if (!slot->getAttachment()) continue;
            if (!roomStructure(slot->getAttachment())) continue;
            mark(&slot->getBone(), underRoom);
        }

        for (size_t i = 0; i < n; i++) {
            if (c.isChar[i]) continue;
            spine::Slot *slot = sk.getSlots()[i];
            if (!slot->getAttachment()) continue;
            if (!isUnowned(attachmentPath(slot->getAttachment()))) continue;
            for (spine::Bone *b = &slot->getBone(); b; b = b->getParent()) {
                const int bi = b->getData().getIndex();
                if (bi <= 0 || (size_t)bi >= nb) break;   // the root is everyone's
                if (underRoom[bi]) break;                 // the room's
                if (underChar[bi]) { c.isChar[i] = true; break; }
            }
        }
    }

    for (size_t i = 0; i < n; i++)
        if (c.isChar[i]) { c.maxIdx = (int)i; if (c.minIdx < 0) c.minIdx = (int)i; }
    return c;
}

// The contiguous runs of character slots, in draw order.
//
// There is more than one character, and this is what a single under/over split
// gets wrong. Measured on this skeleton: the companion occupies slots 109-147 and
// the seated character 306-347, and `BG_class_room` -- the wall -- is slot **150**.
// The wall is drawn after the companion and before the seated one, so it belongs
// *in front of* the companion and *behind* the other. One global `maxIdx` cannot
// express that: taking the last character slot (347) files the wall as "under" and
// draws both characters over the wall, which is exactly the symptom -- the
// companion's body floating in front of a wall she should be standing behind.
//
// So occlusion is per character: for each run, everything drawn after that run's
// last slot occludes it.
inline std::vector<std::pair<int, int>> characterRuns(const Classification &c) {
    std::vector<std::pair<int, int>> runs;
    int start = -1;
    for (size_t i = 0; i < c.isChar.size(); i++) {
        if (c.isChar[i]) {
            if (start < 0) start = (int)i;
        } else if (start >= 0) {
            runs.emplace_back(start, (int)i - 1);
            start = -1;
        }
    }
    if (start >= 0) runs.emplace_back(start, (int)c.isChar.size() - 1);
    return runs;
}

enum class Pass {
    All,
    CharOnly,     // her
    Under,        // everything up to and including her
    UnderNoChar,  // everything up to her, minus her
    NoChar,       // the whole room, minus her -- the background layer
    Over,         // everything after her: what has to stay in front of her
};

inline bool hiddenInPass(const Classification &c, size_t i, Pass p) {
    switch (p) {
    case Pass::All:         return false;
    case Pass::CharOnly:    return !c.isChar[i];
    case Pass::Under:       return (int)i > c.maxIdx;
    case Pass::UnderNoChar: return (int)i > c.maxIdx || c.isChar[i];
    case Pass::NoChar:      return c.isChar[i];
    case Pass::Over:        return (int)i <= c.maxIdx;
    }
    return false;
}

// ------------------------------------------------------------------ drawing

struct DrawStats {
    size_t batches = 0, triangles = 0;
    float minX = 0, minY = 0, maxX = 0, maxY = 0;
};

inline DrawStats drawSkeleton(sl::Target &target, spine::Skeleton &skeleton,
                              spine::SkeletonRenderer &renderer, const Viewport &vp) {
    const float sx = target.width  / vp.width;
    const float sy = target.height / vp.height;
    const float top = vp.bottom + vp.height;

    DrawStats st;
    st.minX = st.minY = 1e9f; st.maxX = st.maxY = -1e9f;

    std::vector<sl::Vertex> verts;
    for (spine::RenderCommand *cmd = renderer.render(skeleton); cmd; cmd = cmd->next) {
        const sl::Image *tex = static_cast<const sl::Image *>(cmd->texture);
        if (!tex) continue;
        verts.resize(cmd->numVertices);
        for (int i = 0; i < cmd->numVertices; i++) {
            // Spine is y-up, the target is y-down.
            verts[i].x = (cmd->positions[i * 2] - vp.left) * sx;
            verts[i].y = (top - cmd->positions[i * 2 + 1]) * sy;
            verts[i].u = cmd->uvs[i * 2];
            verts[i].v = cmd->uvs[i * 2 + 1];
            const uint32_t c = cmd->colors[i];          // packed ARGB
            verts[i].a = ((c >> 24) & 0xFF) / 255.0f;
            verts[i].r = ((c >> 16) & 0xFF) / 255.0f;
            verts[i].g = ((c >>  8) & 0xFF) / 255.0f;
            verts[i].b = ( c        & 0xFF) / 255.0f;
            if (verts[i].x < st.minX) st.minX = verts[i].x;
            if (verts[i].x > st.maxX) st.maxX = verts[i].x;
            if (verts[i].y < st.minY) st.minY = verts[i].y;
            if (verts[i].y > st.maxY) st.maxY = verts[i].y;
        }
        sl::TextureView view{ tex->rgba.data(), tex->width, tex->height };
        sl::drawTriangles(target, view, verts.data(), cmd->indices,
                          (size_t)cmd->numIndices, toBlend(cmd->blendMode));
        st.batches++;
        st.triangles += (size_t)cmd->numIndices / 3;
    }
    return st;
}

// Renders a subset of the skeleton by muting the rest.
//
// Alpha 0 makes the rasteriser skip the pixel outright, and unlike detaching the
// attachment it does not disturb deform timelines -- which matters because both
// passes run inside a single posed frame.
inline DrawStats drawPass(sl::Target &target, spine::Skeleton &sk,
                          spine::SkeletonRenderer &r, const Viewport &vp, Pass p) {
    const Classification c = classify(sk);
    std::vector<float> saved(sk.getSlots().size());
    for (size_t i = 0; i < sk.getSlots().size(); i++) {
        spine::Slot *s = sk.getSlots()[i];
        saved[i] = s->getColor().a;
        if (hiddenInPass(c, i, p)) s->getColor().a = 0.0f;
    }
    DrawStats st = drawSkeleton(target, sk, r, vp);
    for (size_t i = 0; i < sk.getSlots().size(); i++)
        sk.getSlots()[i]->getColor().a = saved[i];
    return st;
}

// The room half is `NoChar`, not `UnderNoChar`, and the difference is the whole
// desk in front of the character.
//
// `UnderNoChar` also drops everything drawn *after* the last character slot, which
// is how the two halves were originally meant to fit together: the background
// carried what is behind her, the overlay redrew the scenery in front of her on
// top. That second half no longer exists -- the overlay sits above LogonUI, so
// anything it draws lands on the password box, and drawing the room's foreground
// there was reverted for exactly that reason.
//
// Which left that scenery in neither layer. Measured on this skeleton: the desk
// the character sits at, the chairs beside her and the desks around the companion are all
// after slot 347, so the baked background had a desk-shaped hole with only the
// legs left standing, and the composite showed her sitting at a desk that was not
// there.
//
// The background is underneath everything, so it can hold the whole room in the
// skeleton's own draw order. Occlusion is then the overlay's job alone, and it
// already does it the only way it can: by cutting the character's alpha where the
// room draws in front of her, so the background's desk shows through opaque.
inline DrawStats drawFiltered(sl::Target &target, spine::Skeleton &sk,
                              spine::SkeletonRenderer &r, const Viewport &vp,
                              bool wantCharacter) {
    return drawPass(target, sk, r, vp, wantCharacter ? Pass::CharOnly : Pass::NoChar);
}

// Declared here and defined below, where each belongs beside the rule it serves.
// The probe reads them, and the probe is written at the point a reader first meets
// the classification rather than after everything that uses it.
inline bool animationSlots(spine::SkeletonData &data, const char *animName,
                           std::vector<bool> &out);
inline bool characterWorldBounds(spine::Skeleton &sk, const Classification &c,
                                 float &x0, float &y0, float &x1, float &y1,
                                 const std::vector<bool> *only);
inline bool faceWorldBounds(spine::Skeleton &sk, const Classification &c,
                            float &x0, float &y0, float &x1, float &y1,
                            const std::vector<bool> *only);

// Prints how every slot was classified. Exists because "some of her clothing stays
// behind when she leaves" is a classification bug, and the only way to find which
// rule let a part through is to see the rules' verdicts next to the names.
inline void describeClassification(spine::Skeleton &sk,
                                   int (*out)(const char *, ...),
                                   const Viewport *vp = nullptr,
                                   int W = 0, int H = 0,
                                   const char *companionAnim = nullptr) {
    const Classification c = classify(sk);

    // Where each slot lands on screen. Names alone were not enough: a stray halo
    // left floating in the window had to be identified by position, because
    // nothing in its name said "halo".
    std::vector<float> bx0, by0, bx1, by1;
    if (vp && W > 0 && H > 0) {
        const float sx = W / vp->width, sy = H / vp->height, top = vp->bottom + vp->height;
        bx0.assign(sk.getSlots().size(), 1e9f); by0.assign(sk.getSlots().size(), 1e9f);
        bx1.assign(sk.getSlots().size(), -1e9f); by1.assign(sk.getSlots().size(), -1e9f);
        spine::Vector<float> v;
        for (size_t i = 0; i < sk.getSlots().size(); i++) {
            spine::Slot *s = sk.getSlots()[i];
            spine::Attachment *att = s->getAttachment();
            int n = 0;
            if (auto *r = dynamic_cast<spine::RegionAttachment *>(att)) {
                v.setSize(8, 0); r->computeWorldVertices(*s, v, 0, 2); n = 4;
            } else if (auto *m = dynamic_cast<spine::MeshAttachment *>(att)) {
                n = (int)m->getWorldVerticesLength() / 2;
                v.setSize(n * 2, 0); m->computeWorldVertices(*s, 0, n * 2, v, 0, 2);
            } else continue;
            for (int k = 0; k < n; k++) {
                const float px = (v[k * 2] - vp->left) * sx;
                const float py = (top - v[k * 2 + 1]) * sy;
                bx0[i] = std::min(bx0[i], px); bx1[i] = std::max(bx1[i], px);
                by0[i] = std::min(by0[i], py); by1[i] = std::max(by1[i], py);
            }
        }
    }
    // A prop, told from a person without asking what it is called.
    //
    // The flowerpot is the case this exists for, and the name rule that removes it
    // (`isStageDressing`) is a rule about one artist's habit -- the fifth in this
    // file. This is the half that is not: walk up from a character slot until the
    // bones start carrying the room's own art as well, and count the character
    // slots that came with you. A person brings twenty-six to forty. A prop with a
    // group prefix brings itself, and nothing else is ever bound anywhere near it.
    //
    // Measured rather than reasoned about, by taking `pot` back out of
    // `isStageDressing` and running all nine scenes: this column then reads
    // `G_00_Pot_Night` in the five night scenes and `A_03_Pot` in the four day ones,
    // and nothing else anywhere. With the word back in, it is empty in all nine --
    // which is what it should say about a room whose every character slot belongs
    // to somebody.
    //
    // Printed rather than acted on. A rule that silently reclassified on this would
    // be a fourth way for a character to vanish from the wallpaper, and this file's
    // history is that the rules are wrong and the sweep is what catches them.
    std::vector<bool> alone(sk.getSlots().size(), false);
    {
        const size_t nb = sk.getBones().size();
        std::vector<int> charN(nb, 0), sceneN(nb, 0);
        for (size_t i = 0; i < sk.getSlots().size(); i++) {
            spine::Slot *s = sk.getSlots()[i];
            if (!s->getAttachment()) continue;
            for (spine::Bone *b = &s->getBone(); b; b = b->getParent()) {
                const int bi = b->getData().getIndex();
                if (bi < 0 || (size_t)bi >= nb) break;
                (i < c.isChar.size() && c.isChar[i] ? charN : sceneN)[bi]++;
            }
        }
        for (size_t i = 0; i < sk.getSlots().size(); i++) {
            if (i >= c.isChar.size() || !c.isChar[i]) continue;
            spine::Attachment *att = sk.getSlots()[i]->getAttachment();
            if (!att) continue;
            // A shadow or a glow is one slot on a bone of its own by nature -- that
            // is the shape R49's ownership pass exists to rescue -- so it is never
            // a prop and asking would flag six of them.
            if (isUnowned(attachmentPath(att))) continue;
            // Her own bone counts even where the room hangs something off it too --
            // the day companion's chair is bound to her hip, and the night pot
            // shares `Actor_04` with the desk it stands on. Above that bone the
            // walk stops at the first one the room is also on, and it stops
            // *before* counting it: `All_Layer` carries everybody, and reading it
            // would say every prop in the building has a body.
            spine::Bone &own = sk.getSlots()[i]->getBone();
            const int oi = own.getData().getIndex();
            int group = (oi >= 0 && (size_t)oi < nb) ? charN[oi] : 1;
            for (spine::Bone *b = own.getParent(); b; b = b->getParent()) {
                const int bi = b->getData().getIndex();
                if (bi < 0 || (size_t)bi >= nb) break;
                if (sceneN[bi]) break;      // out of her and into the room
                if (charN[bi] > group) group = charN[bi];
            }
            alone[i] = group <= 1;
        }
    }

    // And which of them the companion animation moves, when the scene has one.
    std::vector<bool> comp;
    const bool haveComp = companionAnim && *companionAnim &&
                          animationSlots(*sk.getData(), companionAnim, comp);

    out("    dominant group '%c', character slots %d..%d of %d\n",
        c.group ? c.group : '?', c.minIdx, c.maxIdx, (int)sk.getSlots().size());
    out("    %-4s %-30s %-32s %-5s %-6s %-4s %-6s %-5s %-5s %-4s %-28s\n",
        "idx", "slot", "attachment", "group", "alpha", "bl", "dress", "char",
        "alone", "comp", "bone <- parent");
    for (size_t i = 0; i < sk.getSlots().size(); i++) {
        spine::Slot *s = sk.getSlots()[i];
        const std::string path = attachmentPath(s->getAttachment());
        if (path.empty()) continue;
        const char g = partGroup(path);
        char box[48] = "";
        if (!bx0.empty() && bx1[i] > bx0[i])
            std::snprintf(box, sizeof(box), "%.0f,%.0f..%.0f,%.0f",
                          bx0[i], by0[i], bx1[i], by1[i]);
        // Who the slot hangs off. Added after the third naming rule broke: the day
        // room's `R_Ribbon_Pattern_01` carries no group in its name or its art and
        // was filed as scenery, and the only thing on the skeleton that says it is
        // part of a person is the bone it is bound to. A name column cannot show
        // that; this one can.
        char bone[64] = "";
        if (spine::Bone *b = &s->getBone()) {
            const char *pn = b->getParent() ? b->getParent()->getData().getName().buffer() : "-";
            std::snprintf(bone, sizeof(bone), "%s <- %s", b->getData().getName().buffer(), pn);
        }
        // The blend mode, because it decides whether a slot can reach a silhouette
        // at all: a Multiply slot drawn into a cleared target puts nothing there.
        // R49 turned on that question and the answer was no -- all six shadows are
        // normal blend, so moving them to the character side does put them in the
        // exit flash and in the clock cut-out. Which is the coherent behaviour
        // (a shadow that stayed behind after the flash is the bug again), but it
        // is a change to the wake and it was worth knowing rather than assuming.
        const char *bl = "nrm";
        switch (s->getData().getBlendMode()) {
        case spine::BlendMode_Additive: bl = "add"; break;
        case spine::BlendMode_Multiply: bl = "mul"; break;
        case spine::BlendMode_Screen:   bl = "scr"; break;
        default: break;
        }
        out("    %-4d %-30s %-32s %-5c %-6.2f %-4s %-6s %-5s %-5s %-4s %-28s %s\n",
            (int)i, s->getData().getName().buffer(), path.c_str(),
            g ? g : '-', s->getColor().a, bl,
            isStageDressing(path) ? "yes"
                : isShadow(path) ? "shadow" : isGlow(path) ? "light" : "",
            c.isChar[i] ? "CHAR" : "", alone[i] ? "ALONE" : "",
            (haveComp && i < comp.size() && comp[i]) ? "CMP" : "", bone, box);
    }

    // The two boxes the subtitle now chooses between, in the same screen pixels the
    // rows above are in. Three lines, because the anchor *is* these numbers, and
    // adding forty rows up by hand is what nobody did before writing down that the
    // pair was always a tight cluster. R64.
    if (vp && W > 0 && H > 0) {
        const float sx = W / vp->width, sy = H / vp->height, top = vp->bottom + vp->height;
        auto say = [&](const char *who, const std::vector<bool> *mask) {
            float x0, y0, x1, y1;
            if (!characterWorldBounds(sk, c, x0, y0, x1, y1, mask)) {
                out("    %-10s (nobody)\n", who);
                return;
            }
            const float l = (x0 - vp->left) * sx, r = (x1 - vp->left) * sx;
            const float t = (top - y1) * sy, b = (top - y0) * sy;
            const int ax = (int)((l + r) * 0.5f);
            const int ay = (int)(t + (b - t) * subtitle::kAnchorDownFrac);
            out("    %-10s x %.0f..%.0f  y %.0f..%.0f   anchor %d,%d\n",
                who, l, r, t, b, ax, ay);
            // And her face, which the panel is not allowed to cover. Printed beside
            // the anchor rather than somewhere else, because the whole of R64's
            // second half is the two numbers disagreeing: on a companion drawn as a
            // bust the anchor is *inside* this box.
            subtitle::Box face;
            float fx0, fy0, fx1, fy1;
            if (faceWorldBounds(sk, c, fx0, fy0, fx1, fy1, mask)) {
                face.left   = (int)((fx0 - vp->left) * sx);
                face.right  = (int)((fx1 - vp->left) * sx);
                face.top    = (int)((top - fy1) * sy);
                face.bottom = (int)((top - fy0) * sy);
                out("    %-10s  face x %d..%d  y %d..%d%s\n", "",
                    face.left, face.right, face.top, face.bottom,
                    ay < face.bottom ? "   <- THE ANCHOR IS ON HER FACE" : "");
            } else {
                out("    %-10s  face: none on screen -- the panel is not pushed\n", "");
            }

            // And where the panel actually lands, which is the number the report was
            // about and the one this block used to make a reader work out for
            // themselves. One line, which every line the room speaks is; the
            // two-line panel is 15 px taller at 1080p and `regression.exe` case 23
            // checks both, there, against this same data.
            //
            // No cuts, because there are none to hand it: in `Phase::Idle` --
            // which is when the room's own people talk -- `WantCredentialHole()`
            // is false and `ApplyInputRegion` gives Windows nothing, so the
            // rectangles that could move a panel sideways do not exist yet. The
            // same fact is why a face box and a cut can never both be in play.
            //
            // **This is what makes the resolution sweep one command per shape.**
            // Run it at 1366x768 and at 3840x2160 and the panel either clears her
            // face at both or says so here; before this line existed the only way
            // to know was to add the anchor and the panel height up by hand, which
            // is how a fraction of a box got mistaken for a face for a day.
            const subtitle::Solved sol = subtitle::Solve("嗯...", H);
            const subtitle::Placement p = subtitle::Place(
                sol, ax, ay, {0, 0, W, H}, nullptr, 0, face.empty() ? nullptr : &face);
            out("    %-10s  panel %d,%d..%d,%d%s%s%s\n", "",
                p.panel.left, p.panel.top, p.panel.right, p.panel.bottom,
                p.visible ? "" : "   <- NOT DRAWN AT ALL",
                p.movedForFace ? "   moved down off her face" : "",
                (!face.empty() && p.panel.intersects(face))
                    ? "   <- STILL ON HER FACE" : "");
        };
        out("    -- where the subtitle hangs --\n");
        say("everybody", nullptr);
        if (haveComp) {
            std::vector<bool> occupant(comp.size());
            for (size_t i = 0; i < comp.size(); i++) occupant[i] = !comp[i];
            say("occupant", &occupant);
            say("companion", &comp);
        }
    }
}

// Which slots an animation moves.
//
// This is how the two people in a room are told apart, and it is the third thing
// tried. They are **not** two art groups: night_5 packs both of them into `F`, and
// day_2's companion is spread over `Black00_`, a bare `R_Ribbon_Pattern_01` and a
// `BGF/` emotion. They are **not** two bone trees reachable by walking upwards:
// every chain meets at `All_Layer`, which the room itself hangs off, so the walk
// either stops too early (`Actor_1_hip` and `Actor_01_foot` are the same person and
// have no common character ancestor) or swallows the classroom. And a name rule is
// what this file has been wrong about four times already.
//
// What they are is two **animations**. The room's occupant is `Idle_%02d` on track
// 1 and the companion is `Idle_11`/`Idle_12` on track 4; `scenes::Entryv` already
// carries which, and the overlay already plays exactly those. So the question is
// put to the companion's own animation, which is the one thing in the export that
// was authored to answer it.
//
// Read off `getPropertyIds` rather than by casting every timeline to the twelve
// concrete classes that carry an index. A spine 4.x property id is
// `(Property << 32) | index`; Deform and Sequence are the two that pack an
// attachment or sequence id into the low half and put the slot index above it.
// Both are handled, because in these exports a deform timeline is often the only
// thing that names a slot at all.
//
// A bone property marks every slot bound to that bone *or to any bone under it*:
// an animation that rotates a hip never mentions the hand, and the hand is still
// hers.
//
// False when there is no such animation -- seven of the nine scenes have no
// companion -- and the caller then has one person and needs no mask.
inline bool animationSlots(spine::SkeletonData &data, const char *animName,
                           std::vector<bool> &out) {
    out.assign(data.getSlots().size(), false);
    if (!animName || !*animName) return false;
    spine::Animation *anim = data.findAnimation(animName);
    if (!anim) return false;

    const long long kBone = spine::Property_Rotate | spine::Property_X |
                            spine::Property_Y | spine::Property_ScaleX |
                            spine::Property_ScaleY | spine::Property_ShearX |
                            spine::Property_ShearY | spine::Property_Inherit;
    const long long kSlot = spine::Property_Rgb | spine::Property_Alpha |
                            spine::Property_Rgb2 | spine::Property_Attachment;
    const long long kPacked = spine::Property_Deform | spine::Property_Sequence;

    const size_t nb = data.getBones().size();
    std::vector<bool> bone(nb, false);
    bool any = false;
    spine::Vector<spine::Timeline *> &tls = anim->getTimelines();
    for (size_t t = 0; t < tls.size(); t++) {
        spine::Vector<spine::PropertyId> &ids = tls[t]->getPropertyIds();
        for (size_t k = 0; k < ids.size(); k++) {
            const long long prop = (long long)(ids[k] >> 32);
            const long long low  = (long long)(ids[k] & 0xFFFFFFFFll);
            const long long slot = (prop & kPacked) ? (low >> 16) : low;
            if (prop & kBone) {
                if (low >= 0 && (size_t)low < nb) { bone[(size_t)low] = true; any = true; }
            } else if (prop & (kSlot | kPacked)) {
                if (slot >= 0 && (size_t)slot < out.size()) {
                    out[(size_t)slot] = true; any = true;
                }
            }
        }
    }
    if (!any) return false;

    for (size_t i = 0; i < data.getSlots().size(); i++) {
        if (out[i]) continue;
        for (spine::BoneData *b = &data.getSlots()[i]->getBoneData(); b; b = b->getParent()) {
            const int bi = b->getIndex();
            if (bi >= 0 && (size_t)bi < nb && bone[(size_t)bi]) { out[i] = true; break; }
        }
    }
    return true;
}

// Where the room's people are, in world coordinates.
//
// The subtitle hangs under whoever is speaking, and in `Phase::Idle` that is
// somebody sitting in the room rather than the character who will later stand in
// the foreground. Anchoring on the foreground camera there puts the panel in an
// empty part of the picture -- reported from a real logon screen, 2026-09-11.
//
// The slots are the ones `classify` already marks, so this inherits R49's ownership
// pass whole: the drop shadows and the additive haloes that were once filed as
// furniture are on the character side now, and a box drawn without them would sit
// slightly high and slightly narrow for no reason anybody could name.
//
// **`only` is how one person is asked for.** Null is everybody, which is what the
// wallpaper and the flash want; `animationSlots` below fills in the mask that picks
// out the companion, and the subtitle asks for whichever of the two is speaking.
//
// It used to be one box for everybody, always, and the reason written here was that
// "in every one of them the pair is a tight cluster -- somebody leaning over
// somebody else, or peeking at them -- so a panel centred on the pair is on both of
// them". **That was never measured and it is false in three of the four scenes it
// was about.** At 1920x1080, speaker's own waist against the box the pair produced:
//
//   night_3   pair 783,516   chr A 706,516   chr B 944,330   -- chr B off by 275,186
//   day_1     pair 379,677   chr B 224,750   chr A 705,516   -- chr A off by 326,161
//   day_2     pair 277,700   chr B 224,750   chr A 616,280   -- chr A off by 339,420
//
// The panel is 545x60 there, so day_2's peeking companion had her line drawn on
// somebody else entirely, and night_3's had hers drawn below the pair on the desk.
// Reported by a user of 1.2, measured 2026-09-11 off `render_still --probe 1`.
//
// night_5 is the one the old sentence was right about -- the artist put both people
// in the one art group `F`, they stand together at 830..1059, and 229 px of pair
// inside a 545 px panel really is one box on both of them. It gets one box now too,
// and for a reason rather than by luck: nothing drives a companion animation in
// that scene, so there is no mask to split it with.
//
// Alpha is respected because `Idle_11` and `Idle_12` are companions who are *not*
// on screen in seven of the nine scenes: their slots still carry attachments, and a
// box that counted them would be anchored on somebody invisible.
// One vertex loop for both questions, because two of them would drift: `faceOnly`
// narrows the same slots to the parts of her that are a face, and everything about
// which slots count and which alpha hides is then answered in one place.
inline bool slotsWorldBounds(spine::Skeleton &sk, const Classification &c,
                             const std::vector<bool> *only, bool faceOnly,
                             float &x0, float &y0, float &x1, float &y1) {
    x0 = y0 = 1e9f; x1 = y1 = -1e9f;
    bool any = false;
    spine::Vector<float> v;
    for (size_t i = 0; i < sk.getSlots().size() && i < c.isChar.size(); i++) {
        if (!c.isChar[i]) continue;
        if (only && (i >= only->size() || !(*only)[i])) continue;
        spine::Slot *s = sk.getSlots()[i];
        if (faceOnly && !isFacePart(s->getData().getName().buffer()) &&
            !isFacePart(attachmentPath(s->getAttachment()))) continue;
        if (s->getColor().a <= 0.004f) continue;
        spine::Attachment *att = s->getAttachment();
        int n = 0;
        if (auto *r = dynamic_cast<spine::RegionAttachment *>(att)) {
            v.setSize(8, 0); r->computeWorldVertices(*s, v, 0, 2); n = 4;
        } else if (auto *m = dynamic_cast<spine::MeshAttachment *>(att)) {
            n = (int)m->getWorldVerticesLength() / 2;
            v.setSize(n * 2, 0); m->computeWorldVertices(*s, 0, n * 2, v, 0, 2);
        } else continue;
        for (int k = 0; k < n; k++) {
            const float wx = v[k * 2], wy = v[k * 2 + 1];
            if (wx < x0) x0 = wx;
            if (wx > x1) x1 = wx;
            if (wy < y0) y0 = wy;
            if (wy > y1) y1 = wy;
            any = true;
        }
    }
    return any && x1 > x0 && y1 > y0;
}

inline bool characterWorldBounds(spine::Skeleton &sk, const Classification &c,
                                 float &x0, float &y0, float &x1, float &y1,
                                 const std::vector<bool> *only = nullptr) {
    return slotsWorldBounds(sk, c, only, false, x0, y0, x1, y1);
}

// Where her face is. False when the export has none on screen -- `night_5`, where
// both of them are looking away -- and the caller then places the panel the way it
// did before faces were measured. See `isFacePart`.
inline bool faceWorldBounds(spine::Skeleton &sk, const Classification &c,
                            float &x0, float &y0, float &x1, float &y1,
                            const std::vector<bool> *only = nullptr) {
    return slotsWorldBounds(sk, c, only, true, x0, y0, x1, y1);
}

// The world box of every triangle the skeleton emits: a guaranteed superset of
// what is visible, useful only as a camera that provably cannot clip.
inline bool geometryWorldBounds(spine::Skeleton &sk, spine::SkeletonRenderer &renderer,
                                float &x0, float &y0, float &x1, float &y1) {
    x0 = y0 = 1e9f; x1 = y1 = -1e9f;
    bool any = false;
    for (spine::RenderCommand *cmd = renderer.render(sk); cmd; cmd = cmd->next) {
        if (!cmd->texture) continue;
        for (int i = 0; i < cmd->numVertices; i++) {
            if (((cmd->colors[i] >> 24) & 0xFF) == 0) continue;
            const float wx = cmd->positions[i * 2], wy = cmd->positions[i * 2 + 1];
            if (wx < x0) x0 = wx;
            if (wx > x1) x1 = wx;
            if (wy < y0) y0 = wy;
            if (wy > y1) y1 = wy;
            any = true;
        }
    }
    return any && x1 > x0 && y1 > y0;
}

// Frames a foreground character: head near the top, the top `visibleFrac` of her
// filling the screen, and everything below that running off the bottom edge.
//
// Cropping her is the point, not a compromise. A figure drawn whole, feet on the
// floor, reads as standing in the room; one that overflows the frame reads as
// standing in front of the camera, which is where this character is meant to be.
// `xFrac` puts her to one side so the centred credential UI stays clear.
//
// The obvious way to measure -- start from some camera, see where she landed,
// correct -- does not converge when the starting camera clips her: a clipped
// measurement is a lower bound, each correction makes her larger, and the
// clipping gets worse. Measuring through the geometry box instead cannot clip by
// construction, so one solve is enough and there is no iteration to diverge.
inline Viewport frameCharacter(sl::Target &scratch, spine::Skeleton &sk,
                               spine::SkeletonRenderer &renderer,
                               float xFrac, float visibleFrac, float topMargin,
                               float *visibleW = nullptr, float *visibleH = nullptr) {
    const int W = scratch.width, H = scratch.height;
    // A zero width is the failure signal, since no usable camera has one. The
    // default-constructed Viewport is the room's real camera, so returning that on
    // failure would silently render the character through the wallpaper's framing
    // rather than reporting that nothing was found.
    Viewport out;
    out.width = out.height = 0.0f;

    float gx0, gy0, gx1, gy1;
    if (!geometryWorldBounds(sk, renderer, gx0, gy0, gx1, gy1)) return out;

    Viewport measure;
    measure.height = (gy1 - gy0) * 1.02f;
    measure.width  = measure.height * W / H;
    if (measure.width < (gx1 - gx0) * 1.02f) {
        measure.width  = (gx1 - gx0) * 1.02f;
        measure.height = measure.width * H / W;
    }
    measure.left   = (gx0 + gx1) * 0.5f - measure.width  * 0.5f;
    measure.bottom = (gy0 + gy1) * 0.5f - measure.height * 0.5f;

    scratch.clear(0.0f, 0.0f, 0.0f, 0.0f);
    drawSkeleton(scratch, sk, renderer, measure);

    int px0 = W, py0 = H, px1 = -1, py1 = -1;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (scratch.rgba[(size_t(y) * W + x) * 4 + 3] > 0.03f) {
                if (x < px0) px0 = x;
                if (x > px1) px1 = x;
                if (y < py0) py0 = y;
                if (y > py1) py1 = y;
            }
    if (px1 < 0) return out;

    const float s    = W / measure.width;                  // px per world unit
    const float top  = measure.bottom + measure.height;
    const float vx0  = measure.left + px0 / s;
    const float vx1  = measure.left + (px1 + 1) / s;
    const float vy1  = top - py0 / s;
    const float vy0  = top - (py1 + 1) / s;

    // Solve so that her head sits `topMargin` down from the top, and the point
    // `visibleFrac` of the way down her body lands exactly on the bottom edge.
    // Everything past that is off-screen, which is what sells the foreground.
    const float charH = vy1 - vy0;
    out.height = visibleFrac * charH / (1.0f - topMargin);
    out.width  = out.height * W / H;
    out.bottom = vy1 - (1.0f - topMargin) * out.height;
    out.left   = (vx0 + vx1) * 0.5f - xFrac * out.width;
    if (visibleW) *visibleW = vx1 - vx0;
    if (visibleH) *visibleH = charH;
    return out;
}

// ------------------------------------------------------------- compositing

inline void compositeOver(sl::Target &dst, const sl::Target &src) {
    for (size_t i = 0; i < dst.rgba.size(); i += 4) {
        float a = src.rgba[i + 3];
        if (a <= 0.0f) continue;
        for (int c = 0; c < 3; c++)
            dst.rgba[i + c] = src.rgba[i + c] * a + dst.rgba[i + c] * (1.0f - a);
        dst.rgba[i + 3] = a + dst.rgba[i + 3] * (1.0f - a);
    }
}

// The scrim Windows lays over the wallpaper before drawing the credential UI,
// measured in docs/stage1-findings.md.
//
// The overlay draws *above* that scrim, so anything it puts into the room -- the
// character reacting on the spot she is about to leave -- has to have the same
// curve applied by hand, or she is visibly brighter than the background she is
// standing in. The foreground character is above everything and gets none of it.
inline void applyLogonDim(sl::Target &t, float k = 0.8203f, float b = -3.36f / 255.0f) {
    for (size_t i = 0; i < t.rgba.size(); i += 4)
        for (int c = 0; c < 3; c++) {
            const float v = t.rgba[i + c] * k + b;
            t.rgba[i + c] = v < 0.0f ? 0.0f : v;
        }
}

} // namespace scene
