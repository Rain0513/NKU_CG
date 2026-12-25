#include "fluid2d/Lagrangian/include/Solver.h"
#include "fluid3d/Lagrangian/include/Solver.h"
#include "fluid2d/Eulerian/include/Solver.h"
#undef FOR_EACH_CELL
#include "fluid3d/Eulerian/include/Solver.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <string>

using namespace FluidSimulation;

void require(bool ok, const char* message)
{
    if (!ok) { std::cerr << message << std::endl; std::exit(1); }
}

template<int D, class System, class Solver, class Blocks>
void particles(System& ps, Solver& solver, const Blocks& blocks, int steps, bool dump)
{
    for (auto& b : blocks) {
        const auto first = ps.particles.size();
        ps.addFluidBlock(b.lowerCorner, b.upperCorner, b.initVel, b.particleSpace);
        const auto added = ps.particles.size() - first;
        require(added > 0, "missing particle block");
        // A uniform offset in [0,1) has variance 1/12. Check each axis
        // separately so a regular lattice in depth cannot pass a 2D check.
        for (int a = 0; a < D; ++a) {
            double sum = 0, sum2 = 0;
            for (auto i = first; i < ps.particles.size(); ++i) {
                const double local = (ps.particles[i].position[a] -
                                      ps.scale * b.lowerCorner[a]) / b.particleSpace;
                const double offset = local - std::floor(local);
                sum += offset;
                sum2 += offset * offset;
            }
            const double mean = sum / added;
            const double variance = sum2 / added - mean * mean;
            require(variance > .06 && variance < .11, "non-uniform particle offsets");
        }
    }
    const auto count = ps.particles.size();
    require(count > 0, "empty particle scene");
    double start = 0;
    for (auto& p : ps.particles) start += p.position[D-1] / double(count);
    for (int i = 1; i <= steps; ++i) {
        solver.solve();
        double height = 0, density = 0;
        for (auto& p : ps.particles) {
            require(p.blockId < ps.blockExtens.size(), "invalid block");
            const float rest = D == 2 ? Lagrangian2dPara::density : Lagrangian3dPara::density;
            require(std::isfinite(p.pressure) && p.density >= rest && glm::length(p.velocity) <= 10.001f, "unstable SPH");
            for (int a = 0; a < D; ++a)
                require(p.position[a] >= ps.lowerBound[a] && p.position[a] <= ps.upperBound[a], "escaped particle");
            height += p.position[D-1] / double(count);
            density += p.density / double(count);
        }
        if (i == steps || i % 100 == 0) {
            std::cout << D << "D SPH " << i << " mean height " << height << " density " << density << std::endl;
            if (dump) {
                std::ofstream out("particles" + std::to_string(D) + "-" + std::to_string(i) + ".txt");
                for (auto& p : ps.particles) {
                    for (int a = 0; a < D; ++a) out << p.position[a] << ' ';
                    out << p.density << '\n';
                }
            }
        }
        if (i == steps) require(height < start && ps.particles.size() == count, "particle drop failed");
    }
}

void smokeChecks(bool dump);

template<int D, class System, class Solver>
void fountain(System& ps, Solver& solver, FountainSettings preset, float dt)
{
    preset.enabled = true;
    ps.fountain.reset(preset);
    solver.solve();
    require(ps.fountain.emittedCount() > 0, "fountain failed to start");
    require(ps.particles.front().velocity[D-1] > 0, "jet points down");
    const float nozzle = ps.particles.front().position[D-1];
    float maxRise = 0;
    bool falling = false;
    for (int step = 1; step < int(2.15f * preset.lifetime / dt); ++step) {
        solver.solve();
        require(ps.particles.size() <= preset.capacity, "particle cap exceeded");
        for (const auto& p : ps.particles) {
            require(p.blockId < ps.blockExtens.size(), "emitter produced invalid block");
            require(p.remainingLife > 0 && std::isfinite(p.pressure), "invalid emitted particle");
            for (int a = 0; a < D; ++a) {
                require(p.position[a] >= ps.lowerBound[a] && p.position[a] <= ps.upperBound[a],
                        "emitted particle escaped container");
            }
            maxRise = (std::max)(maxRise, p.position[D-1] - nozzle);
            falling |= p.velocity[D-1] < -.5f;
        }
    }
    require(maxRise > (D == 2 ? 1.f : .4f) && falling, "fountain did not rise and fall");
    require(ps.fountain.retiredCount() > 0, "expired particles not removed");
    require(ps.fountain.emittedCount() - ps.fountain.retiredCount() == ps.particles.size(),
            "particle lifecycle count mismatch");
    std::cout << D << "D fountain rise " << maxRise << " emitted " << ps.fountain.emittedCount()
              << " retired " << ps.fountain.retiredCount() << std::endl;
    ps.particles.clear();
    preset.capacity = 8;
    ps.fountain.reset(preset);
    require(ps.fountain.emittedCount() == 0 && ps.fountain.retiredCount() == 0, "emitter reset failed");
    for (int i = 0; i < 30; ++i) solver.solve();
    require(ps.particles.size() == preset.capacity, "particle cap failed");
}

