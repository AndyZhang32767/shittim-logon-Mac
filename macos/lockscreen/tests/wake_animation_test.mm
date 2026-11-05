#include "engine.h"
#include "spine_io.h"
#include <cassert>
#include <iostream>

spine::SpineExtension *spine::getDefaultExtension() { return new sl::FileExtension(); }

// Render only the primary character, excluding the room and companion. This
// catches the missing body even though a full room frame remains mostly opaque.
static int characterPixels(engine::Scene &s) {
    auto classification = scene::classify(*s.skeleton);
    std::vector<bool> companion;
    if (auto *track = s.state->getCurrent(4))
        if (auto *animation = track->getAnimation())
            scene::animationSlots(*s.data, animation->getName().buffer(), companion);
    auto &slots = s.skeleton->getSlots();
    std::vector<float> alpha;
    for (size_t i=0; i<slots.size(); ++i) {
        alpha.push_back(slots[i]->getColor().a);
        if (!classification.isChar[i] || (i<companion.size() && companion[i]))
            slots[i]->getColor().a=0;
    }
    sl::Target target;
    target.resize(640,360);
    target.clear(0,0,0,0);
    scene::drawSkeleton(target,*s.skeleton,s.renderer,scene::roomViewport(640,360));
    for (size_t i=0; i<slots.size(); ++i) slots[i]->getColor().a=alpha[i];
    int pixels=0;
    for (size_t i=3; i<target.rgba.size(); i+=4) pixels+=target.rgba[i]>.03f;
    return pixels;
}

int main(int argc,char **argv) {
    assert(argc==2);
    std::vector<std::unique_ptr<engine::Scene>> keep;
    for (const char *name : {"day_1","day_2","day_3","day_4","night_1","night_2","night_3","night_4","night_5"}) {
        auto s=std::make_unique<engine::Scene>(argv[1],scenes::Resolve(name),3);
        auto *idle=s->state->getCurrent(1)->getAnimation();
        int before=characterPixels(*s);
        assert(before>0);
        assert(s->playWakeAnimation());
        auto *wake=s->state->getCurrent(2)->getAnimation();
        int minimum=before;
        for (int i=0;i<12;++i) {
            s->advance(1.f/60);
            minimum=std::min(minimum,characterPixels(*s));
        }
        int after=characterPixels(*s);
        assert(s->state->getCurrent(1)->getAnimation()==idle);
        std::cout << name << " primary pixels before=" << before << " wake=" << after << '\n';
        assert(after>before*.5);
        // The minimum on-screen reaction is .6 seconds plus the .25-second
        // hold. Some exported Touch_A clips hide actors at their very end;
        // the room has already yielded to the foreground before that exit.
        float t=.2f;
        for (;t<.85f;t+=1.f/60) {
            s->advance(1.f/60);
            minimum=std::min(minimum,characterPixels(*s));
        }
        std::cout << name << " minimum visible pixels through reaction=" << minimum << '\n';
        assert(minimum>before*.5);
        for (;t<wake->getDuration()+.3f;t+=1.f/60) s->advance(1.f/60);
        assert(s->state->getCurrent(2)==nullptr);
        assert(characterPixels(*s)>before*.5);
        keep.push_back(std::move(s));
    }
    std::cout << "PASS all nine wake overlays preserve character bodies and clean up\n";
}
