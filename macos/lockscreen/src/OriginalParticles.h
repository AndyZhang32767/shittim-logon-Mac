#pragma once
// Recovered from the supplied Windows ARM64 overlay.exe. See docs/original-particles.md.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace original_fx {
struct Particle {
    float x, y, vx, vy, angle, spin, tilt, tiltSpin, size, age, lifetime;
    int color;
};
class Particles {
    uint32_t seed = 0x5eed0004;
    float emission = 0;
    bool initialized = false;
    float random() {
        uint32_t t = (seed += 0x6d2b79f5);
        t = (t ^ (t >> 15)) * (t | 1);
        t ^= t + (t ^ (t >> 7)) * (t | 61);
        return float(t ^ (t >> 14)) * 0x1p-32f;
    }
    void spawn(float w, float h, bool initial) {
        Particle p{};
        const float first = random();
        if (initial) { p.x = first * w; p.y = random() * h; p.age = random() * 0.5f; }
        else {
            switch (int(first * 4) & 3) {
                case 0: p.x = random() * (w + 200) - 100; p.y = -100; break;
                case 1: p.x = w + 100; p.y = random() * (h + 200) - 100; break;
                case 2: p.x = random() * (w + 200) - 100; p.y = h + 100; break;
                default: p.x = -100; p.y = random() * (h + 200) - 100; break;
            }
        }
        p.vx = (random() - 0.5f) * 2 * 45;
        p.vy = (random() - 0.5f) * 2 * 45;
        p.angle = random() * 6.283185482f;
        p.tilt = random() * 6.283185482f;
        p.spin = (random() - 0.5f) * 2 * 1.047197580f;
        p.tiltSpin = (random() - 0.5f) * 2 * 1.047197580f;
        p.size = 0.4f + random() * (2.4f - 0.4f);
        p.lifetime = 4.166666508f + random() * 2.5f;
        p.color = int(random() * 3) % 3;
        items.push_back(p);
    }
public:
    std::vector<Particle> items;
    void reset() { items.clear(); seed = 0x5eed0004; emission = 0; initialized = false; }
    void update(float dt, float w, float h) {
        if (!initialized) {
            initialized = true;
            for (int i = 0; i < 14; ++i) spawn(w, h, true);
        }
        for (size_t i = 0; i < items.size();) {
            auto &p = items[i];
            p.x += p.vx * dt; p.y += p.vy * dt;
            p.angle += p.spin * dt; p.tilt += p.tiltSpin * dt; p.age += dt;
            if (p.x < -200 || p.x > w + 200 || p.y < -200 || p.y > h + 200 || p.age >= p.lifetime) {
                items[i] = items.back(); items.pop_back();
            } else ++i;
        }
        emission += 12 * dt;
        while (emission >= 1) {
            emission -= 1;
            if (items.size() < 30) spawn(w, h, false);
        }
    }
    static float alpha(const Particle &p) {
        return p.age < 0.5f ? p.age / 0.5f * 0.8f
            : std::max(0.0f, (p.lifetime - p.age) / (p.lifetime - 0.5f) * 0.8f);
    }
    static float squash(const Particle &p) { return 1 - (1 - std::abs(std::cos(p.tilt))) * 0.85f; }
};
} // namespace original_fx
