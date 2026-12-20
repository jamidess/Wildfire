// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable text fixture: geometry + exact GL matrices, never shader completeness.
#pragma once
#include "firedodo_native_sky_capture.h"
#include "firedodo_native_sky_source.h"
#include "firedodo_native_sky_texture_io.h"
#include <locale>
namespace firedodo_native
{
struct SkyReplay
{
    SkyDomeSample sample;
    // v1 has geometry only: default-valued parameters are NOT captured data.
    bool selectedParametersCaptured=false;
    std::array<int,4> viewport={};
    std::vector<SkyGeometrySource> dome;
    static constexpr std::size_t maxSegments=64,maxVertices=262144,maxIndices=1048576;
    static bool validHeader(const SkyDomeSample& s,const std::array<int,4>& vp)
    {
        return s.frame && s.geometryRevision && s.finite()
            && (s.parameters.pass==SkyDomePass::Haze || s.parameters.pass==SkyDomePass::Hdri || s.parameters.pass==SkyDomePass::Clouds)
            && vp[0]>=-32768 && vp[0]<=32768 && vp[1]>=-32768 && vp[1]<=32768
            && vp[2]>0 && vp[2]<=16384 && vp[3]>0 && vp[3]<=16384;
    }
};
inline bool writeSkyReplay(std::ostream& out,const SkyDomeSample& sample,const std::array<int,4>& viewport,
    const std::vector<SkyGeometrySource>& dome)
{
    if(!SkyReplay::validHeader(sample,viewport) || dome.empty() || dome.size()>SkyReplay::maxSegments) return false;
    if(sample.effectiveUniforms && !sample.effectiveUniforms->validEncoding()) return false;
    bool textures=false; for(const auto& t:sample.textures) textures=textures || t.has_value();
    if(!validSkyTextureSet(sample.textures) || (textures && !sample.effectiveUniforms)) return false;
    std::size_t vertices=0,indices=0;
    for(const auto& source:dome) {
        if(source.kind!=SkyGeometryKind::DomeStrip || source.validate()!=SkyGeometryResult::Ready) return false;
        vertices+=source.vertices.size(); indices+=source.indices.size();
        if(vertices>SkyReplay::maxVertices || indices>SkyReplay::maxIndices) return false;
    }
    out.imbue(std::locale::classic()); out<<std::setprecision(std::numeric_limits<float>::max_digits10);
    out<<(textures ? "FIREDODO_SKY_REPLAY_4\n" : sample.effectiveUniforms ? "FIREDODO_SKY_REPLAY_3\n" : "FIREDODO_SKY_REPLAY_2\n")<<sample.frame<<' '<<sample.geometryRevision<<' '
        <<static_cast<unsigned>(sample.parameters.pass)<<'\n';
    for(int v:viewport) out<<v<<' '; out<<'\n';
    for(float v:sample.modelView) out<<v<<' '; out<<'\n';
    for(float v:sample.projection) out<<v<<' '; out<<'\n';
    const auto& p=sample.parameters;
    out<<sample.cameraHeight<<' '<<p.moisture<<' '<<p.dropletRadius<<' '<<p.ice<<' '
        <<p.glow<<' '<<p.blend<<' '<<p.variance<<' '<<p.hdriExposureScale<<' '
        <<p.hdriRotationDegrees<<' '<<p.hdriSplit<<' '<<static_cast<unsigned>(p.sunUp)<<'\n';
    out<<dome.size()<<'\n';
    for(const auto& source:dome) {
        out<<source.vertices.size()<<' '<<source.indices.size()<<'\n';
        for(const auto& v:source.vertices) {
            for(float n:v.position) out<<n<<' ';
            for(float n:v.uv) out<<n<<' ';
            for(float n:v.color) out<<n<<' ';
            out<<'\n';
        }
        for(auto index:source.indices) out<<index<<' '; out<<'\n';
    }
    if(sample.effectiveUniforms) {
        // Named, ordered, fixed schema. No file-controlled allocation or inferred defaults.
        out<<"EFFECTIVE_SKY_UNIFORMS_1 "<<sample.effectiveUniforms->fields.size()<<'\n';
        for(unsigned i=0;i<sample.effectiveUniforms->fields.size();++i) {
            const auto& field=sample.effectiveUniforms->fields[i];
            out<<skyUniformDefinitions[i].name<<' '<<static_cast<unsigned>(field.status);
            if(field.status==SkyUniformStatus::Captured)
                for(unsigned c=0;c<skyUniformComponents(skyUniformDefinitions[i].type);++c) out<<' '<<field.values[c];
            out<<'\n';
        }
    }
    if(textures && !writeSkyTextures(out,sample.textures)) return false;
    return static_cast<bool>(out);
}
inline bool readSkyReplay(std::istream& in,SkyReplay& output)
{
    output={}; SkyReplay candidate;
    in.imbue(std::locale::classic());
    std::string magic; unsigned pass=0; std::size_t count=0;
    if(!(in>>magic) || (magic!="FIREDODO_SKY_REPLAY_1" && magic!="FIREDODO_SKY_REPLAY_2" && magic!="FIREDODO_SKY_REPLAY_3" && magic!="FIREDODO_SKY_REPLAY_4")) return false;
    if(!(in>>candidate.sample.frame>>candidate.sample.geometryRevision>>pass) || pass>2) return false;
    candidate.sample.parameters.pass=static_cast<SkyDomePass>(pass);
    for(int& v:candidate.viewport) if(!(in>>v)) return false;
    for(float& v:candidate.sample.modelView) if(!(in>>v)) return false;
    for(float& v:candidate.sample.projection) if(!(in>>v)) return false;
    if(magic!="FIREDODO_SKY_REPLAY_1") {
        auto& p=candidate.sample.parameters; unsigned sunUp=0;
        if(!(in>>candidate.sample.cameraHeight>>p.moisture>>p.dropletRadius>>p.ice
            >>p.glow>>p.blend>>p.variance>>p.hdriExposureScale>>p.hdriRotationDegrees
            >>p.hdriSplit>>sunUp) || sunUp>1) return false;
        p.sunUp=sunUp!=0; candidate.selectedParametersCaptured=true;
    }
    if(!SkyReplay::validHeader(candidate.sample,candidate.viewport) || !(in>>count) || !count || count>SkyReplay::maxSegments) return false;
    std::size_t totalVertices=0,totalIndices=0;
    for(std::size_t i=0;i<count;++i) {
        std::size_t vertices=0,indices=0;
        if(!(in>>vertices>>indices) || !vertices || vertices>SkyGeometry::maxVertices
            || indices<3 || indices>SkyGeometry::maxIndices) return false;
        totalVertices+=vertices; totalIndices+=indices;
        if(totalVertices>SkyReplay::maxVertices || totalIndices>SkyReplay::maxIndices) return false;
        SkyGeometrySource source; source.vertices.resize(vertices); source.indices.resize(indices);
        for(auto& v:source.vertices) {
            for(float& n:v.position) if(!(in>>n)) return false;
            for(float& n:v.uv) if(!(in>>n)) return false;
            for(float& n:v.color) if(!(in>>n)) return false;
        }
        for(auto& index:source.indices) if(!(in>>index)) return false;
        if(source.validate()!=SkyGeometryResult::Ready) return false;
        candidate.dome.push_back(std::move(source));
    }
    if(magic=="FIREDODO_SKY_REPLAY_3" || magic=="FIREDODO_SKY_REPLAY_4") {
        SkyUniformSnapshot uniforms; std::string tag; unsigned fields=0;
        if(!(in>>tag>>fields) || tag!="EFFECTIVE_SKY_UNIFORMS_1" || fields!=uniforms.fields.size()) return false;
        for(unsigned i=0;i<fields;++i) {
            unsigned status=0; std::string name;
            if(!(in>>name>>status) || name!=skyUniformDefinitions[i].name
                || status>static_cast<unsigned>(SkyUniformStatus::Captured)) return false;
            auto& field=uniforms.fields[i]; field.status=static_cast<SkyUniformStatus>(status);
            if(field.status==SkyUniformStatus::Captured)
                for(unsigned c=0;c<skyUniformComponents(skyUniformDefinitions[i].type);++c)
                    if(!(in>>field.values[c])) return false;
        }
        if(!uniforms.validEncoding()) return false;
        candidate.sample.effectiveUniforms=uniforms;
    }
    if(magic=="FIREDODO_SKY_REPLAY_4" && !readSkyTextures(in,candidate.sample.textures)) return false;
    in>>std::ws;
    if(in.bad() || !in.eof()) return false;
    output=std::move(candidate); return true;
}
}
