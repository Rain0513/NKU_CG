#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <glm/glm.hpp>

namespace FluidSimulation {

struct FountainSettings {
    bool enabled;
    float rate;
    float speed;
    float lifetime;
    std::size_t capacity;
    float spread; // Horizontal to vertical velocity ratio at nozzle edge.
};

template<int D>
class FountainEmitter {
public:
    void reset(const FountainSettings& settings) {
        config = settings;
        credit = 0;
        lane = 0;
        emitted = 0;
        retired = 0;
        rng.seed(42);
    }

    bool enabled() const { return config.enabled; }
    std::size_t emittedCount() const { return emitted; }
    std::size_t retiredCount() const { return retired; }

    template<class System>
    void advance(System& ps, float dt, float density) {
        if (!enabled() || !(dt > 0) || !std::isfinite(dt)) return;

        auto& particles = ps.particles;
        const auto before = particles.size();
        particles.erase(std::remove_if(particles.begin(), particles.end(), [dt](auto& p) {
            if (p.remainingLife < 0) return false; // Static fluid block.
            p.remainingLife -= dt;
            return p.remainingLife <= 0;
        }), particles.end());
        retired += before - particles.size();

        const auto available = particles.size() < config.capacity ? config.capacity - particles.size() : 0;
        credit += double(config.rate) * dt;
        const double due = std::floor(credit);
        credit -= due; // Drop excess emission while full.
        const auto count = std::size_t((std::min)(due, double(available)));
        if (!count) return;

        using Vec = decltype(ps.containerCenter);
        using Particle = typename System::Particle;
        const float spacing = ps.particleDiameter * 1.12f;
        const float padding = ps.supportRadius - ps.particleDiameter + ps.particleRadius;
        const Vec lo = ps.lowerBound + padding, hi = ps.upperBound - padding;
        const float lift = (std::min)(2.5f * ps.particleDiameter, .25f * (hi[D-1] - lo[D-1]));
        for (std::size_t i = 0; i < count; ++i) {
            Particle p{};
            p.position = ps.containerCenter;
            p.position[D-1] = lo[D-1] + lift;
            p.velocity = Vec(0);
            p.velocity[D-1] = config.speed * (1.f + .025f * jitter(rng));

            // Interleave lanes rather than placing a whole row at one point.
            const int offset = D == 2 ? int(lane % 5) - 2 : int(lane % 9) - 4;
            const int x = D == 2 ? offset : (offset + 4) % 3 - 1;
            const int y = (offset + 4) / 3 - 1;
            const float u = x + .15f * jitter(rng);
            p.position.x += spacing * u;
            p.velocity.x = config.spread * config.speed * u / (D == 2 ? 2.f : 1.4142f);
            if (D == 3) {
                const float v = y + .15f * jitter(rng);
                p.position[1] += spacing * v;
                p.velocity[1] = config.spread * config.speed * v / 1.4142f;
            }

            p.position = glm::clamp(p.position, lo, hi);
            p.blockId = ps.getBlockIdByPosition(p.position);
            p.density = density;
            p.remainingLife = config.lifetime * (1.f + .08f * jitter(rng));
            particles.push_back(p);
            ++lane;
            ++emitted;
        }
    }

private:
    FountainSettings config{};
    double credit = 0;
    unsigned lane = 0;
    std::size_t emitted = 0;
    std::size_t retired = 0;
    std::mt19937 rng{42};
    std::uniform_real_distribution<float> jitter{-1.f, 1.f};
};

}

