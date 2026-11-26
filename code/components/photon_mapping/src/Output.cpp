#include "PhotonMapper.hpp"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <sstream>

namespace PhotonMapping {
namespace {
void prepare(const std::filesystem::path& p) { if(p.has_parent_path()) std::filesystem::create_directories(p.parent_path()); }
}
void saveBMP(const std::filesystem::path& path,const std::vector<RGBA>& pixels,unsigned int w,unsigned int h) {
    prepare(path);std::ofstream out(path,std::ios::binary);
    if(!out||pixels.size()!=std::size_t(w)*h) throw std::runtime_error("Cannot save image.");
    const std::uint32_t stride=(w*3u+3u)&~3u; unsigned char header[54]{};
    auto put=[&](int offset,std::uint32_t x) { for(int i=0;i<4;++i) header[offset+i]=static_cast<unsigned char>(x>>(i*8)); };
    header[0]='B';header[1]='M';put(2,54+stride*h);put(10,54);put(14,40);put(18,w);put(22,0u-h);header[26]=1;header[28]=24;put(34,stride*h);
    out.write(reinterpret_cast<char*>(header),54);std::vector<unsigned char> row(stride,0);
    for(unsigned int y=0;y<h;++y) {
        for(unsigned int x=0;x<w;++x) for(int c=0;c<3;++c) row[x*3+2-c]=static_cast<unsigned char>(std::clamp(pixels[std::size_t(y)*w+x][c],0.f,1.f)*255.f+.5f);
        out.write(reinterpret_cast<char*>(row.data()),row.size());
    }
    if(!out) throw std::runtime_error("Image write failed.");
}
void saveStatistics(const std::filesystem::path& path,const Statistics& s,const Settings& o,unsigned int depth) {
    prepare(path);std::ofstream f(path);if(!f) throw std::runtime_error("Cannot save statistics.");
    f<<std::setprecision(17);
    f<<"photons,seed,roulette,depth,stored,direct,indirect,caustic,mirror_events,glass_events,total_internal,map_depth,build_ms,render_ms,relative_residual,relative_ledger_error";
    for(const auto* field:{"emitted","absorbed","escaped","truncated","source_return","roulette_adjustment","residual"}) for(const auto* channel:{"r","g","b"}) f<<','<<field<<'_'<<channel;
    f<<",estimator,radius,caustic_radius,neighbors,caustic_neighbors,point_radius,point_scale,exposure";
    for(const auto* field:{"theoretical","total_absorbed","emission_relative_error","global_relative_error","accounted_signed_residual","truncation_fraction"})
        for(const auto* channel:{"r","g","b"}) f<<','<<field<<'_'<<channel;
    f<<'\n'<<o.photons<<','<<o.seed<<','<<o.roulette<<','<<depth<<','<<s.stored<<','<<s.direct<<','<<s.indirect<<','<<s.caustic<<','<<s.mirrorEvents<<','<<s.glassEvents<<','<<s.totalInternal<<','<<s.mapDepth<<','<<s.buildMs<<','<<s.renderMs<<','<<s.relativeResidual()<<','<<s.relativeLedgerError();
    for(const Energy& e:{s.emitted,s.absorbed,s.escaped,s.truncated,s.sourceReturn,s.rouletteAdjustment,s.residual()}) f<<','<<e.x<<','<<e.y<<','<<e.z;
    f<<','<<(o.estimator==Estimator::FixedRadius?"fixed_radius":"knn")<<','<<o.radius<<','<<o.causticRadius
     <<','<<o.neighbors<<','<<o.causticNeighbors<<','<<o.pointRadius<<','<<o.pointScale<<','<<o.exposure;
    for(const Energy& e:{s.theoretical,s.totalAbsorbed(),s.emissionRelativeError(),s.globalRelativeError(),s.accountedSignedResidual(),s.truncationFraction()}) f<<','<<e.x<<','<<e.y<<','<<e.z;
    f<<'\n';if(!f) throw std::runtime_error("Statistics write failed.");
}
std::vector<std::string> energyReport(const Statistics& s,const Settings& o,unsigned int depth) {
    std::vector<std::string> lines;
    lines.push_back("[PhotonMapping] photons="+std::to_string(o.photons)+", seed="+std::to_string(o.seed)+
        ", depth="+std::to_string(depth)+", RR="+(o.roulette?"on":"off"));
    auto add=[&](const char* label,const Energy& v,int style) {
        std::ostringstream line;line<<"[Energy RGB] "<<label<<" = (";
        if(style==1) line<<std::scientific<<std::setprecision(2);
        else line<<std::fixed<<std::setprecision(style==2?4:2);
        for(int c=0;c<3;++c) {
            if(c) line<<", ";
            line<<(style==2?v[c]*100.:v[c]);
            if(style==2) line<<'%';
        }
        line<<')';lines.push_back(line.str());
    };
    add("theoretical emit",s.theoretical,0);
    add("emission rel. error",s.emissionRelativeError(),1);
    add("global rel. error",s.globalRelativeError(),2);
    const Energy fractions=s.truncationFraction();
    const double maximum=std::max({fractions.r,fractions.g,fractions.b});
    if(maximum>.001) {
        std::ostringstream warning;
        warning<<"[Warning] Max truncated flux = "<<std::fixed<<std::setprecision(3)<<maximum*100.
            <<" percent (limit 0.1 percent); increase Depth if needed.";
        lines.push_back(warning.str());
    }
    return lines;
}
void savePhotons(const std::filesystem::path& path,const PhotonMap& map) {
    prepare(path);std::ofstream f(path);if(!f) throw std::runtime_error("Cannot save photons.");
    f<<std::setprecision(9)<<"path,bounce,kind,x,y,z,dx,dy,dz,nx,ny,nz,power_r,power_g,power_b\n";
    for(const auto& p:map.photons) f<<p.path<<','<<p.bounce<<','<<static_cast<int>(p.kind)<<','<<p.position.x<<','<<p.position.y<<','<<p.position.z<<','<<p.incoming.x<<','<<p.incoming.y<<','<<p.incoming.z<<','<<p.normal.x<<','<<p.normal.y<<','<<p.normal.z<<','<<p.power.r<<','<<p.power.g<<','<<p.power.b<<'\n';
    if(!f) throw std::runtime_error("Photon write failed.");
}
}