void fountainChecks()
{
    Lagrangian2d::ParticleSystem2d p;
    p.setContainerSize(glm::vec2(-1), glm::vec2(1));
    Lagrangian2d::Solver s(p);
    fountain<2>(p, s, Lagrangian2dPara::fountain, Lagrangian2dPara::dt);
    Lagrangian3d::ParticleSystem3d q;
    q.setContainerSize(glm::vec3(0), glm::vec3(1));
    Lagrangian3d::Solver t(q);
    fountain<3>(q, t, Lagrangian3dPara::fountain, Lagrangian3dPara::dt);
}

int main(int argc, char** argv)
{
    const bool dump = argc > 1 && std::string(argv[1]) == "--dump";
    const std::string mode = argc > 2 ? argv[2] : "";
    if (mode.empty() || mode == "fountain") fountainChecks();
    if (mode == "fountain") return 0;
    if (mode.empty() || mode == "smoke") smokeChecks(dump);
    if (mode == "smoke") return 0;
    Lagrangian2d::ParticleSystem2d p;
    p.setContainerSize(glm::vec2(-1), glm::vec2(1));
    Lagrangian2d::Solver s(p);
    particles<2>(p, s, Lagrangian2dPara::fluidBlocks, 1500, dump);
    Lagrangian3d::ParticleSystem3d q;
    q.setContainerSize(glm::vec3(0), glm::vec3(1));
    Lagrangian3d::Solver t(q);
    particles<3>(q, t, Lagrangian3dPara::fluidBlocks, 500, dump);
}

template<class Grid, class Solver, class Access>
void plume(Grid& grid, Solver& solver, std::string scene, int steps, bool dump,
           int nx, int ny, int nz, Access access)
{
    double peak = 0;
    for (int n = 1; n <= steps; ++n) {
        grid.updateSources();
        solver.solve();
        std::ofstream out;
        if (dump && (n % 50 == 0 || n == steps))
            out.open(scene + "-" + std::to_string(n) + ".txt");
        double above = 0;
        for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
            double d, t, div, solid;
            access(x,y,z,d,t,div,solid);
            require(d >= 0 && d <= 1.00001 && std::isfinite(t), "invalid smoke");
            require(!solid || d == 0, "smoke in solid");
            require(std::abs(div) < .001, "velocity projection failed");
            peak = (std::max)(peak, std::abs(div));
            if (nz == 1 ? y > ny/2 : z > nz/2) above += d;
            if (out.is_open()) out << d << '\n';
        }
        if (n == steps) {
            std::cout << scene << " peak divergence " << peak << " upper density sum " << above << std::endl;
            require(above > .01, "plume did not rise");
        }
    }
}

void smokeChecks(bool dump)
{
    for (bool board : {false, true}) {
        Eulerian2dPara::addSolid = board;
        Eulerian2d::MACGrid2d g;
        Eulerian2d::Solver s(g);
        plume(g,s,board ? "board" : "plain",300,dump,g.dim[0],g.dim[1],1,
            [&](int x,int y,int,double& d,double& t,double& div,double& solid) {
                d=g.mD(x,y); t=g.mT(x,y); solid=g.mSolid(x,y);
                div=g.checkDivergence(x,y);
                if (solid) require(g.mU(x,y)==0 && g.mU(x+1,y)==0 &&
                                   g.mV(x,y)==0 && g.mV(x,y+1)==0, "board leak");
            });
    }
    for (int scene = 0; scene < 3; ++scene) {
        Eulerian3dPara::addSolid = scene == 1;
        if (scene == 2) {
            auto& src = Eulerian3dPara::source;
            src[0].position.y = 12;
            src.push_back(src.front());
            src[1].position.y = 24;
        }
        Eulerian3d::MACGrid3d g;
        Eulerian3d::Solver s(g);
        plume(g,s,scene == 0 ? "volume" : scene == 1 ? "cube" : "double",150,dump,
            g.dim[0],g.dim[1],g.dim[2],
            [&](int x,int y,int z,double& d,double& t,double& div,double& solid) {
                d=g.mD(x,y,z); t=g.mT(x,y,z); solid=g.mSolid(x,y,z);
                div=g.checkDivergence(x,y,z);
                if (solid) require(g.mU(x,y,z)==0 && g.mU(x+1,y,z)==0 &&
                                   g.mV(x,y,z)==0 && g.mV(x,y+1,z)==0 &&
                                   g.mW(x,y,z)==0 && g.mW(x,y,z+1)==0, "cube leak");
            });
    }
}

