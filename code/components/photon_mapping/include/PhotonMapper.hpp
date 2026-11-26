#pragma once
#include "Camera.hpp"
#include "geometry/SceneGeometry.hpp"
#include "acceleration/KDTree.hpp"
#include "shading/MaterialParameters.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <queue>
#include <random>
#include <string>

namespace PhotonMapping {
using namespace RayTracing;
using Energy = glm::dvec3;
enum class Kind { Direct, Indirect, Caustic };
enum class View { Radiance, Points, Caustics };
enum class Estimator { FixedRadius, KNearest };
struct Settings {
    unsigned int photons=50000, neighbors=80, causticNeighbors=40, seed=20261126;
    float radius=70.f, causticRadius=45.f, pointRadius=2.f, exposure=1.f;
    bool roulette=true, dumpPhotons=false;
    Estimator estimator=Estimator::FixedRadius;
    float pointScale=1e-6f; // Common N*incident-flux display scale, never per-point normalization.
    std::filesystem::path output="photon_mapping_results";
    void validate() const;
    static Settings read(const std::filesystem::path& path);
};
struct Photon {
    Vec3 position, incoming, normal;
    RGB power; // Incident flux BEFORE this surface's reflectance.
    std::uint32_t path=0, bounce=0;
    Kind kind=Kind::Direct;
};
class PhotonMap {
public:
    std::vector<Photon> photons;
    void build();
    std::vector<std::pair<float, std::size_t>> nearest(const Vec3&,const Vec3&,unsigned int,float) const;
    struct Gather { Energy power{0.}; std::uint64_t count=0; };
    Gather withinRadius(const Vec3&,const Vec3&,float) const;
    unsigned int depth() const { return treeDepth; }
private:
    struct Node { std::size_t photon; int left=-1,right=-1,axis=0; };
    std::vector<Node> nodes;
    int root=-1;
    unsigned int treeDepth=0;
    int partition(std::size_t,std::size_t,unsigned int);
    using Heap=std::priority_queue<std::pair<float,std::size_t>>;
    void query(int,const Vec3&,const Vec3&,unsigned int,float,Heap&) const;
    void gather(int,const Vec3&,const Vec3&,float,Gather&) const;
};
struct Statistics {
    Energy theoretical{0.}; // Independent analytic sum: pi * emitter area * Le.
    Energy emitted{0.},absorbed{0.},escaped{0.},truncated{0.},sourceReturn{0.},rouletteAdjustment{0.};
    std::uint64_t stored=0,direct=0,indirect=0,caustic=0,mirrorEvents=0,glassEvents=0,totalInternal=0;
    unsigned int mapDepth=0;
    double buildMs=0.,renderMs=0.;
    Energy residual() const { return emitted-absorbed-escaped-truncated-sourceReturn; }
    double relativeResidual() const;
    double relativeLedgerError() const;
    Energy totalAbsorbed() const { return absorbed+sourceReturn; }
    Energy emissionRelativeError() const;
    Energy globalRelativeError() const; // Theory versus absorption + escape, excludes truncation.
    Energy accountedSignedResidual() const; // Also accounts for depth remainder; retains RR noise.
    Energy truncationFraction() const;
};
class Mapper {
public:
    Mapper(const NRenderer::Scene&,Settings);
    void build();
    std::vector<RGBA> render(View view=View::Radiance);
    const Statistics& statistics() const { return stats; }
    const PhotonMap& photonMap() const { return all; }
    const Settings& settings() const { return options; }
    RGB estimate(const PhotonMap&,const HitRecord&,const RGB&,unsigned int,float) const;
private:
    struct Emitter { Primitive geometry; RGB radiance; float area; };
    const NRenderer::Scene& scene;
    Settings options;
    SceneGeometry geometry;
    Camera camera;
    std::vector<MaterialParameters> materials;
    std::vector<Emitter> emitters;
    std::unique_ptr<Intersector> intersector;
    PhotonMap all,global,caustics;
    Statistics stats;
    mutable QueryStats queries;
    bool ready=false;
    bool closest(const Ray&,HitRecord&,int&) const;
    void tracePhoton(Ray,RGB,std::uint32_t,std::mt19937&);
    RGB traceCamera(const Ray&,unsigned int,View) const;
    RGB directLighting(const HitRecord&,const RGB&) const;
};
void saveBMP(const std::filesystem::path&,const std::vector<RGBA>&,unsigned int,unsigned int);
void saveStatistics(const std::filesystem::path&,const Statistics&,const Settings&,unsigned int depth);
void savePhotons(const std::filesystem::path&,const PhotonMap&);
std::vector<std::string> energyReport(const Statistics&,const Settings&,unsigned int depth);
const char* viewName(View);
}
