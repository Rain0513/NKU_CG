#include "fluid3d/Lagrangian/include/Solver.h"
#include "SphStep.h"

namespace FluidSimulation {
namespace Lagrangian3d {
Solver::Solver(ParticleSystem3d& ps) : mPs(ps) {}

void Solver::solve()
{
    using namespace Lagrangian3dPara;
    mPs.fountain.advance(mPs, dt, density);
    mPs.updateBlockInfo();
    sph::step<3>(mPs, glm::vec3(gravityX, gravityY, -gravityZ), dt, density,
                 stiffness, exponent, viscosity, velocityAttenuation, maxVelocity);
}
}
}
