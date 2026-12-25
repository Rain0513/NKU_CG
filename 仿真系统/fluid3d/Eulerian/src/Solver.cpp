#include "fluid3d/Eulerian/include/Solver.h"
#include "Configure.h"
#include "SmokeStep.h"

namespace FluidSimulation {
namespace Eulerian3d {
Solver::Solver(MACGrid3d& grid) : mGrid(grid) { mGrid.reset(); }

void Solver::solve()
{
    using namespace Eulerian3dPara;
    auto& g = mGrid;
    smoke::Step<3> step(glm::ivec3(g.dim[0], g.dim[1], g.dim[2]));
    step.run(dt, g.cellSize, airDensity, ambientTemp, boussinesqAlpha, boussinesqBeta,
        [&](int x, int y, int z, glm::vec3& v, double& d, double& t) {
            if (g.mSolid(x,y,z)) return false;
            d = g.mD(x,y,z);
            t = g.mT(x,y,z);
            v = glm::vec3(g.mU(x,y,z), g.mV(x,y,z), g.mW(x,y,z));
            return true;
        },
        [&](int x, int y, int z, glm::dvec3 v, double d, double t) {
            g.mD(x,y,z) = d;
            g.mT(x,y,z) = t;
            g.mU(x,y,z) = v.x;
            g.mV(x,y,z) = v.y;
            g.mW(x,y,z) = v.z;
            if (x+1 == g.dim[0]) g.mU(x+1,y,z) = 0;
            if (y+1 == g.dim[1]) g.mV(x,y+1,z) = 0;
            if (z+1 == g.dim[2]) g.mW(x,y,z+1) = 0;
        });
}
}
}
