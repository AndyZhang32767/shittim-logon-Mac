#include "OriginalParticles.h"
#include <cassert>
#include <cstdio>
int main() {
    original_fx::Particles p;
    p.update(0,1920,1080);
    assert(p.items.size()==14);
    // The original Mulberry32 stream and spawn order must survive the port.
    const auto first=p.items[0];
    assert(std::abs(first.x-1848.45068f)<.001f);
    assert(std::abs(first.y-163.295929f)<.001f);
    assert(std::abs(first.vx-(-15.221035f))<.0001f);
    assert(std::abs(first.vy-42.8898201f)<.0001f);
    assert(std::abs(first.angle-3.88421059f)<.00001f);
    assert(std::abs(first.tilt-3.91055632f)<.00001f);
    assert(first.color==2);
    for (int i=0;i<60*60;++i) {
        p.update(1.f/60,1920,1080);
        assert(p.items.size()<=30);
        for(const auto &q:p.items) {
            assert(std::isfinite(q.x) && std::isfinite(q.y));
            assert(q.age<q.lifetime);
            assert(q.size>=.4f && q.size<=2.4f);
            assert(original_fx::Particles::alpha(q)>=0 && original_fx::Particles::alpha(q)<=.8f);
            assert(original_fx::Particles::squash(q)>=.14999f && original_fx::Particles::squash(q)<=1);
        }
    }
    p.reset();p.update(0,1920,1080);
    assert(p.items[0].x==first.x && p.items[0].tilt==first.tilt);
    auto q=first;q.age=0;assert(original_fx::Particles::alpha(q)==0);
    q.age=.5f;assert(std::abs(original_fx::Particles::alpha(q)-.8f)<.00001f);
    q.age=q.lifetime;assert(original_fx::Particles::alpha(q)==0);
    q.tilt=0;assert(original_fx::Particles::squash(q)==1);
    q.tilt=1.570796327f;assert(std::abs(original_fx::Particles::squash(q)-.15f)<.00001f);
    puts("PASS original particle lifecycle, determinism, bounds, fade, simulated flip");
}
