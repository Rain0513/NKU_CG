#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <glm/glm.hpp>

namespace FluidSimulation {
namespace smoke {

// One layer of zero-valued ghost cells makes all pressure stencils local.
// Coordinates are in cells. Face a of cell i is its lower face along axis a.
template<int D>
class Step {
    using Field = std::vector<double>;
    using Point = glm::vec3;
    using Velocity = std::array<Field, D>;
    glm::ivec3 size, stride;
    int count;
    std::vector<unsigned char> fluid;
    std::vector<int> cells;
    Velocity u;
    Field density, temperature;
    float travel;
    int index(int x, int y, int z) const {
        return x + 1 + (y+1)*stride.y + (z+1)*stride.z;
    }
    Point center(int i) const {
        return Point(i % stride.y, i % stride.z / stride.y, i / stride.z) - .5f;
    }
    static Point offset(int axis) {
        Point p(.5f);
        if (axis < D) p[axis] = 0;
        return p;
    }

    // Interpolate face or cell values. Exclude solids from scalar weights.
    double sample(const Field& f, Point p, int axis, double* low = nullptr, double* high = nullptr) const {
        Point hi = Point(size) - 1.f;
        if (axis < D) hi[axis] += 1;
        p = glm::clamp(p - offset(axis), Point(0), hi);
        const glm::ivec3 base(p);
        const int start = index(base.x, base.y, base.z);
        p -= Point(base);
        double sum = 0, weight = 0;
        for (int mask = 0; mask < (1<<D); ++mask) {
            int i = start;
            float w = 1;
            for (int a = 0; a < D; ++a) {
                if (mask & (1<<a)) { i += stride[a]; w *= p[a]; }
                else w *= 1-p[a];
            }
            if (!w || (axis == D && !fluid[i])) continue;
            sum += w * f[i];
            weight += w;
            if (low) {
                *low = (std::min)(*low, f[i]);
                *high = (std::max)(*high, f[i]);
            }
        }
        return weight > 0 ? sum / weight : 0;
    }
    Point velocity(Point p) const {
        Point v(0);
        for (int a = 0; a < D; ++a) v[a] = float(sample(u[a], p, a));
        return v;
    }
    // Stop a characteristic at the first solid, even for a one-cell board.
    Point clip(Point from, Point delta) const {
        const float length = glm::length(delta);
        const int steps = 1 + int(length * 2);
        Point last = from;
        for (int j = 1; j <= steps; ++j) {
            Point p = from + delta * (float(j)/steps);
            if (glm::any(glm::lessThan(p, Point(0))) ||
                glm::any(glm::greaterThanEqual(p, Point(size))) ||
                !fluid[index(int(p.x), int(p.y), int(p.z))]) break;
            last = p;
        }
        return last;
    }
    Point trace(Point p, float time) const {
        Point mid = clip(p, velocity(p) * (-.5f*time));
        return clip(p, velocity(mid) * (-time));
    }

