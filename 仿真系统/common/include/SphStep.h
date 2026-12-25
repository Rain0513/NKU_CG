#pragma once
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

namespace FluidSimulation {
namespace sph {

// Match the pressure derivative to the acoustic time-step bound.
template<int D> float pressureScale() { return D == 3 ? .009f : 0.012f; }
template<int D> float compressionLimit() { return D == 3 ? 2.4f : 2.45f; }

// updateBlockInfo has sorted the particles. Visit each unordered pair once.
template<int D, class System, class Callback>
void pairs(System& ps, Callback visit)
{
    const int nx = ps.blockNum.x, ny = ps.blockNum.y;
    const int nz = D == 3 ? ps.blockNum[2] : 1;
    for (int b = 0; b < (int)ps.blockExtens.size(); ++b) {
        const auto a = ps.blockExtens[b];
        if (a.x == a.y) continue;
        const int x = b % nx, y = b / nx % ny, z = b / (nx * ny);
        for (int k = z; k <= (std::min)(z + 1, nz - 1); ++k)
        for (int j = (std::max)(0, y - 1); j <= (std::min)(ny - 1, y + 1); ++j)
        for (int i = (std::max)(0, x - 1); i <= (std::min)(nx - 1, x + 1); ++i) {
            const int n = i + nx * (j + ny * k);
            if (n < b) continue;
            const auto c = ps.blockExtens[n];
            for (auto p = a.x; p < a.y; ++p)
            for (auto q = n == b ? p + 1 : c.x; q < c.y; ++q) {
                auto& l = ps.particles[p];
                auto& r = ps.particles[q];
                const auto d = l.position - r.position;
                const float rr = glm::dot(d, d);
                if (rr < ps.supportRadius2) visit(l, r, d, std::sqrt(rr));
            }
        }
    }
}

template<int D, class System, class Vec>
void integrate(System& ps, Vec gravity, float dt, float rho0, float stiffness,
          float exponent, float viscosity, float restitution, float speedLimit)
{
    if (dt <= 0 || rho0 <= 0 || ps.particles.empty()) return;
    const float h = ps.supportRadius, mass = rho0 * ps.particleVolume;
    // Cubic spline with compact support [0,h], including self-density.
    const float norm = (D == 2 ? 40.f / 7.f : 8.f / h) / (3.14159265f * h * h);
    for (auto& p : ps.particles) p.density = mass * norm;
    pairs<D>(ps, [&](auto& a, auto& b, auto, float r) {
        const float q = r / h, t = 1 - q;
        const float w = mass * norm * (q < .5f ? 1 - 6*q*q*(1-q) : 2*t*t*t);
        a.density += w;
        b.density += w;
    });
    for (auto& p : ps.particles) {
        // A truncated kernel at a free surface must not create suction or amplify drag.
        p.density = (std::max)(rho0, p.density);
        // Tait equation, no tensile pressure at the free surface.
        const float ratio = p.density / rho0;
        // Continue linearly at high compression to bound the sound speed.
        const float limit = compressionLimit<D>();
        const float compression = (std::pow((std::min)(ratio, limit), exponent) - 1) / exponent;
        p.pressure = rho0 * stiffness * pressureScale<D>() * (compression +
            (std::max)(0.f, ratio - limit) * std::pow(limit, exponent - 1));
        p.pressDivDens2 = p.pressure / (p.density * p.density);
        p.accleration = gravity;
    }
    pairs<D>(ps, [&](auto& a, auto& b, auto d, float r) {
        const float q = r / h;
        // -W'(r)/r has a finite limit at zero.
        const float grad = norm / (h*h) * (q < .5f ? 12 - 18*q : 6*(1-q)*(1-q)/q);
        // XSPH smoothing damps sub-particle noise in low-viscosity water.
        const float t = 1 - q;
        const float w = norm * (q < .5f ? 1 - 6*q*q*t : 2*t*t*t);
        const float smooth = D == 3 ? 155.f : 0.f;
        const float drag = (4 * viscosity * grad + 2 * smooth * w) / (a.density + b.density);
        // Dissipate approaching relative motion without damping free fall.
        const float approach = (std::min)(0.f, glm::dot(a.velocity - b.velocity, d));
        const float shock = -(D == 3 ? 0.22f : 0.24f) * std::sqrt(stiffness) * h * approach
                            / (rho0 * (r*r + 0.01f*h*h));
        const Vec force = mass * (grad * (a.pressDivDens2 + b.pressDivDens2 + shock) * d
                          + drag * (b.velocity - a.velocity));
        a.accleration += force;
        b.accleration -= force;
    });
    // The block lattice includes padding beyond the visible container.
    const float inset = h - ps.particleDiameter + ps.particleRadius;
    const Vec lo = ps.lowerBound + inset, hi = ps.upperBound - inset;
    for (auto& p : ps.particles) {
        p.velocity += dt * p.accleration;
        const float speed = glm::length(p.velocity);
        if (speed > speedLimit && speed > 0) p.velocity *= speedLimit / speed;
        p.position += dt * p.velocity;
        for (int a = 0; a < D; ++a) {
            if (p.position[a] < lo[a] || p.position[a] > hi[a]) {
                const bool low = p.position[a] < lo[a];
                p.position[a] = low ? lo[a] : hi[a];
                if (low ? p.velocity[a] < 0 : p.velocity[a] > 0)
                    p.velocity[a] *= -restitution;
            }
        }
        p.blockId = ps.getBlockIdByPosition(p.position);
    }
}

template<int D, class System, class Vec>
void step(System& ps, Vec gravity, float dt, float rho0, float stiffness,
          float exponent, float viscosity, float restitution, float speedLimit)
{
    if (dt <= 0 || ps.particles.empty()) return;
    speedLimit = (std::max)(0.f, speedLimit);
    restitution = glm::clamp(restitution, 0.f, 1.f);
    // Acoustic and viscous stability restrictions apply within each UI step.
    const float h = ps.supportRadius;
    const float c = std::sqrt(stiffness * pressureScale<D>() * std::pow(compressionLimit<D>(), exponent - 1));
    const int parts = (std::max)(1, int(std::ceil(dt * (c + speedLimit) / (.35f*h)
                                            + dt * viscosity / (.125f*h*h))));
    for (int i = 0; i < parts; ++i) {
        if (i) ps.updateBlockInfo();
        integrate<D>(ps, gravity, dt/parts, rho0, stiffness, exponent,
                     viscosity, restitution, speedLimit);
    }
}
}
}
