// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_native_test
{
inline void runLegacyMaterialBudgetBoundaries()
{
    const auto bytes=LegacyMaterialLimits::maxTextureBytes;
    const auto maximum=std::numeric_limits<std::uint64_t>::max();
    require(LegacyMaterialLimits::maxDraws==4096 && LegacyMaterialLimits::maxVertices==4194304 &&
        LegacyMaterialLimits::maxIndices==12582912 && LegacyMaterialLimits::maxTextures==2048 &&
        LegacyMaterialLimits::maxSamplers==512 && bytes==2ull*1024*1024*1024,
        "legacy aggregate pool uses one centralized set of expanded scene bounds");
    require(legacyMaterialTextureBytesFit(0,bytes) && legacyMaterialTextureBytesFit(bytes,0) &&
        legacyMaterialTextureBytesFit(bytes-1,1),"legacy exact byte-budget boundary admitted without allocating two GiB");
    // Frame29767 owned 705 images when its next RGB8 1024x1024 mip0..5
    // texture crossed the old cap. These are logged byte counts, not payloads.
    constexpr std::uint64_t liveOwned=1069738644ull,liveIncoming=5591040ull,oldCap=1024ull*1024*1024;
    require(liveOwned<=oldCap && liveIncoming>oldCap-liveOwned &&
        liveOwned+liveIncoming==1075329684ull && legacyMaterialTextureBytesFit(liveOwned,liveIncoming),
        "reported 705-image legacy frame crosses old 1GiB cap and fits bounded 2GiB cap losslessly");
    require(legacyMaterialTextureBytesFit(bytes-liveIncoming,liveIncoming) &&
        !legacyMaterialTextureBytesFit(bytes-liveIncoming+1,liveIncoming),
        "reported six-mip RGB8 texture fits exactly remaining aggregate bytes and rejects one byte over");
    require(!legacyMaterialTextureBytesFit(bytes,1) && !legacyMaterialTextureBytesFit(0,bytes+1) &&
        !legacyMaterialTextureBytesFit(bytes+1,0) && !legacyMaterialTextureBytesFit(maximum,0) &&
        !legacyMaterialTextureBytesFit(1,maximum) && !legacyMaterialTextureBytesFit(bytes-1,maximum) &&
        !legacyMaterialTextureBytesFit(maximum,maximum),
        "legacy byte-budget overflow and unsigned wraparound rejected without large allocation");
    auto a=legacyFixture().textures[0],b=a;
    b.resource+=7; b.revision+=11; b.format=SkyTextureFormat::SRGBA8;
    b.mips[0].bytes[0]^=127; b.mips.push_back({2,2,std::vector<std::uint8_t>(16)});
    require(sameLegacyMaterialSampler(a,b),"point sampler dedup ignores unrelated image identity, pixels, format and inaccessible mips");
    a.filter=b.filter=SkyTextureFilter::Trilinear;
    require(!sameLegacyMaterialSampler(a,b),"trilinear sampler preserves different maximum accessible LOD");
    b=a; b.u=SkyTextureWrap::Mirror;
    require(!sameLegacyMaterialSampler(a,b),"distinct horizontal wrap cannot alias sampler descriptors");
    b=a; b.v=SkyTextureWrap::Clamp;
    require(!sameLegacyMaterialSampler(a,b),"distinct vertical wrap cannot alias sampler descriptors");
    b=a; b.filter=SkyTextureFilter::Linear;
    require(!sameLegacyMaterialSampler(a,b),"different filters cannot alias sampler descriptors");
    // Actual packet admission at the image bound uses tiny owned texels, not
    // a synthetic oversized payload or an expensive memory stress test.
    std::vector<SkyTextureSnapshot> images(LegacyMaterialLimits::maxTextures+1);
    for(std::size_t image=0;image<images.size();++image)
    {
        auto& texture=images[image]; texture.resource=10001+image; texture.revision=1;
        texture.filter=SkyTextureFilter::Point; texture.lastMip=0;
        texture.mips={{1,1,{17,29,43,255}}};
    }
    auto fixture=legacyFixture(); constexpr std::size_t imageDraws=(LegacyMaterialLimits::maxTextures+2)/3;
    std::vector<LegacyMaterialDrawSource> draws(imageDraws);
    for(std::size_t draw=0;draw<draws.size();++draw)
    {
        draws[draw]=fixture.source(13001+draw);
        for(unsigned role=0;role<3;++role) draws[draw].textures[role]=&images[draw*3+role];
    }
    draws.back().textures[2]=&images[0]; LegacyMaterialSnapshot packet;
    require(packet.capture({3101,1,3301,1},draws.data(),draws.size())==GrassCheck::Ready &&
        packet.textures().size()==LegacyMaterialLimits::maxTextures && packet.samplerTextureIndices().size()==1,
        "actual packet admits exactly 2048 tiny distinct images with one independent shared sampler");
    draws.back().textures[2]=&images.back();
    require(packet.capture({3101,1,3301,1},draws.data(),draws.size())==GrassCheck::Limit && !packet.ready() &&
        packet.textures().empty() && packet.samplerTextureIndices().empty(),
        "2049th owned image rejects atomically and clears both texture and sampler generation state");
    std::cout<<"[PASS] Legacy aggregate budgets: exact 2-GiB and logged 705-image/six-mip RGB8 byte boundaries, unsigned overflow rejection without huge allocation, exact2048/overflow2049 image admission, centralized geometry bounds and independent sampler identity"<<std::endl;
}
inline void runLegacyMaterialDistinctTextures(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    constexpr unsigned columns=24,rows=25,drawCount=columns*rows,tileSize=4;
    constexpr unsigned width=columns*tileSize,height=rows*tileSize;
    std::vector<LegacyFixture> fixtures(drawCount);
    std::vector<LegacyMaterialDrawSource> draws(drawCount);
    auto view=legacyView(drawCount); view.width=width; view.height=height;
    const std::array<SkyTextureFilter,8> filters{{SkyTextureFilter::Point,SkyTextureFilter::Point,
        SkyTextureFilter::Linear,SkyTextureFilter::Linear,SkyTextureFilter::Trilinear,
        SkyTextureFilter::Trilinear,SkyTextureFilter::Trilinear,SkyTextureFilter::Trilinear}};
    const std::array<SkyTextureWrap,8> wraps{{SkyTextureWrap::Repeat,SkyTextureWrap::Clamp,
        SkyTextureWrap::Repeat,SkyTextureWrap::Mirror,SkyTextureWrap::Repeat,
        SkyTextureWrap::Repeat,SkyTextureWrap::Clamp,SkyTextureWrap::Mirror}};
    const std::array<unsigned,8> mipCounts{{3,1,2,3,1,3,2,3}};
    const std::array<LegacyV2,3> offsets{{{{-.6f,.27f}},{{-.31f,.17f}},{{.11f,-.44f}}}};
    for(unsigned draw=0;draw<drawCount;++draw)
    {
        auto& fixture=fixtures[draw]; fixture=legacyFixture();
        for(unsigned role=0;role<3;++role)
        {
            const unsigned state=(draw*3+role)%8; auto& texture=fixture.textures[role];
            texture.resource=5001+draw*3+role; texture.filter=filters[state]; texture.u=texture.v=wraps[state];
            texture.mips.clear(); texture.lastMip=mipCounts[state]-1;
            for(unsigned level=0;level<mipCounts[state];++level)
            {
                SkyTextureMip mip; mip.width=mip.height=8u>>level; mip.bytes.resize(mip.width*mip.height*4);
                for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x)
                {
                    const auto pixel=(y*mip.width+x)*4;
                    const std::array<std::uint8_t,4> rgba=role==1?
                        std::array<std::uint8_t,4>{{static_cast<std::uint8_t>(105+(draw%13)+7*x+11*level),
                            static_cast<std::uint8_t>(87+(draw%17)+8*y+9*level),225,static_cast<std::uint8_t>(71+(draw%19)+13*x+7*y+17*level)}}:
                        std::array<std::uint8_t,4>{{static_cast<std::uint8_t>(21+(draw%37)+17*x+9*level),
                            static_cast<std::uint8_t>(33+(draw%29)+15*y+13*level),static_cast<std::uint8_t>(47+(draw%23)+9*x+7*y+11*level),
                            static_cast<std::uint8_t>(67+(draw%17)+11*x+9*y+15*level)}};
                    std::copy(rgba.begin(),rgba.end(),mip.bytes.begin()+pixel);
                }
                texture.mips.push_back(std::move(mip));
            }
            texture.revision=skyTextureContentRevision(texture);
            for(auto& vertex:fixture.vertices)
            {
                // Two repeats across four screen pixels: an 8x8 source has
                // rho=4 and exact implicit mip LOD two. Point/linear clamp to
                // base LOD; trilinear uses each source's explicit mip bound.
                const float u=(vertex.position[0]+1)*.5f,v=(vertex.position[1]+1)*.5f;
                vertex.uv[role]={{offsets[role][0]+2*u,offsets[role][1]+2*v}};
            }
        }
        draws[draw]=fixture.source(9001+draw);
        const auto column=draw%columns,row=draw/columns; auto& matrix=view.matrices[draw].modelViewProjection;
        matrix[0]=1.f/columns; matrix[3]=-1.f+(2*column+1.f)/columns;
        matrix[5]=1.f/rows; matrix[7]=1.f-(2*row+1.f)/rows;
    }
    LegacyMaterialSnapshot packet;
    require(packet.capture({3101,1,3301,1},draws.data(),draws.size())==GrassCheck::Ready &&
        packet.textures().size()==drawCount*3 && packet.textures().size()>512 && packet.samplerTextureIndices().size()==8,
        "1800 distinct images are deeply owned while exactly eight sampler states are deduplicated independently");
    for(unsigned draw=0;draw<drawCount;++draw) for(unsigned role=0;role<3;++role)
    {
        const auto& source=fixtures[draw].textures[role]; const auto& capturedDraw=packet.draws()[draw];
        require(capturedDraw.textureIndices[role]<packet.textures().size() &&
            capturedDraw.samplerIndices[role]<packet.samplerTextureIndices().size(),"independent image and sampler indices are in range");
        const auto& captured=packet.textures()[capturedDraw.textureIndices[role]];
        const auto& sampler=packet.textures()[packet.samplerTextureIndices()[capturedDraw.samplerIndices[role]]];
        require(captured.resource==source.resource && captured.revision==source.revision && captured.mips.size()==source.mips.size() &&
            captured.mips[0].bytes==source.mips[0].bytes,"distinct source images never alias their sampler representative's pixels");
        require(sampler.filter==source.filter && sampler.u==source.u && sampler.v==source.v &&
            (source.filter!=SkyTextureFilter::Trilinear || sampler.mips.size()==source.mips.size()),
            "shared sampler representative independently matches actual filter/wrap/accessible mip bound");
    }
    LegacyMaterialRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,legacyConfig(),packet)) && SUCCEEDED(renderer.record(packet,view)),
        "1800-image native packet fits separate texture and bounded 512-sampler descriptor heaps");
    LegacyReads reads; reads.record(device,renderer,width,height); packet.clear(); draws.clear(); view={};
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"distinct-texture GPU generation retires with caller packet destroyed");
    for(unsigned draw=0;draw<drawCount;++draw)
    {
        const unsigned x=(draw%columns)*tileSize+2,y=(draw/columns)*tileSize+1;
        const auto oracle=legacyOracle(fixtures[draw],legacyVertexOracle(fixtures[draw],legacyMatrices(),false),{{.625f,.625f}},-1,2);
        reads.compare(oracle,x,y,.4f,CloudTargetLayout::FloatDiagnostic,"1800-image independent sampler/filter/wrap/mip grid");
    }
    // Prove the selected samples can distinguish the historical texture-index
    // sampler bug and the two identical-wrap trilinear states' different LODs.
    auto shorter=fixtures[1]; const auto original=legacySample(shorter.textures[2],legacyRoleUv(shorter,2,{{.625f,.625f}}),2);
    shorter.textures[2].mips.resize(1); shorter.textures[2].lastMip=0;
    const auto wrongLod=legacySample(shorter.textures[2],legacyRoleUv(shorter,2,{{.625f,.625f}}),2);
    require(std::fabs(original[0]-wrongLod[0])>.01f || std::fabs(original[3]-wrongLod[3])>.01f,
        "mip-bounded sampler alias negative control exceeds MRT comparison tolerance");
    std::cout<<"[PASS] Legacy distinct image/sampler GPU grid: 600 draws / 1800 owned textures, eight independent point/linear/trilinear clamp/repeat/mirror/LOD states, every draw compared to scalar filtered mip oracle and decisive no-alias control"<<std::endl;
}
}
