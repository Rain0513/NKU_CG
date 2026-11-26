#include <Windows.h>
#undef RGB
#include "PhotonMapper.hpp"
#include "asset/SceneBuilder.hpp"
#include "importer/ScnImporter.hpp"
#include "component/RenderComponent.hpp"
#include "server/Server.hpp"
#include "manager/AssetManager.hpp"
#include "shading/Optics.hpp"
#include "glad/glad.h"
#include "glfw3.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {
using namespace PhotonMapping;
void require(bool condition,const char* text) { if(!condition) throw std::runtime_error(text); }
struct Context {
    GLFWwindow* window=nullptr;
    Context() {
        require(glfwInit()!=0,"GLFW init failed.");glfwWindowHint(GLFW_VISIBLE,GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
        window=glfwCreateWindow(32,32,"Photon scene validation",nullptr,nullptr);require(window!=nullptr,"OpenGL context failed.");
        glfwMakeContextCurrent(window);require(gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))!=0,"GLAD failed.");
    }
    ~Context() { if(window) glfwDestroyWindow(window);glfwTerminate(); }
};
void mapChecks() {
    PhotonMap map; std::mt19937 rng(100);std::uniform_real_distribution<float> d(-10,10);
    for(unsigned int i=0;i<3001;++i) {
        Photon p; p.position={d(rng),d(rng)*.005f,d(rng)};p.normal={0,1,0};p.incoming={0,-1,0};p.power=RGB(1);p.path=i;
        if(i%7==0) p.normal={0,-1,0};map.photons.push_back(p);
    }
    map.build();require(map.depth()<=13,"Photon map is not balanced.");
    for(int q=0;q<120;++q) {
        const Vec3 x(d(rng),0,d(rng)),n(0,1,0);const float radius=q%2?4.f:30.f;const unsigned int k=q%3?31:200;
        std::vector<float> brute;
        for(const auto& p:map.photons) { const Vec3 v=p.position-x;const float d2=glm::dot(v,v);
            if(d2<=radius*radius&&glm::dot(n,p.normal)>.8f&&glm::dot(n,p.incoming)<0&&std::abs(glm::dot(v,n))<=std::max(.01f,.1f*radius)) brute.push_back(d2);
        }
        std::sort(brute.begin(),brute.end());if(brute.size()>k) brute.resize(k);
        const auto found=map.nearest(x,n,k,radius);require(found.size()==brute.size(),"KD nearest count differs from exhaustive query.");
        for(std::size_t i=0;i<brute.size();++i) require(std::abs(brute[i]-found[i].first)<1e-4f,"KD nearest distances differ.");
        std::uint64_t count=0;Energy power(0.);
        for(const auto& p:map.photons) {const Vec3 v=p.position-x;
            if(glm::dot(v,v)<=radius*radius&&glm::dot(n,p.normal)>.8f&&glm::dot(n,p.incoming)<0&&std::abs(glm::dot(v,n))<=std::max(.01f,.1f*radius)) {++count;power+=Energy(p.power);}
        }
        const auto gathered=map.withinRadius(x,n,radius);
        require(gathered.count==count&&glm::length(gathered.power-power)<1e-9,"Uncapped fixed-radius gather differs from exhaustive query.");
    }
    PhotonMap empty;empty.build();require(empty.nearest(Vec3(0),Vec3(0,1,0),1,1).empty(),"Empty photon map failed.");
}
NRenderer::Scene enclosure(float albedo) {
    NRenderer::Scene s;s.ambient.type=NRenderer::Ambient::Type::CONSTANT;s.renderOption.width=s.renderOption.height=12;s.renderOption.samplesPerPixel=1;s.renderOption.depth=8;
    s.camera.position={0,0,0};s.camera.lookAt={0,0,1};
    NRenderer::Material material;material.type=0;material.registerProperty("diffuseColor",NRenderer::Property::Wrapper::RGBType{RGB(albedo)});s.materials.push_back(material);
    auto plane=[&](Vec3 p,Vec3 u,Vec3 v,Vec3 n) {
        NRenderer::Plane face;face.position=p;face.u=u;face.v=v;face.normal=n;face.material=0;
        NRenderer::Node node;node.model=0;node.type=NRenderer::Node::Type::PLANE;node.entity=static_cast<unsigned int>(s.planeBuffer.size());
        s.nodes.push_back(node);s.planeBuffer.push_back(face);
    };
    s.models.push_back(NRenderer::Model{});
    plane({-10,-10,-10},{20,0,0},{0,20,0},{0,0,1});
    plane({-10,-10,10},{20,0,0},{0,20,0},{0,0,-1});
    plane({-10,-10,-10},{0,20,0},{0,0,20},{1,0,0});
    plane({10,-10,-10},{0,20,0},{0,0,20},{-1,0,0});
    plane({-10,-10,-10},{20,0,0},{0,0,20},{0,1,0});
    plane({-10,10,-10},{20,0,0},{0,0,20},{0,-1,0});
    NRenderer::AreaLight light;light.position={1,9,1};light.u={-2,0,0};light.v={0,0,-2};light.radiance={1,2,3};s.areaLightBuffer.push_back(light);return s;
}
void coreChecks() {
    Vec3 refracted;
    require(refractDirection({0,-1,0},{0,1,0},1.f/1.5f,refracted)&&glm::length(refracted-Vec3(0,-1,0))<1e-6f,"Normal glass refraction failed.");
    require(!refractDirection(glm::normalize(Vec3(.9f,-.3f,0)),{0,1,0},1.5f,refracted),"Glass total internal reflection failed.");
    require(std::abs(fresnelSchlick(1.f,1.f,1.5f)-.04f)<1e-6f,"Normal Fresnel reflectance failed.");
    mapChecks();Settings o;o.photons=5000;o.radius=3;o.causticRadius=2;o.roulette=false;
    auto black=enclosure(0);Mapper b(black,o);b.build();const auto& bs=b.statistics();
    require(bs.stored==o.photons&&bs.direct==o.photons&&bs.indirect==0,"Black enclosure photon counts failed.");
    const Energy expected=Energy(1,2,3)*(4.*3.14159265358979323846);
    require(glm::length(bs.theoretical-expected)<1e-10,"Independent theoretical emitter integral failed.");
    require(glm::length(bs.emissionRelativeError())<1e-6&&glm::length(bs.globalRelativeError())<1e-6,"Per-channel theoretical flux comparison failed.");
    Statistics synthetic;synthetic.theoretical=Energy(100,200,400);synthetic.emitted=Energy(99,202,400);
    synthetic.absorbed=Energy(50,100,200);synthetic.sourceReturn=Energy(10,20,40);
    synthetic.escaped=Energy(30,60,120);synthetic.truncated=Energy(5,10,20);
    require(glm::length(synthetic.emissionRelativeError()-Energy(.01,.01,0))<1e-12,"Emission error denominator is not per-channel theoretical power.");
    require(glm::length(synthetic.globalRelativeError()-Energy(.1))<1e-12,"Global absorption/escape comparison failed.");
    require(glm::length(synthetic.truncationFraction()-Energy(.05))<1e-12&&glm::length(synthetic.accountedSignedResidual()-Energy(.05))<1e-12,"Depth remainder was conflated with absorption.");
    Statistics zeroChannel;require(glm::length(zeroChannel.globalRelativeError())==0,"Zero source channels produced NaN.");
    zeroChannel.escaped.r=1.;require(std::isinf(zeroChannel.globalRelativeError().r),"Nonzero flux on zero source channel was masked.");
    require(glm::length(bs.emitted-expected)/glm::length(expected)<1e-6,"Emitter flux normalization failed.");
    require(bs.relativeResidual()<1e-6&&glm::length(bs.emitted-bs.absorbed)<1e-6,"Black enclosure does not absorb all emitted energy.");
    // Uniform incident flux density of one on a flat patch should produce
    // Lambertian radiance rho/pi, independent of the number of samples.
    PhotonMap patch;
    for(int x=-100;x<=100;++x) for(int z=-100;z<=100;++z) {
        Photon p;p.position={x*.1f,0,z*.1f};p.normal={0,1,0};p.incoming={0,-1,0};p.power=RGB(.01f);patch.photons.push_back(p);
    }
    patch.build();HitRecord point;point.point=Vec3(0);point.normal={0,1,0};
    const RGB lambert=b.estimate(patch,point,RGB(.6f),100000,5.f);
    Settings nearestOptions=o;nearestOptions.estimator=Estimator::KNearest;Mapper nearestMapper(black,nearestOptions);
    require(glm::length(nearestMapper.estimate(patch,point,RGB(.6f),100000,5.f)-lambert)<1e-6f,"Sparse kNN compatibility estimate differs from fixed support.");
    require(glm::length(lambert-RGB(.6f/3.14159265358979323846f))<.002f,"Density estimate has an incorrect cosine/pi/area factor.");
    require(glm::length(b.estimate(patch,point,RGB(.6f),1,5.f)-lambert)==0.f,"Fixed-radius result incorrectly depends on nearest-count cap.");
    require(patch.withinRadius(point.point,point.normal,5.f).count>4096,"Radius test did not exceed old neighbor cap.");
    for(auto& photon:patch.photons) photon.power*=.5f;
    const auto copy=patch.photons;patch.photons.insert(patch.photons.end(),copy.begin(),copy.end());patch.build();
    require(glm::length(b.estimate(patch,point,RGB(.6f),1,5.f)-lambert)<1e-6f,"Doubling records and halving powers changed density.");
    Settings display=o;display.pointRadius=50.f;display.pointScale=.02f;
    Mapper raw(black,display);raw.build();const auto points=raw.render(View::Points);
    const RGB incident=RGB(1,2,3)*(4.f*3.14159265358979323846f*display.pointScale);
    const RGB displayed=glm::sqrt(incident/(RGB(1)+incident));
    for(const auto& pixel:points) require(glm::length(RGB(pixel)-displayed)<1e-5f,"Raw map applies albedo or per-photon normalization.");
    auto doubled=black;doubled.areaLightBuffer.push_back(black.areaLightBuffer[0]);
    doubled.areaLightBuffer[1].radiance=RGB(2,4,6);Mapper lights(doubled,o);lights.build();
    require(glm::length(lights.statistics().emitted-3.*expected)/glm::length(3.*expected)<1e-6,"Multiple emitter probability compensation failed.");
    require(glm::length(lights.statistics().theoretical-3.*expected)<1e-10,"Multiple emitter theoretical integral failed.");
    auto diffuse=enclosure(.7f);Mapper a(diffuse,o);a.build();require(a.statistics().relativeResidual()<2e-6,"Deterministic energy balance failed.");
    require(a.statistics().indirect>0,"Missing diffuse bounces.");
    auto p=a.render();Mapper repeat(diffuse,o);repeat.build();auto r=repeat.render();
    require(p.size()==r.size(),"Repeat image size mismatch.");
    for(std::size_t i=0;i<p.size();++i) require(glm::length(p[i]-r[i])==0.f,"Fixed seed rendering is not deterministic.");
    o.roulette=true;Mapper rr(diffuse,o);rr.build();
    require(rr.statistics().relativeLedgerError()<2e-6,"Russian roulette signed ledger does not balance.");
    require(glm::length(rr.statistics().accountedSignedResidual()-(rr.statistics().theoretical-rr.statistics().totalAbsorbed()-rr.statistics().escaped-rr.statistics().truncated)/rr.statistics().theoretical)<1e-12,"RR physical residual incorrectly includes estimator adjustment.");
    const auto report=energyReport(rr.statistics(),o,diffuse.renderOption.depth);
    require((report.size()==4||report.size()==5)&&report.front().find("RR=on")!=std::string::npos,"Compact RR report missing.");
    Statistics compact;compact.theoretical=Energy(100,200,400);compact.emitted=Energy(100,200,400);
    compact.absorbed=Energy(99,198,396);compact.escaped=Energy(.5,1,2);
    const auto concise=energyReport(compact,o,12);
    require(concise.size()==4&&concise[1]=="[Energy RGB] theoretical emit = (100.00, 200.00, 400.00)"
        &&concise[2].find("0.00e+00")!=std::string::npos
        &&concise[3]=="[Energy RGB] global rel. error = (0.5000%, 0.5000%, 0.5000%)","Compact numeric formatting or units failed.");
    compact.truncated=Energy(.1,.2,.4);
    require(energyReport(compact,o,12).size()==4,"Warning triggered at or below truncation limit.");
    compact.truncated.r=.113;const auto warned=energyReport(compact,o,12);
    require(warned.size()==5&&warned.back().find("[Warning] Max truncated flux = 0.113 percent")==0,"High truncation warning missing.");
    require(rr.statistics().stored<repeat.statistics().stored,"Russian roulette did not reduce tracing work.");
    require(a.statistics().stored==a.statistics().direct+a.statistics().indirect+a.statistics().caustic,"Photon classification is not exhaustive/disjoint.");
    auto mirrors=enclosure(0);mirrors.materials[0].type=3;
    mirrors.materials[0].registerProperty("reflect",NRenderer::Property::Wrapper::RGBType{RGB(1)});
    Mapper mirror(mirrors,o);mirror.build();
    require(mirror.statistics().stored==0&&mirror.statistics().mirrorEvents>0&&mirror.statistics().relativeResidual()<2e-6,"Lossless mirror transport/truncation ledger failed.");
    for(const auto& pixel:mirror.render(View::Points)) require(glm::length(RGB(pixel))==0,"Mirror must be a black map occluder.");
    auto glass=enclosure(0);glass.materials[0].type=2;
    glass.materials[0].registerProperty("ior",NRenderer::Property::Wrapper::FloatType{1.5f});
    Mapper rawGlass(glass,o);rawGlass.build();
    for(const auto& pixel:rawGlass.render(View::Points)) require(glm::length(RGB(pixel))==0,"Glass must be a black map occluder.");
    auto expectInvalid=[&](const NRenderer::Scene& input,Settings settings) {
        bool rejected=false;try { Mapper invalid(input,settings); } catch(const std::exception&) { rejected=true; }
        require(rejected,"Invalid photon scene/settings silently accepted.");
    };
    Settings invalid=o;invalid.photons=0;expectInvalid(diffuse,invalid);
    invalid=o;invalid.radius=std::numeric_limits<float>::quiet_NaN();expectInvalid(diffuse,invalid);
    auto unsupported=enclosure(.7f);unsupported.materials[0].type=1;expectInvalid(unsupported,o);
    unsupported=enclosure(.7f);unsupported.ambient.constant=RGB(std::numeric_limits<float>::quiet_NaN());expectInvalid(unsupported,o);
    unsupported=enclosure(.7f);unsupported.materials[0].properties.clear();
    unsupported.materials[0].registerProperty("diffuseColor",NRenderer::Property::Wrapper::RGBType{RGB(1.1f)});expectInvalid(unsupported,o);
    unsupported=enclosure(.7f);unsupported.materials[0].registerProperty("diffuseMap",NRenderer::Property::Wrapper::TextureIdType{NRenderer::Handle(0)});expectInvalid(unsupported,o);
    std::cout<<"PASS: balanced photon KD tree, 120 exhaustive kNN/radius comparisons, uncapped Lambert density and N scaling, raw incident colors, black specular occlusion, energy ledgers and repeatability.\n";
}
void sceneSwitchChecks(const std::filesystem::path& directory) {
    const auto diffuse=(directory/"path_tracing_cornel.scn").string();
    const auto spheres=(directory/"photon_mapping_lab4.scn").string();
    if(!std::filesystem::exists(diffuse)||!std::filesystem::exists(spheres)) return;
    NRenderer::AssetManager manager;
    require(manager.loadScene(diffuse),"Load diffuse via UI asset manager failed.");
    require(manager.asset.nodeItems.size()==16&&manager.asset.areaLights.size()==1,"Diffuse asset count failed.");
    const auto lightVAO=manager.asset.lightItems[0].glVAO;
    manager.clearModel();
    require(glIsVertexArray(lightVAO)==GL_TRUE,"Reset models incorrectly deleted light buffers.");
    require(manager.loadScene(spheres),"Replace diffuse with spheres failed.");
    require(manager.asset.nodeItems.size()==7&&manager.asset.spheres.size()==2&&manager.asset.triangles.empty()&&manager.asset.areaLights.size()==1,"Scene replacement appended old geometry/lights.");
    require(manager.loadScene(spheres)&&manager.asset.nodeItems.size()==7&&manager.asset.materialItems.size()==5,"Repeated scene import accumulated assets.");
    require(!manager.loadScene((directory/"nonexistent-file.scn").string())&&manager.asset.nodeItems.size()==7,"Failed scene replacement destroyed current assets.");
    const auto malformed=std::filesystem::temp_directory_path()/"photon-mapping-invalid-rgb.scn";
    { std::ofstream f(malformed);f<<"Begin Material\nMaterial Bad\nProp diffuseColor RGB 0.63 0.065, 0.05\nEnd\n"; }
    require(!manager.loadScene(malformed.string())&&manager.asset.nodeItems.size()==7,"Malformed RGB accepted or destroyed current scene.");
    std::filesystem::remove(malformed);
    require(manager.loadScene(diffuse,true)&&manager.asset.nodeItems.size()==23&&manager.asset.areaLights.size()==2,"Explicit append no longer works.");
    require(manager.loadScene(spheres)&&manager.asset.nodeItems.size()==7&&manager.asset.areaLights.size()==1,"Replacement failed after explicit append.");
    const auto retired=manager.asset.lightItems[0].glVAO;manager.clearLight();
    require(glIsVertexArray(retired)==GL_FALSE,"Reset lights leaked preview buffers.");
    manager.clearAll();
    std::cout<<"PASS: UI scene switch/repeated import/explicit append/failure rollback/malformed RGB and GL resource ownership.\n";
}
void pluginChecks(const std::shared_ptr<NRenderer::Scene>& scene) {
    // Keep the module loaded: the global factory owns its constructor functions.
    static HMODULE dll=LoadLibraryW(L"components/PhotonMapping.dll");require(dll!=nullptr,"Cannot load PhotonMapping.dll.");
    auto reducedScene=std::make_shared<NRenderer::Scene>(*scene);reducedScene->renderOption.width=reducedScene->renderOption.height=16;reducedScene->renderOption.samplesPerPixel=1;
    const auto options=Settings::read("photon_mapping.cfg");
    struct RestoreDirectory {
        std::filesystem::path original=std::filesystem::current_path();
        ~RestoreDirectory() { std::filesystem::current_path(original); }
    } restoreDirectory;
    // Reproduce a file dialog changing CWD after the DLL was loaded.
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    Mapper core(*reducedScene,options);core.build();
    const char* names[]={"PhotonMapping","PhotonMappingPoints","PhotonMappingCaustics"};
    const View views[]={View::Radiance,View::Points,View::Caustics};
    for(int v=0;v<3;++v) {
        auto expected=core.render(views[v]);auto component=getServer().componentFactory.createComponent<NRenderer::RenderComponent>("Render",names[v]);
        require(bool(component),"Plugin registration missing.");bool start=false,finish=false;
        component->exec([&](){start=true;},[&](){finish=true;},reducedScene);
        require(start&&finish&&getServer().screen.getWidth()==16&&getServer().screen.getHeight()==16,"DLL adapter execution failed.");
        const auto* output=getServer().screen.getPixels();require(output!=nullptr,"Plugin output is empty.");
        for(std::size_t i=0;i<expected.size();++i) require(glm::length(output[i]-expected[i])==0,"DLL output differs from tested core.");
    }
    std::cout<<"PASS: all three DLL registrations and pixel-identical adapter/core results with CWD changed to the temporary directory.\n";
}
}
int main(int argc,char** argv) {
    try {
        Settings options;std::string scenePath,output="photon_mapping_check",config;unsigned int size=256,samples=1,depth=12;bool tests=false,dll=false,images=true;std::string view="all";
        // Load config first, then apply explicit command-line overrides.
        for(int i=1;i<argc;++i) if(std::string(argv[i])=="--config") { if(i+1>=argc) throw std::runtime_error("Missing config path.");config=argv[++i]; }
        if(!config.empty()) options=Settings::read(config);
        for(int i=1;i<argc;++i) { const std::string a=argv[i];
            auto value=[&](){ if(i+1>=argc) throw std::runtime_error("Missing value for "+a);return std::string(argv[++i]); };
            auto number=[&](){const auto v=value();std::size_t used=0;auto n=std::stoul(v,&used);if(v.empty()||v[0]=='-'||used!=v.size()||n>UINT32_MAX) throw std::runtime_error("Invalid number for "+a);return static_cast<unsigned int>(n);};
            if(a=="--self-test") tests=true;
            else if(a=="--check-plugin") dll=true;
            else if(a=="--no-images") images=false;
            else if(a=="--no-roulette") options.roulette=false;
            else if(a=="--dump-photons") options.dumpPhotons=true;
            else if(a=="--config") value();
            else if(a=="--scene") scenePath=value();
            else if(a=="--output") output=value();
            else if(a=="--view") view=value();
            else if(a=="--photons") options.photons=number();
            else if(a=="--seed") options.seed=number();
            else if(a=="--neighbors") options.neighbors=number();
            else if(a=="--estimator") {const auto mode=value();if(mode=="fixed_radius") options.estimator=Estimator::FixedRadius;else if(mode=="knn") options.estimator=Estimator::KNearest;else throw std::runtime_error("Invalid estimator.");}
            else if(a=="--point-scale") options.pointScale=std::stof(value());
            else if(a=="--caustic-neighbors") options.causticNeighbors=number();
            else if(a=="--radius") options.radius=std::stof(value());
            else if(a=="--caustic-radius") options.causticRadius=std::stof(value());
            else if(a=="--exposure") options.exposure=std::stof(value());
            else if(a=="--size") size=number();
            else if(a=="--samples") samples=number();
            else if(a=="--depth") depth=number();
            else throw std::runtime_error("Unknown option: "+a);
        }
        options.validate();if(size<1||size>4096||samples<1||samples>256||depth<1||depth>64) throw std::runtime_error("Use size 1..4096, samples 1..256, depth 1..64.");
        if(view!="all"&&view!="radiance"&&view!="points"&&view!="caustics") throw std::runtime_error("View must be all/radiance/points/caustics.");
        if(tests) coreChecks();
        if(scenePath.empty()) { if(!tests) throw std::runtime_error("Use --self-test or --scene file.scn [--photons 50000 --output folder --size 256 --samples 1 --depth 12 --no-roulette --no-images --check-plugin].");return 0; }
        Context context;NRenderer::Asset asset;NRenderer::ScnImporter importer;
        sceneSwitchChecks(std::filesystem::absolute(scenePath).parent_path());
        require(importer.import(asset,scenePath),"Actual scene import failed.");
        NRenderer::RenderSettings render;render.width=render.height=size;render.samplesPerPixel=samples;render.depth=depth;
        NRenderer::AmbientSettings ambient;NRenderer::Camera camera;
        NRenderer::SceneBuilder builder(asset,render,ambient,camera);auto scene=builder.build();require(bool(scene),"Actual scene build failed.");
        // Check the known scene definitions after the real application import.
        const std::string name=std::filesystem::path(scenePath).filename().string();
        if(name=="photon_mapping_lab4.scn") {
            require(scene->sphereBuffer.size()==2&&scene->planeBuffer.size()==5&&scene->triangleBuffer.empty(),"Two-sphere topology mismatch.");
            require(scene->materials.at(scene->sphereBuffer[0].material.index()).type==3&&scene->materials.at(scene->sphereBuffer[1].material.index()).type==2,"Mirror/glass material binding mismatch.");
        }
        if(name=="path_tracing_cornel.scn") require(scene->nodes.size()==16&&scene->sphereBuffer.size()==1,"Diffuse Cornell topology mismatch.");
        Mapper mapper(*scene,options);mapper.build();std::filesystem::path folder(output);std::filesystem::create_directories(folder);
        require(mapper.statistics().stored>0,"No photons were stored.");
        require(mapper.statistics().relativeLedgerError()<3e-6,"Energy ledger error exceeds tolerance.");
        if(!options.roulette) require(mapper.statistics().relativeResidual()<3e-6,"No-RR energy residual exceeds tolerance.");
        if(name=="photon_mapping_lab4.scn"&&options.photons>=10000) require(mapper.statistics().mirrorEvents>0&&mapper.statistics().glassEvents>0&&mapper.statistics().caustic>0,"Missing mirror/glass/caustic photon paths.");
        double renderMs=0;
        if(images) for(auto v:{View::Radiance,View::Points,View::Caustics}) if(view=="all"||view==viewName(v)) {
            const auto p=mapper.render(v);double maximum=0;
            for(const auto& color:p) { require(std::isfinite(color.x)&&std::isfinite(color.y)&&std::isfinite(color.z),"Nonfinite image.");maximum=std::max(maximum,double(std::max({color.r,color.g,color.b}))); }
            if(v==View::Radiance) require(maximum>0,"Black radiance image.");
            if(v==View::Caustics&&name=="photon_mapping_lab4.scn"&&options.photons>=10000) require(maximum>0,"Black caustic image.");
            saveBMP(folder/(std::string(viewName(v))+".bmp"),p,size,size);renderMs+=mapper.statistics().renderMs;
        }
        auto stats=mapper.statistics();stats.renderMs=renderMs;saveStatistics(folder/"energy.csv",stats,options,depth);
        if(name=="path_tracing_cornel.scn"||name=="photon_mapping_lab4.scn") {
            PhotonMap indirect;for(const auto& p:mapper.photonMap().photons) if(p.kind==Kind::Indirect) indirect.photons.push_back(p);indirect.build();
            std::ofstream probes(folder/"probes.csv");probes<<std::setprecision(17)<<"probe,x,y,z,count,linear_r,linear_g,linear_b\n";
            int id=0;for(int y=-180;y<=180;y+=90) for(int x=-180;x<=180;x+=90) {
                HitRecord hit;hit.point=Vec3(float(x),float(y),1306.f);hit.normal=Vec3(0,0,-1);
                const auto gathered=indirect.withinRadius(hit.point,hit.normal,options.radius);
                const RGB v=mapper.estimate(indirect,hit,RGB(.725f,.71f,.68f),options.neighbors,options.radius);
                probes<<id++<<','<<x<<','<<y<<",1306,"<<gathered.count<<','<<v.r<<','<<v.g<<','<<v.b<<'\n';
            }
            if(!probes) throw std::runtime_error("Probe output failed.");
        }
        if(options.dumpPhotons) savePhotons(folder/"photons.csv",mapper.photonMap());
        std::ofstream meta(folder/"run.txt");meta<<"scene="<<std::filesystem::absolute(scenePath).string()<<"\nsize="<<size<<"\nsamples="<<samples<<"\nneighbors="<<options.neighbors<<"\nradius="<<options.radius<<"\ncaustic_neighbors="<<options.causticNeighbors<<"\ncaustic_radius="<<options.causticRadius<<"\nexposure="<<options.exposure<<"\ncamera=default (0,0,-3), lookAt (0,0,0), Fov 40, aspect 1\n";
        meta<<"estimator="<<(options.estimator==Estimator::FixedRadius?"fixed_radius":"knn")<<"\npoint_radius="<<options.pointRadius<<"\npoint_scale="<<options.pointScale<<"\n";
        if(!meta) throw std::runtime_error("Run metadata write failed.");
        if(dll) pluginChecks(scene);
        for(const auto& line:energyReport(stats,options,depth)) std::cout<<line<<'\n';
        std::cout<<"Estimator: "<<(options.estimator==Estimator::FixedRadius?"fixed_radius (uncapped)":"knn")<<", radius="<<options.radius<<", caustic_radius="<<options.causticRadius<<'\n';
        std::cout<<"PASS: "<<name<<", emitted="<<options.photons<<", stored="<<stats.stored<<", caustic="<<stats.caustic<<", residual="<<stats.relativeResidual()<<", ledger="<<stats.relativeLedgerError()<<", build_ms="<<stats.buildMs<<", render_ms="<<stats.renderMs<<'\n';
        return 0;
    } catch(const std::exception& e) { std::cerr<<"FAIL: "<<e.what()<<'\n';return 1; }
}
