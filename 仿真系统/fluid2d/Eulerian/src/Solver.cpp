#include "fluid2d/Eulerian/include/Solver.h"
#include "Configure.h"
#include "SmokeStep.h"

namespace FluidSimulation {
namespace Eulerian2d {
Solver::Solver(MACGrid2d& grid) : mGrid(grid) { mGrid.reset(); }

void Solver::solve()
{
    using namespace Eulerian2dPara;
    auto& g = mGrid;
    smoke::Step<2> step(glm::ivec3(g.dim[0], g.dim[1], 1));
    step.run(dt, g.cellSize, airDensity, ambientTemp, boussinesqAlpha, boussinesqBeta,
        [&](int x, int y, int , glm::vec3& v, double& d, double& t) {
            if (g.mSolid(x,y)) return false;
            d = g.mD(x,y);
            t = g.mT(x,y);
            v = glm::vec3(g.mU(x,y), g.mV(x,y), 0);
            return true;
        },
        [&](int x, int y, int , glm::dvec3 v, double d, double t) {
            g.mD(x,y) = d;
            g.mT(x,y) = t;
            g.mU(x,y) = v.x;
            g.mV(x,y) = v.y;
            if (x+1 == g.dim[0]) g.mU(x+1,y) = 0;
            if (y+1 == g.dim[1]) g.mV(x,y+1) = 0;
        });
}
}
}