    // Solve the closed-domain Poisson system with IC(0)-preconditioned CG.
    // Missing neighbours impose zero normal velocity on solid walls.
    void project(double scale) {
        Field diagonal(count), inverse(count), rhs(count), pressure(count);
        Field z(count), direction(count), product(count);
        for (int i : cells) {
            double correction = 0;
            for (int a = 0; a < D; ++a) {
                const int s = stride[a];
                diagonal[i] += fluid[i-s] + fluid[i+s];
                rhs[i] += (u[a][i] - u[a][i+s]) / scale;
                correction += inverse[i-s] * inverse[i-s];
            }
            if (diagonal[i] > 0)
                inverse[i] = 1 / std::sqrt((std::max)(diagonal[i] - correction, .25*diagonal[i]));
        }
        double previous = 0;
        for (int iter = 0; iter < 200; ++iter) {
            double residual = 0;
            for (int i : cells) {
                residual = (std::max)(residual, std::abs(rhs[i]));
                double t = rhs[i];
                for (int a = 0; a < D; ++a) {
                    int j = i - stride[a];
                    t += inverse[j] * z[j];
                }
                z[i] = t * inverse[i];
            }
            if (residual * scale < 1e-5) break;
            double rz = 0;
            for (auto it = cells.rbegin(); it != cells.rend(); ++it) {
                int i = *it;
                double t = 0;
                for (int a = 0; a < D; ++a) t += z[i + stride[a]];
                z[i] = (z[i] + t * inverse[i]) * inverse[i];
                rz += rhs[i] * z[i];
            }
            const double beta = iter ? rz / previous : 0;
            for (int i : cells) direction[i] = z[i] + beta * direction[i];
            double denom = 0;
            for (int i : cells) {
                double t = diagonal[i] * direction[i];
                for (int a = 0; a < D; ++a)
                    t -= direction[i-stride[a]] + direction[i+stride[a]];
                product[i] = t;
                denom += t * direction[i];
            }
            if (denom <= 0 || rz <= 0) break;
            const double alpha = rz / denom;
            for (int i : cells) {
                pressure[i] += alpha * direction[i];
                rhs[i] -= alpha * product[i];
            }
            previous = rz;
        }
        for (int i : cells)
            for (int a = 0; a < D; ++a) {
                const int j = i - stride[a];
                if (fluid[j]) u[a][i] -= scale * (pressure[i] - pressure[j]);
            }
    }

    // Limited MacCormack correction reduces diffusion in the narrow plume.
    void advect(Field& field) {
        Field forward(count), lo(count, 1e30), hi(count, -1e30);
        for (int i : cells)
            forward[i] = sample(field, trace(center(i), travel), D, &lo[i], &hi[i]);
        for (int i : cells) {
            double back = sample(forward, trace(center(i), -travel), D);
            double value = forward[i] + .5 * (field[i] - back);
            field[i] = (std::max)(lo[i], (std::min)(hi[i], value));
        }
    }

public:
    explicit Step(glm::ivec3 dims) : size(dims), stride(1, dims.x+2, (dims.x+2)*(dims.y+2)),
        count(stride.z * (dims.z+2)), fluid(count), density(count), temperature(count) {
        for (auto& v : u) v.resize(count);
    }

    template<class Read, class Write>
    void run(float dt, float h, float rho, float ambient, float alpha, float beta,
             Read read, Write write) {
        if (dt <= 0 || h <= 0 || rho <= 0) return;
        travel = dt / h;
        for (int k = 0; k < size.z; ++k)
        for (int j = 0; j < size.y; ++j)
        for (int x = 0; x < size.x; ++x) {
            const int i = index(x,j,k);
            Point v(0);
            if (!read(x,j,k,v,density[i],temperature[i])) continue;
            cells.push_back(i);
            fluid[i] = 1;
            for (int a = 0; a < D; ++a)
                if (fluid[i-stride[a]]) u[a][i] = v[a];
        }
        Velocity next;
        for (auto& v : next) v.resize(count);
        for (int i : cells) {
            for (int a = 0; a < D; ++a) {
                const int j = i - stride[a];
                if (!fluid[j]) continue;
                Point face = center(i);
                face[a] -= .5f;
                next[a][i] = sample(u[a], trace(face, travel), a);
                if (a == D-1) {
                    double buoyancy = beta * (.5*(temperature[i]+temperature[j])-ambient)
                                    - alpha * .5*(density[i]+density[j]);
                    next[a][i] += dt * buoyancy;
                }
            }
        }
        u.swap(next);
        project(travel / rho);
        advect(density);
        advect(temperature);
        for (int k = 0; k < size.z; ++k)
        for (int j = 0; j < size.y; ++j)
        for (int x = 0; x < size.x; ++x) {
            const int i = index(x,j,k);
            glm::dvec3 v(0);
            for (int a = 0; a < D; ++a) v[a] = u[a][i];
            write(x,j,k,v,fluid[i] ? density[i] : 0,fluid[i] ? temperature[i] : ambient);
        }
    }
};
}
}
