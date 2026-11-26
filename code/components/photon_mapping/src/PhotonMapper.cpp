#include "PhotonMapper.hpp"
#include "shading/Optics.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace PhotonMapping {
namespace {
constexpr float pi=3.14159265358979323846f;
using Clock=std::chrono::steady_clock;
double elapsed(Clock::time_point t) { return std::chrono::duration<double,std::milli>(Clock::now()-t).count(); }
float uniform(std::mt19937& rng) { return std::generate_canonical<float,24>(rng); }
float maximum(const RGB& c) { return std::max({c.r,c.g,c.b}); }
Vec3 cosineDirection(const Vec3& n,std::mt19937& rng) {
    const float u=uniform(rng),phi=2.f*pi*uniform(rng);
    const Vec3 tangent=glm::normalize(glm::cross(std::abs(n.y)<.99f?Vec3(0,1,0):Vec3(1,0,0),n));
    return glm::normalize(std::sqrt(u)*std::cos(phi)*tangent+std::sqrt(u)*std::sin(phi)*glm::cross(n,tangent)+std::sqrt(1.f-u)*n);
}
double maxAbs(Energy x) { return std::max({std::abs(x.x),std::abs(x.y),std::abs(x.z)}); }
float radicalInverse(unsigned int n) {
    float v=0.f,w=.5f; while(n) { v+=float(n&1u)*w; n>>=1; w*=.5f; } return v;
}
bool finite(const RGB& x) { return std::isfinite(x.x)&&std::isfinite(x.y)&&std::isfinite(x.z); }
std::string trim(std::string s) {
    const auto b=s.find_first_not_of(" \t\r\n");
    return b==std::string::npos?"":s.substr(b,s.find_last_not_of(" \t\r\n")-b+1);
}
}
void Settings::validate() const {
    if(photons<1||photons>2000000||neighbors<1||neighbors>4096||causticNeighbors<1||causticNeighbors>4096
       ||!std::isfinite(radius)||radius<=0||!std::isfinite(causticRadius)||causticRadius<=0
       ||!std::isfinite(pointRadius)||pointRadius<=0||!std::isfinite(exposure)||exposure<=0
       ||!std::isfinite(pointScale)||pointScale<=0||output.empty())
        throw std::runtime_error("Invalid photon settings: photons 1..2000000, neighbors 1..4096, finite positive radii/exposure and nonempty output required.");
}
Settings Settings::read(const std::filesystem::path& path) {
    Settings s; std::ifstream f(path);
    if(!f) throw std::runtime_error("Cannot read photon config: "+std::filesystem::absolute(path).string());
    std::string line;
    while(std::getline(f,line)) {
        line=trim(line.substr(0,line.find('#'))); if(line.empty()) continue;
        const auto p=line.find('='); if(p==std::string::npos) throw std::runtime_error("Invalid config line: "+line);
        auto k=trim(line.substr(0,p)),v=trim(line.substr(p+1));
        std::istringstream value(v);
        auto uintValue=[&]() {
            std::uint64_t n=0; if(v.empty()||v.front()=='-'||!(value>>n)||!value.eof()||n>UINT32_MAX) throw std::runtime_error("Invalid integer: "+k); return static_cast<unsigned int>(n);
        };
        auto floatValue=[&]() { float n; if(!(value>>n)||!value.eof()) throw std::runtime_error("Invalid number: "+k); return n; };
        if(k=="photons") s.photons=uintValue();
        else if(k=="neighbors") s.neighbors=uintValue();
        else if(k=="caustic_neighbors") s.causticNeighbors=uintValue();
        else if(k=="seed") s.seed=uintValue();
        else if(k=="radius") s.radius=floatValue();
        else if(k=="caustic_radius") s.causticRadius=floatValue();
        else if(k=="point_radius") s.pointRadius=floatValue();
        else if(k=="point_scale") s.pointScale=floatValue();
        else if(k=="estimator") {
            if(v=="fixed_radius") s.estimator=Estimator::FixedRadius;
            else if(v=="knn") s.estimator=Estimator::KNearest;
            else throw std::runtime_error("estimator must be fixed_radius or knn.");
        }
        else if(k=="exposure") s.exposure=floatValue();
        else if(k=="roulette"||k=="dump_photons") { const auto n=uintValue(); if(n>1) throw std::runtime_error("Boolean must be 0 or 1: "+k); if(k=="roulette") s.roulette=n!=0; else s.dumpPhotons=n!=0; }
        else if(k=="output") s.output=v;
        else throw std::runtime_error("Unknown photon config key: "+k);
    }
    s.validate(); return s;
}
void PhotonMap::build() { nodes.clear(); nodes.reserve(photons.size()); treeDepth=0; root=partition(0,photons.size(),0); }
int PhotonMap::partition(std::size_t begin,std::size_t end,unsigned int d) {
    if(begin==end) return -1;
    treeDepth=std::max(treeDepth,d+1);
    Vec3 low=photons[begin].position,high=low;
    for(auto i=begin+1;i<end;++i) { low=glm::min(low,photons[i].position); high=glm::max(high,photons[i].position); }
    const Vec3 span=high-low; int axis=span.y>span.x?1:0; if(span.z>span[axis]) axis=2;
    const auto middle=begin+(end-begin)/2;
    std::nth_element(photons.begin()+begin,photons.begin()+middle,photons.begin()+end,[axis](const Photon&a,const Photon&b){ return a.position[axis]<b.position[axis]; });
    const int node=static_cast<int>(nodes.size()); nodes.push_back({middle,-1,-1,axis});
    const int left=partition(begin,middle,d+1),right=partition(middle+1,end,d+1);
    nodes[node].left=left; nodes[node].right=right; return node;
}
void PhotonMap::query(int i,const Vec3& x,const Vec3& normal,unsigned int k,float radius2,Heap& heap) const {
    if(i<0) return; const auto& node=nodes[i]; const auto& p=photons[node.photon];
    const Vec3 delta=p.position-x; const float d2=glm::dot(delta,delta),split=x[node.axis]-p.position[node.axis];
    // Surface orientation and tangent slab reject photons through thin walls.
    if(d2<=radius2&&glm::dot(normal,p.normal)>.8f&&glm::dot(normal,p.incoming)<0.f
       &&std::abs(glm::dot(delta,normal))<=std::max(.01f,.1f*std::sqrt(radius2))) {
        if(heap.size()<k) heap.push({d2,node.photon});
        else if(d2<heap.top().first) { heap.pop(); heap.push({d2,node.photon}); }
    }
    const int near=split<0?node.left:node.right,far=split<0?node.right:node.left;
    query(near,x,normal,k,radius2,heap);
    const float limit=heap.size()==k?heap.top().first:radius2;
    if(split*split<=limit) query(far,x,normal,k,radius2,heap);
}
std::vector<std::pair<float,std::size_t>> PhotonMap::nearest(const Vec3& p,const Vec3& n,unsigned int k,float radius) const {
    if(k==0||!std::isfinite(radius)||radius<=0) throw std::runtime_error("Invalid photon query.");
    Heap heap; query(root,p,n,k,radius*radius,heap);
    std::vector<std::pair<float,std::size_t>> result(heap.size());
    for(auto i=result.size();i>0;--i) { result[i-1]=heap.top(); heap.pop(); } return result;
}
void PhotonMap::gather(int i,const Vec3& x,const Vec3& normal,float radius2,Gather& result) const {
    if(i<0) return;
    const auto& node=nodes[i];const auto& p=photons[node.photon];
    const Vec3 delta=p.position-x;const float d2=glm::dot(delta,delta);
    if(d2<=radius2&&glm::dot(normal,p.normal)>.8f&&glm::dot(normal,p.incoming)<0.f
       &&std::abs(glm::dot(delta,normal))<=std::max(.01f,.1f*std::sqrt(radius2))) {
        result.power+=Energy(p.power);++result.count;
    }
    const float split=x[node.axis]-p.position[node.axis];
    gather(split<0?node.left:node.right,x,normal,radius2,result);
    if(split*split<=radius2) gather(split<0?node.right:node.left,x,normal,radius2,result);
}
PhotonMap::Gather PhotonMap::withinRadius(const Vec3& p,const Vec3& n,float radius) const {
    if(!std::isfinite(radius)||radius<=0) throw std::runtime_error("Invalid photon gather radius.");
    Gather result;gather(root,p,n,radius*radius,result);return result;
}
double Statistics::relativeResidual() const { return maxAbs(residual())/std::max(1e-20,maxAbs(emitted)); }
double Statistics::relativeLedgerError() const { return maxAbs(residual()+rouletteAdjustment)/std::max(1e-20,maxAbs(emitted)); }
namespace {
Energy relativeToTheory(const Energy& numerator,const Energy& theoretical) {
    Energy result;
    for(int c=0;c<3;++c) result[c]=theoretical[c]>0.?numerator[c]/theoretical[c]:
        (numerator[c]==0.?0.:std::copysign(std::numeric_limits<double>::infinity(),numerator[c]));
    return result;
}
}
Energy Statistics::emissionRelativeError() const { return glm::abs(relativeToTheory(emitted-theoretical,theoretical)); }
Energy Statistics::globalRelativeError() const { return glm::abs(relativeToTheory(theoretical-totalAbsorbed()-escaped,theoretical)); }
Energy Statistics::accountedSignedResidual() const { return relativeToTheory(theoretical-totalAbsorbed()-escaped-truncated,theoretical); }
Energy Statistics::truncationFraction() const { return relativeToTheory(truncated,theoretical); }
Mapper::Mapper(const NRenderer::Scene& input,Settings s):scene(input),options(std::move(s)),geometry(input),camera(input.camera) {
    options.validate(); queries.enabled=false;
    if(!scene.renderOption.width||!scene.renderOption.height||!scene.renderOption.samplesPerPixel
       ||scene.renderOption.depth<1||scene.renderOption.depth>64) throw std::runtime_error("Use positive dimensions/samples and Depth 1..64.");
    if(!scene.pointLightBuffer.empty()||!scene.directionalLightBuffer.empty()||!scene.spotLightBuffer.empty()
       ||scene.ambient.type!=NRenderer::Ambient::Type::CONSTANT||!finite(scene.ambient.constant)||maximum(glm::abs(scene.ambient.constant))>0.f)
        throw std::runtime_error("PhotonMapping requires area lights and Ambient Constant=(0,0,0).");
    for(auto material:scene.materials) {
        for(const auto& property:material.properties) {
            if(property.type==NRenderer::Property::Type::TEXTURE_ID) {
                const auto handle=std::get<NRenderer::Property::Wrapper::TextureIdType>(property.valueWrapper).value;
                if(handle.valid()) throw std::runtime_error("PhotonMapping does not support material textures.");
            }
        }
        for(const char* key:{"diffuseColor","reflect","absorbed"}) {
            if(auto color=material.getProperty<NRenderer::Property::Wrapper::RGBType>(key))
                if(!finite(color->value)||glm::any(glm::lessThan(color->value,RGB(0)))||glm::any(glm::greaterThan(color->value,RGB(1))))
                    throw std::runtime_error(std::string("Material reflectance/transmittance must be finite in [0,1]: ")+key);
        }
        MaterialParameters m(material);
        if(m.type!=0&&m.type!=2&&m.type!=3) throw std::runtime_error("Supported materials: Lambertian(0), Glass(2), Mirror(3).");
        if(!finite(m.diffuse)||!finite(m.reflectance)||!finite(m.transmittance)) throw std::runtime_error("Nonfinite material color.");
        materials.push_back(m);
    }
    intersector=std::make_unique<KDTree>(geometry.primitives);
    for(const auto& light:scene.areaLightBuffer) {
        Emitter e; e.geometry.type=Primitive::Type::Plane; e.geometry.p0=light.position; e.geometry.p1=light.u; e.geometry.p2=light.v;
        const Vec3 cross=glm::cross(light.u,light.v); e.area=glm::length(cross);
        if(!std::isfinite(e.area)||e.area<=1e-8f||!finite(light.radiance)||glm::any(glm::lessThan(light.radiance,RGB(0)))) throw std::runtime_error("Invalid area emitter.");
        e.geometry.normal=cross/e.area; e.geometry.prepare(); e.radiance=light.radiance; emitters.push_back(e);
    }
    if(emitters.empty()) throw std::runtime_error("Scene has no area light.");
    double total=0.; for(const auto& e:emitters) total+=double(e.area)*maximum(e.radiance);
    if(total<=0) throw std::runtime_error("Area lights emit no power.");
}
bool Mapper::closest(const Ray& ray,HitRecord& hit,int& emitter) const {
    bool found=intersector->closestHit(ray,rayEpsilon*.25f,infinity,hit,queries); emitter=-1;
    for(std::size_t i=0;i<emitters.size();++i) { HitRecord h;
        if(intersectPrimitive(emitters[i].geometry,ray,rayEpsilon*.25f,hit.t,h)) { hit=h; found=true; emitter=static_cast<int>(i); }
    } return found;
}
void Mapper::tracePhoton(Ray ray,RGB power,std::uint32_t path,std::mt19937& rng) {
    bool diffuseSeen=false,specularSeen=false;
    for(unsigned int bounce=0;bounce<scene.renderOption.depth;++bounce) {
        HitRecord hit; int emitter;
        if(!closest(ray,hit,emitter)) { stats.escaped+=Energy(power); return; }
        if(emitter>=0) { stats.sourceReturn+=Energy(power); return; }
        const auto& m=materials.at(hit.material.index());
        Vec3 direction; RGB next;
        if(m.type==0) {
            const Kind kind=diffuseSeen?Kind::Indirect:(specularSeen?Kind::Caustic:Kind::Direct);
            Photon p{hit.point,ray.direction,hit.normal,power,path,bounce,kind}; all.photons.push_back(p);
            if(kind==Kind::Direct) ++stats.direct;
            else if(kind==Kind::Caustic) { ++stats.caustic; caustics.photons.push_back(p); }
            else { ++stats.indirect; global.photons.push_back(p); }
            diffuseSeen=true; specularSeen=false;
            next=power*m.diffuse; stats.absorbed+=Energy(power)-Energy(next);
            direction=cosineDirection(hit.normal,rng);
        } else if(m.type==3) {
            ++stats.mirrorEvents; specularSeen=true;
            next=power*m.reflectance; stats.absorbed+=Energy(power)-Energy(next);
            direction=glm::reflect(ray.direction,hit.normal);
        } else {
            ++stats.glassEvents; specularSeen=true;
            const float from=hit.frontFace?1.f:m.ior,to=hit.frontFace?m.ior:1.f; Vec3 transmitted;
            const bool refracts=refractDirection(ray.direction,hit.normal,from/to,transmitted);
            if(!refracts) ++stats.totalInternal;
            const float f=refracts?fresnelSchlick(glm::dot(-ray.direction,hit.normal),from,to):1.f;
            if(uniform(rng)<f) { direction=glm::reflect(ray.direction,hit.normal); next=power; }
            else { direction=transmitted; next=power*m.transmittance; }
            // Forward flux transport: no radiance eta^2 factor on photons.
            stats.absorbed+=Energy(power)-Energy(next);
        }
        if(!finite(next)) throw std::runtime_error("Nonfinite photon throughput.");
        if(maximum(next)<=0.f) return;
        if(bounce+1==scene.renderOption.depth) { stats.truncated+=Energy(next); return; }
        // RR only on diffuse bounces. Record the signed estimator adjustment
        // separately; it is not physical absorption or an energy source.
        if(options.roulette&&m.type==0) {
            const float probability=std::clamp(maximum(m.diffuse),.05f,.95f);
            const RGB weighted=uniform(rng)<probability?next/probability:RGB(0);
            stats.rouletteAdjustment+=Energy(weighted)-Energy(next); next=weighted;
            if(maximum(next)==0) return;
        }
        power=next; ray=spawnRay(hit,direction);
    }
}
void Mapper::build() {
    const auto start=Clock::now(); ready=false; stats=Statistics{}; all.photons.clear();global.photons.clear();caustics.photons.clear();
    all.photons.reserve(std::size_t(options.photons)*2);
    std::vector<double> weights;
    for(const auto& e:emitters) weights.push_back(double(e.area)*maximum(e.radiance));
    // Independent double-precision source integral, not accumulated samples.
    for(const auto& light:scene.areaLightBuffer) {
        const double area=glm::length(glm::cross(Energy(light.u),Energy(light.v)));
        stats.theoretical+=Energy(light.radiance)*(3.14159265358979323846*area);
    }
    const double sum=std::accumulate(weights.begin(),weights.end(),0.);
    std::discrete_distribution<std::size_t> select(weights.begin(),weights.end());
    std::mt19937 rng(options.seed);
    for(unsigned int i=0;i<options.photons;++i) {
        const auto id=select(rng); const auto& e=emitters[id]; const float probability=static_cast<float>(weights[id]/sum);
        const RGB power=e.radiance*(pi*e.area/(float(options.photons)*probability));
        stats.emitted+=Energy(power);
        const float u=uniform(rng),v=uniform(rng);
        const Vec3 position=e.geometry.p0+u*e.geometry.p1+v*e.geometry.p2+rayEpsilon*e.geometry.normal;
        tracePhoton({position,cosineDirection(e.geometry.normal,rng)},power,i,rng);
    }
    all.build();global.build();caustics.build();stats.stored=all.photons.size();stats.mapDepth=all.depth();stats.buildMs=elapsed(start);ready=true;
}
RGB Mapper::estimate(const PhotonMap& map,const HitRecord& hit,const RGB& diffuse,unsigned int k,float radius) const {
    if(options.estimator==Estimator::FixedRadius) {
        const auto gathered=map.withinRadius(hit.point,hit.normal,radius);
        // All accepted records inside the same support; no nearest-count cap.
        return diffuse*RGB(gathered.power)/(pi*pi*radius*radius);
    }
    const auto near=map.nearest(hit.point,hit.normal,k,radius); if(near.empty()) return RGB(0);
    const float r2=near.size()==k?std::max(near.back().first,rayEpsilon*rayEpsilon):radius*radius;
    Energy sum(0.); for(const auto& p:near) sum+=Energy(map.photons[p.second].power);
    // Incoming flux already includes the incident projected area: no extra cosine.
    return diffuse*RGB(sum)/(pi*pi*r2);
}
RGB Mapper::directLighting(const HitRecord& hit,const RGB& diffuse) const {
    RGB result(0); constexpr int side=4;
    for(const auto& e:emitters) for(int u=0;u<side;++u) for(int v=0;v<side;++v) {
        const Vec3 p=e.geometry.p0+((u+.5f)/side)*e.geometry.p1+((v+.5f)/side)*e.geometry.p2;
        const Vec3 delta=p-hit.point; const float d2=glm::dot(delta,delta); if(d2<=rayEpsilon*rayEpsilon) continue;
        const Vec3 direction=delta/std::sqrt(d2);
        const float a=std::max(0.f,glm::dot(hit.normal,direction)),b=std::max(0.f,glm::dot(e.geometry.normal,-direction));
        if(a*b==0) continue;
        const Ray shadow=spawnRay(hit,direction); const Vec3 offset=p-shadow.origin;const float distance=glm::length(offset);
        if(intersector->occluded({shadow.origin,offset/distance},rayEpsilon*.25f,distance-rayEpsilon,queries)) continue;
        result+=(diffuse/pi)*e.radiance*(a*b*e.area/(float(side*side)*d2));
    } return result;
}
RGB Mapper::traceCamera(const Ray& ray,unsigned int bounce,View view) const {
    HitRecord hit;int emitter; if(!closest(ray,hit,emitter)) return RGB(0);
    if(emitter>=0) return view==View::Radiance&&hit.frontFace?emitters[emitter].radiance:RGB(0);
    const auto& m=materials[hit.material.index()];
    if(view==View::Points) {
            // Raw map visibility ends at the first surface, including glass.
            if(m.type!=0) return RGB(0);
            const auto near=all.nearest(hit.point,hit.normal,1,options.pointRadius);
            if(near.empty()) return RGB(0);
            const auto& p=all.photons[near[0].second];
            return RGB(Energy(p.power)*(double(options.photons)*options.pointScale));
    }
    if(m.type==0) {
        const RGB caustic=estimate(caustics,hit,m.diffuse,options.causticNeighbors,options.causticRadius);
        if(view==View::Caustics) return caustic;
        return directLighting(hit,m.diffuse)+estimate(global,hit,m.diffuse,options.neighbors,options.radius)+caustic;
    }
    if(bounce>=scene.renderOption.depth) return RGB(0);
    const RGB reflected=traceCamera(spawnRay(hit,glm::reflect(ray.direction,hit.normal)),bounce+1,view);
    if(m.type==3) return m.reflectance*reflected;
    const float from=hit.frontFace?1.f:m.ior,to=hit.frontFace?m.ior:1.f;Vec3 transmitted;
    if(!refractDirection(ray.direction,hit.normal,from/to,transmitted)) return reflected;
    const float f=fresnelSchlick(glm::dot(-ray.direction,hit.normal),from,to);
    // Radiance transport differs from forward photon-flux transport.
    const float eta2=(from*from)/(to*to);
    return f*reflected+(1.f-f)*eta2*m.transmittance*traceCamera(spawnRay(hit,transmitted),bounce+1,view);
}
std::vector<RGBA> Mapper::render(View view) {
    if(!ready) throw std::runtime_error("Build the photon map before rendering.");
    const auto start=Clock::now();const auto w=scene.renderOption.width,h=scene.renderOption.height,samples=scene.renderOption.samplesPerPixel;
    std::vector<RGBA> pixels(std::size_t(w)*h);
    for(unsigned int y=0;y<h;++y) for(unsigned int x=0;x<w;++x) {
        RGB color(0);
        for(unsigned int s=0;s<samples;++s) { const float dx=samples==1?.5f:(s+.5f)/samples,dy=samples==1?.5f:radicalInverse(s);
            color+=traceCamera(camera.shoot((x+dx)/w,(y+dy)/h),0,view);
        }
        color*=options.exposure/float(samples);
        if(!finite(color)) throw std::runtime_error("Nonfinite radiance.");
        // Fixed exposure and Reinhard mapping across all photon counts.
        color=glm::max(color,RGB(0)); color=glm::sqrt(color/(RGB(1)+color));
        pixels[std::size_t(h-1-y)*w+x]=RGBA(color,1.f);
    }
    stats.renderMs=elapsed(start);return pixels;
}
const char* viewName(View v) { return v==View::Points?"points":v==View::Caustics?"caustics":"radiance"; }
}
