#include "fluid2d/Lagrangian/include/Solver.h"
#include "SphStep.h"

namespace FluidSimulation {
namespace Lagrangian2d {
Solver::Solver(ParticleSystem2d& ps) : mPs(ps) {}

void Solver::solve()
{
    using namespace Lagrangian2dPara;
    mPs.fountain.advance(mPs, dt, density);
    mPs.updateBlockInfo();
    sph::step<2>(mPs, glm::vec2(gravityX, -gravityY), dt, density,
                 stiffness, exponent, viscosity, velocityAttenuation, maxVelocity);
}
}
}
