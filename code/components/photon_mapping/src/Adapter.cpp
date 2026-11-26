#include <Windows.h>
#undef RGB
#include "PhotonMapper.hpp"
#include "component/RenderComponent.hpp"
#include "server/Server.hpp"
#include <iostream>

namespace PhotonMapping {
namespace {
std::filesystem::path executableDirectory() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length=GetModuleFileNameW(nullptr,buffer.data(),static_cast<DWORD>(buffer.size()));
    if(length==0||length>=buffer.size()) throw std::runtime_error("Cannot resolve executable directory.");
    return std::filesystem::path(std::wstring(buffer.data(),length)).parent_path();
}
}
template<View view> class Adapter:public NRenderer::RenderComponent {
    void render(NRenderer::SharedScene scene) override {
        try {
            if(!scene) throw std::runtime_error("Scene is null.");
            const auto directory=executableDirectory();
            const auto config=directory/"photon_mapping.cfg";
            auto options=Settings::read(config);
            if(options.output.is_relative()) options.output=directory/options.output;
            if(scene->sphereBuffer.size()==3&&scene->planeBuffer.size()==16&&scene->triangleBuffer.size()==4)
                getServer().logger.warning("Cornell scenes appear appended together. For the lab reference scene, use replacement import or Reset All before importing.");
            Mapper mapper(*scene,options);mapper.build();auto pixels=mapper.render(view);
            getServer().screen.set(pixels.data(),scene->renderOption.width,scene->renderOption.height);
            const std::string topology="scene_"+std::to_string(scene->nodes.size())+"p_"+std::to_string(scene->sphereBuffer.size())+"s_"+std::to_string(scene->areaLightBuffer.size())+"lights";
            const std::string estimator=options.estimator==Estimator::FixedRadius?"fixed_radius":"knn";
            const auto folder=options.output/topology/estimator/("N"+std::to_string(options.photons)+"_seed"+std::to_string(options.seed)+"_rr"+std::to_string(options.roulette));
            const std::string prefix=viewName(view);
            saveBMP(folder/(prefix+".bmp"),pixels,scene->renderOption.width,scene->renderOption.height);
            saveStatistics(folder/(prefix+"_energy.csv"),mapper.statistics(),options,scene->renderOption.depth);
            if(options.dumpPhotons) savePhotons(folder/"photons.csv",mapper.photonMap());
            for(const auto& line:energyReport(mapper.statistics(),options,scene->renderOption.depth)) {
                if(line.rfind("[Warning]",0)==0) getServer().logger.warning(line);
                else getServer().logger.log(line);
                std::cout<<line<<'\n';
            }
            std::cout.flush();
        } catch(const std::exception& e) { getServer().logger.error(std::string("PhotonMapping: ")+e.what()); }
    }
};
}
namespace RegisterPhotonMapping {
using A=PhotonMapping::Adapter<PhotonMapping::View::Radiance>;
REGISTER_RENDERER(PhotonMapping,"Global illumination and caustics. Area lights; materials 0/2/3; Ambient=0. Edit photon_mapping.cfg. GUI Depth 12, Sample Nums 4 recommended.",A);
}
namespace RegisterPhotonPoints {
using A=PhotonMapping::Adapter<PhotonMapping::View::Points>;
REGISTER_RENDERER(PhotonMappingPoints,"Raw incoming photon map: no surface recoloring. Mirrors/glass are black occluders. Fixed point_radius and point_scale across photon counts.",A);
}
namespace RegisterPhotonCaustics {
using A=PhotonMapping::Adapter<PhotonMapping::View::Caustics>;
REGISTER_RENDERER(PhotonMappingCaustics,"Only light-specular-diffuse caustics; useful for the two-sphere scene.",A);
}
