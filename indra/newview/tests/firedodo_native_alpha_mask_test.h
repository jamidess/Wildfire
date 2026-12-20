// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_cloud_readback.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace firedodo_native_test
{
inline void runAlphaMask(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=48,height=16;
    // Both draws start in the left half. Only the second draw's owned GPU
    // skin palette places it in the right half and changes its depth/normal.
    std::array<std::array<GrassVertex,4>,2> vertices{};
    for(auto& draw:vertices)
    {
        draw[0].position={-1,-1,.25f}; draw[0].uv={0,1};
        draw[1].position={-1, 1,.25f}; draw[1].uv={0,0};
        draw[2].position={ 0,-1,.25f}; draw[2].uv={1,1};
        draw[3].position={ 0, 1,.25f}; draw[3].uv={1,0};
        for(auto& vertex:draw)
        {
            vertex.normal={.6f,0,.8f}; vertex.color={128,255,64,128};
            vertex.weights={.5f,0,0,0};
        }
    }
    const std::array<std::uint32_t,6> indices{0,2,1,2,3,1};
    const std::array<std::uint8_t,6> alphas{0,84,85,127,128,255};
    SkyTextureSnapshot texture; texture.resource=1201; texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::SRGBA8; texture.u=texture.v=SkyTextureWrap::Clamp;
    texture.filter=SkyTextureFilter::Point;
    std::vector<std::uint8_t> texels;
    for(auto alpha:alphas) texels.insert(texels.end(),{128,64,255,alpha});
    texture.mips={{6,1,std::move(texels)}}; texture.revision=skyTextureContentRevision(texture);
    std::array<GrassDrawSource,2> sources{};
    GrassFrameView view; view.width=width; view.height=height; view.clear={-2,-2,-2,-2};
    view.matrices.resize(2);
    for(unsigned draw=0;draw<sources.size();++draw)
    {
        auto& source=sources[draw]; source.resource=1211+draw; source.revision=1;
        source.vertices=vertices[draw].data(); source.vertexCount=vertices[draw].size();
        source.indices=indices.data(); source.indexCount=indices.size(); source.texture=&texture;
        source.skinned=draw!=0;
        auto& matrices=view.matrices[draw];
        for(unsigned diagonal=0;diagonal<4;++diagonal)
            matrices.modelViewProjection[diagonal*5]=matrices.modelView[diagonal*5]=1;
        matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1;
        if(draw) matrices.skin.joints={{{1,0,0,1, 0,1,0,0, 0,0,.5f,.5f}}};
    }
    const auto combined=[](unsigned textureAlpha,unsigned vertexAlpha)
        { return (static_cast<float>(textureAlpha)/255.f)*(static_cast<float>(vertexAlpha)/255.f); };
    // Stay strictly between adjacent UNORM alpha values here; the hardware
    // is allowed conversion rounding. Exact clip(0) is tested below with
    // float texture alpha and unit vertex alpha.
    sources[0].alphaCutoff=(combined(84,128)+combined(85,128))*.5f;
    sources[1].alphaCutoff=(combined(127,128)+combined(128,128))*.5f;
    GrassSnapshot snapshot;
    require(snapshot.capture({1223,1229,1231,1237},sources.data(),sources.size())==GrassCheck::Ready,
        "alpha mask owns static and rigged draws with independently captured cutoffs");
    require(snapshot.draws()[0].alphaCutoff!=snapshot.draws()[1].alphaCutoff,
        "per-draw cutoffs survive aggregate capture");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
    GrassRenderer renderer; std::string diagnostics;
    const auto invalidMode=static_cast<TexturedMeshMode>(99);
    GrassGraphicsPipeline invalidPipeline; GrassRenderer invalidRenderer;
    require(invalidPipeline.create(device,config,&diagnostics,invalidMode)==E_INVALIDARG &&
        invalidPipeline.pipeline()==nullptr &&
        invalidRenderer.create(device,queue,config,snapshot,&diagnostics,invalidMode)==E_INVALIDARG,
        "unknown textured mesh modes reject before native resource creation");
    require(SUCCEEDED(renderer.create(device,queue,config,snapshot,&diagnostics,TexturedMeshMode::AlphaMask)),
        "static and rigged alpha-mask four-MRT PSO creation");
    const auto checkRaster=[&](const GrassSnapshot& source,unsigned vertexAlpha,
        const std::array<std::array<bool,6>,2>& accepted)
    {
        require(SUCCEEDED(renderer.record(source,view)),"alpha mask static/rigged native record");
        std::array<CloudReadback,4> reads; CloudReadback depth;
        for(unsigned target=0;target<reads.size();++target)
            require(SUCCEEDED(reads[target].create(device,renderer.output(target),width,height)) &&
                SUCCEEDED(reads[target].record(renderer.readbackCommands(),renderer.output(target))),
                "alpha-mask MRT readback");
        require(SUCCEEDED(depth.create(device,renderer.depthOutput(),width,height)) &&
            SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())) &&
            SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"alpha-mask depth and fence retirement");
        const auto decode=[](float value)
            { return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f); };
        const std::array<float,3> rgb{decode(128.f/255.f)*(128.f/255.f),decode(64.f/255.f),64.f/255.f};
        for(unsigned draw=0;draw<2;++draw) for(unsigned texel=0;texel<alphas.size();++texel)
        {
            const unsigned x=draw*24+texel*4+2;
            std::array<std::array<float,4>,4> pixel{}; float z=0;
            for(unsigned target=0;target<reads.size();++target)
                require(SUCCEEDED(reads[target].copyRgbaPixel(x,8,pixel[target])),"alpha-mask sampled MRT pixels");
            require(SUCCEEDED(depth.copyR32fPixel(x,8,z)),"alpha-mask sampled depth");
            if(!accepted[draw][texel])
            {
                require(z==1,"discarded mask fragment leaves native depth untouched");
                for(const auto& target:pixel) for(float value:target)
                    require(value==-2,"discarded mask fragment leaves all four MRTs untouched");
                continue;
            }
            const auto& drawTexture=source.textures()[source.draws()[draw].textureIndex];
            float sampledAlpha=alphas[texel]/255.f;
            if(drawTexture.format==SkyTextureFormat::LinearRGBA32F)
                std::memcpy(&sampledAlpha,drawTexture.mips[0].bytes.data()+texel*16+12,sizeof(sampledAlpha));
            require(sampledAlpha*(vertexAlpha/255.f)>=source.draws()[draw].alphaCutoff,
                "independent accepted alpha oracle uses texture times vertex alpha");
            for(unsigned channel=0;channel<3;++channel)
            {
                if(std::fabs(pixel[0][channel]-rgb[channel])>=.003f)
                    std::cerr<<"AlphaMask RGB draw="<<draw<<" texel="<<texel<<" channel="<<channel
                        <<" actual="<<pixel[0][channel]<<" expected="<<rgb[channel]<<std::endl;
                require(std::fabs(pixel[0][channel]-rgb[channel])<.003f,"mask sRGB texture times vertex RGB");
            }
            require(pixel[0][3]==0,"accepted alpha mask emits deferred diffuse alpha zero");
            for(float value:pixel[1]) require(value==0,"mask specular channels are zero despite nonzero vertex alpha");
            for(float value:pixel[3]) require(value==0,"mask emissive channels are zero");
            // Independent endpoint normal: the palette scales z by .5 while
            // translation cancels from (position+normal)-position.
            const float nx=draw?float(3/std::sqrt(13.0)):.6f;
            const float nz=draw?float(2/std::sqrt(13.0)):.8f;
            const float encoded=nx/std::sqrt(8*nz+8)+.5f;
            require(std::fabs(pixel[2][0]-encoded)<.00001f && pixel[2][1]==.5f &&
                pixel[2][2]==0 && std::fabs(pixel[2][3]-.34f)<.00001f,
                "mask normal uses static/rigged transforms, zero environment and atmosphere .34");
            require(z==(draw?.625f:.25f),"mask accepts exact independently transformed static/rigged depth");
        }
    };
    checkRaster(snapshot,128,{{{{false,false,true,true,true,true}},{{false,false,false,false,true,true}}}});
    // Real scene defaults .33 and .5 must remain independent. With vertex
    // alpha 192, a texture alpha 128 passes .33 and fails .5: this detects
    // both a hard-coded .5 cutoff and clipping only the texture's alpha.
    for(auto& draw:vertices) for(auto& vertex:draw) vertex.color[3]=192;
    sources[0].alphaCutoff=.33f; sources[1].alphaCutoff=.5f;
    GrassSnapshot defaults;
    require(defaults.capture({1223,1249,1259,1277},sources.data(),sources.size())==GrassCheck::Ready,
        "alpha-mask recaptures .33/.5 scene defaults");
    checkRaster(defaults,192,{{{{false,false,false,true,true,true}},{{false,false,false,false,false,true}}}});
    // Float texture alpha and unit vertex alpha give exact binary cutoff
    // edges without relying on implementation-dependent UNORM rounding.
    // RGB remains the same independent linear reference as the SRGBA case.
    const auto decode=[](float value)
        { return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f); };
    const std::array<float,6> exactAlphas{0,.25f,.5f,.625f,.75f,1};
    texture.format=SkyTextureFormat::LinearRGBA32F;
    texture.mips[0].bytes.resize(6*16);
    for(unsigned texel=0;texel<exactAlphas.size();++texel)
    {
        const std::array<float,4> rgba{decode(128.f/255.f),decode(64.f/255.f),1,exactAlphas[texel]};
        std::memcpy(texture.mips[0].bytes.data()+texel*16,rgba.data(),sizeof(rgba));
    }
    texture.revision=skyTextureContentRevision(texture);
    for(auto& draw:vertices) for(auto& vertex:draw) vertex.color[3]=255;
    sources[0].alphaCutoff=.5f; sources[1].alphaCutoff=.75f;
    GrassSnapshot exactBoundary;
    require(exactBoundary.capture({1223,1283,1289,1291},sources.data(),sources.size())==GrassCheck::Ready,
        "alpha-mask exact float cutoff recapture");
    checkRaster(exactBoundary,255,{{{{false,false,true,true,true,true}},{{false,false,false,false,true,true}}}});
    // clip(x) keeps x==0. One representable float step above the edge must
    // reject that fragment while retaining the next higher-alpha texel.
    sources[0].alphaCutoff=std::nextafter(.5f,1.f);
    sources[1].alphaCutoff=std::nextafter(.75f,1.f);
    GrassSnapshot aboveBoundary;
    require(aboveBoundary.capture({1223,1297,1301,1303},sources.data(),sources.size())==GrassCheck::Ready,
        "alpha-mask just-above-edge recapture");
    checkRaster(aboveBoundary,255,{{{{false,false,false,true,true,true}},{{false,false,false,false,false,true}}}});
    // Scene admission requires the viewer's real G-buffer formats. Keep the
    // preceding float MRT oracle separate from the HDR ownership boundary.
    config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
    GrassRenderer hdrRenderer;
    require(SUCCEEDED(hdrRenderer.create(device,queue,config,aboveBoundary,&diagnostics,TexturedMeshMode::AlphaMask)),
        "alpha-mask ViewerHDR scene pipeline creation");
    TerrainOutputSnapshot output;
    require(SUCCEEDED(hdrRenderer.record(aboveBoundary,view)) && SUCCEEDED(hdrRenderer.snapshot(output)) &&
        SUCCEEDED(hdrRenderer.submit()) && SUCCEEDED(hdrRenderer.wait(30000)),"alpha-mask immutable output snapshot retires");
    Frame frame; frame.number=aboveBoundary.identity().frame; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,{width,height},input,Opaque|Alpha) && input.coverage()==(Opaque|Alpha),
        "native alpha mask declares exact Opaque|Alpha geometry coverage");
    require(SUCCEEDED(renderer.record(aboveBoundary,view)) && SUCCEEDED(renderer.submit()) &&
        SUCCEEDED(renderer.wait(30000)),"alpha-mask retired identical source reused");
    require(renderer.resourceBuilds()==4 && renderer.targetGenerations()==1,
        "cutoff/color revisions rebuild owned source resources while targets are reused");
    std::cout<<"[PASS] Native PASS_ALPHA_MASK and RIGGED: per-draw .33/.5 and exact cutoff edges, texture/vertex alpha, four MRTs, skinning, depth holes and coverage"<<std::endl;
}
}
