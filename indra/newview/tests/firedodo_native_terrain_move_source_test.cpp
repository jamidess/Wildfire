// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-owned original assets only. The inherited fake performs no GL calls.
#define main inheritedSkyTextureCaptureMain
#include "firedodo_gl_sky_texture_capture_test.cpp"
#undef main
#include "../firedodo_native_reflection_probe_viewer_capture.h"
#include <functional>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace terrain_move_test
{
using namespace firedodo_native;
unsigned checks=0;
void need(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
TerrainTexture image(TerrainTextureRole role,Id resource)
{
    TerrainTexture value;value.resource=resource;value.role=role;
    value.u=TerrainTextureWrap::Mirror;value.v=TerrainTextureWrap::Clamp;
    value.filter=TerrainTextureFilter::Trilinear;value.hasLastMip=true;value.lastMip=1;
    value.swizzle={{TerrainTextureComponent::Blue,TerrainTextureComponent::Red,TerrainTextureComponent::One,TerrainTextureComponent::Green}};
    for(unsigned level=0;level<2;++level)
    {
        TerrainTextureMip mip;mip.width=mip.height=4u>>level;mip.bytes.resize(std::size_t(mip.width)*mip.height*4);
        for(std::size_t at=0;at<mip.bytes.size();++at)mip.bytes[at]=static_cast<std::uint8_t>((at*17u+resource+level)%251u);
        value.mips.push_back(std::move(mip));
    }
    value.revision=terrainTextureContentRevision(value);return value;
}
bool sameImage(const TerrainTexture& a,const TerrainTexture& b)
{
    if(std::tie(a.resource,a.revision,a.role,a.format,a.u,a.v,a.filter,a.swizzle,a.hasLastMip,a.lastMip)!=
        std::tie(b.resource,b.revision,b.role,b.format,b.u,b.v,b.filter,b.swizzle,b.hasLastMip,b.lastMip) || a.mips.size()!=b.mips.size())return false;
    for(std::size_t at=0;at<a.mips.size();++at)
        if(a.mips[at].width!=b.mips[at].width || a.mips[at].height!=b.mips[at].height || a.mips[at].bytes!=b.mips[at].bytes)return false;
    return true;
}
bool sameImages(const std::vector<TerrainTexture>& a,const std::vector<TerrainTexture>& b)
{
    if(a.size()!=b.size())return false;
    for(std::size_t at=0;at<a.size();++at)if(!sameImage(a[at],b[at]))return false;
    return true;
}
std::vector<const std::uint8_t*> pointers(const std::vector<TerrainTexture>& images)
{
    std::vector<const std::uint8_t*> result;
    for(const auto& texture:images)for(const auto& mip:texture.mips)result.push_back(mip.bytes.data());
    return result;
}
bool sameMaterial(const TerrainMaterialState& a,const TerrainMaterialState& b)
{
    if(std::tie(a.mode,a.paint,a.pbrDetailMode,a.pbrPlanarSampleCount,a.pbrTriplanarBlendFactor,a.legacyDetailScale,a.pbrDetailScale,
        a.regionScale,a.objectPlaneS,a.objectPlaneT,a.parcelOwnershipOverlay)!=
        std::tie(b.mode,b.paint,b.pbrDetailMode,b.pbrPlanarSampleCount,b.pbrTriplanarBlendFactor,b.legacyDetailScale,b.pbrDetailScale,
        b.regionScale,b.objectPlaneS,b.objectPlaneT,b.parcelOwnershipOverlay))return false;
    for(unsigned at=0;at<4;++at)
    {
        const auto& x=a.slots[at];const auto& y=b.slots[at];
        if(std::tie(x.baseColor,x.metallic,x.roughness,x.emissive,x.minimumAlpha,x.offset,x.scale,x.rotation)!=
            std::tie(y.baseColor,y.metallic,y.roughness,y.emissive,y.minimumAlpha,y.offset,y.scale,y.rotation))return false;
    }
    return true;
}
bool sameSnapshot(const TerrainSnapshot& a,const TerrainSnapshot& b)
{
    const auto& x=a.identity();const auto& y=b.identity();
    if(a.status()!=b.status() || std::tie(x.frame,x.epoch,x.resource,x.revision)!=std::tie(y.frame,y.epoch,y.resource,y.revision) ||
        !sameMaterial(a.material(),b.material()) || !sameImages(a.textures(),b.textures()) || a.materialBatchCount()!=b.materialBatchCount() ||
        a.vertices().size()!=b.vertices().size() || a.indices()!=b.indices() || a.draws().size()!=b.draws().size())return false;
    for(std::size_t at=0;at<a.vertices().size();++at)
    {
        const auto& p=a.vertices()[at];const auto& q=b.vertices()[at];
        if(std::tie(p.position,p.normal,p.tangent,p.uv0,p.uv1)!=std::tie(q.position,q.normal,q.tangent,q.uv0,q.uv1))return false;
    }
    for(std::size_t at=0;at<a.draws().size();++at)
    {
        const auto& p=a.draws()[at];const auto& q=b.draws()[at];
        if(std::tie(p.resource,p.revision,p.firstIndex,p.indexCount,p.model,p.previousModel,p.historyValid,p.materialBatch)!=
            std::tie(q.resource,q.revision,q.firstIndex,q.indexCount,q.model,q.previousModel,q.historyValid,q.materialBatch))return false;
    }
    return true;
}
struct Fixture
{
    TerrainIdentity identity{71,1,902,3};TerrainMaterialState material;
    TerrainGeometrySnapshot geometry;TerrainFrameView view;
    std::vector<TerrainTexture> images;
    explicit Fixture(bool pbr=false)
    {
        material.objectPlaneS={{.0625f,0,.125f,.25f}};material.objectPlaneT={{0,.0625f,.25f,-.125f}};
        material.legacyDetailScale=.125f;material.pbrDetailScale=.75f;material.regionScale=512;
        material.pbrPlanarSampleCount=3;material.pbrTriplanarBlendFactor=3.5f;
        for(unsigned slot=0;slot<4;++slot)
        {
            auto& value=material.slots[slot];value.baseColor={{.2f,.4f,.6f,.8f}};
            value.metallic=.1f*float(slot);value.roughness=.25f+.1f*float(slot);value.emissive={{.2f,.1f,.05f}};
            value.minimumAlpha=.3f;value.offset={{.2f,-.1f}};value.scale={{.5f,1.5f}};value.rotation=.125f*float(slot);
        }
        if(pbr){material.mode=TerrainMode::PbrMaterials;material.paint=TerrainPaintMode::PaintMap;}
        const unsigned first=pbr?static_cast<unsigned>(TerrainTextureRole::BaseColor0):0u;
        const unsigned last=pbr?static_cast<unsigned>(TerrainTextureRole::PaintMap):static_cast<unsigned>(TerrainTextureRole::AlphaRamp);
        for(unsigned role=first;role<=last;++role)images.push_back(image(static_cast<TerrainTextureRole>(role),100+role));
        std::array<TerrainVertex,3> vertices{};vertices[1].position={{1,0,.25f}};vertices[2].position={{0,1,.5f}};
        vertices[1].uv0={{.25f,.75f}};vertices[2].uv1={{.5f,.125f}};
        const std::array<std::uint32_t,3> indices{{0,2,1}};
        TerrainDrawSource source;source.resource=903;source.revision=5;source.vertices=vertices.data();source.vertexCount=vertices.size();
        source.indices=indices.data();source.indexCount=indices.size();source.selectedIndexCount=3;
        source.model[12]=4;source.previousModel[12]=3.5f;source.historyValid=true;
        need(geometry.capture(identity,&source,1)==TerrainCheck::Ready,"authored terrain geometry uses production validation");
        view.width=view.height=256;TerrainDrawMatrices pose;
        for(unsigned axis=0;axis<4;++axis)pose.modelView[axis*5]=pose.modelViewProjection[axis*5]=pose.normalTransform[axis*5]=1;
        view.matrices={pose};
    }
};
void ownership()
{
    for(bool pbr:{false,true})
    {
        Fixture f(pbr);const auto original=f.images;const auto* outer=f.images.data();const auto originalPointers=pointers(f.images);
        TerrainSnapshot copied,moved;
        need(copied.capture(f.identity,f.material,f.images.data(),f.images.size(),f.geometry)==TerrainCheck::Ready && sameImages(copied.textures(),original),
            "old const-copy terrain capture preserves exact legacy/PBR multi-mip source content");
        const auto copyPointers=pointers(copied.textures());
        need(copyPointers.size()==originalPointers.size() && std::equal(copyPointers.begin(),copyPointers.end(),originalPointers.begin(),
            [](const auto* a,const auto* b){return a!=b;}),"old const-copy API owns a distinct buffer for every original mip");
        need(moved.capture(f.identity,f.material,std::move(f.images),f.geometry)==TerrainCheck::Ready && f.images.empty(),
            "new production move-owned API consumes the caller vector only on success");
        need(moved.textures().data()==outer && pointers(moved.textures())==originalPointers && sameSnapshot(moved,copied),
            "new API transfers outer and every mip owner without copying pixels or changing material, sampler, swizzle or geometry");
        need(sameMaterial(moved.material(),f.material) && sameImages(moved.textures(),original),
            "moved material state and all original multi-mip descriptors and bytes remain exact");
        ProbeSourceContext context;context.identity={1,71,81,91,0};context.frame=f.identity.frame;context.defaultEnvironment=true;
        context.resolution=64;context.sourceExtent={256,256};context.nearClip=.25f;context.resetFade=1;context.baseAmbiance=1;
        ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
        ReflectionProbeViewerCapture actor;
        need(actor.beginSameLevelDefault(context,config,{1,2,3,71,4,5},1),"real default capture actor begins an independent typed source scope");
        ReflectionProbeFaceObservation camera;camera.frame=context.frame;camera.extent=context.sourceExtent;camera.nearClip=context.nearClip;
        camera.origin=context.origin;camera.profile=reflectionProbeSourceProfile(config,context.phase);
        need(actor.cameraSameLevelDefault(camera),"terrain transfer uses its actual typed default source camera");
        actor.beginTerrain(f.identity.resource);actor.terrainSnapshot=std::move(moved);actor.terrainView=f.view;actor.terrainMaterialReady=true;
        actor.finishTerrain(f.identity.resource);
        need(!actor.failed && !actor.terrainPool && actor.scene()->terrain.size()==1 &&
            actor.scene()->terrain[0].snapshot.textures().data()==outer && pointers(actor.scene()->terrain[0].snapshot.textures())==originalPointers &&
            sameSnapshot(actor.scene()->terrain[0].snapshot,copied),"real finishTerrain moves the same pixel owners into source scene without another image copy");
        copied.clear();
        need(sameImages(actor.scene()->terrain[0].snapshot.textures(),original),"source scene's transferred images survive destruction of the independent copy");
    }
}
void invalidInputs()
{
    struct Mutation {const char* label;TerrainCheck expected;std::function<void(Fixture&)> change;};
    const std::vector<Mutation> mutations{
        {"identity",TerrainCheck::InvalidIdentity,[](Fixture& f){f.identity.revision=0;}},
        {"frame",TerrainCheck::InvalidIdentity,[](Fixture& f){++f.identity.frame;}},
        {"epoch",TerrainCheck::InvalidIdentity,[](Fixture& f){++f.identity.epoch;}},
        {"geometry",TerrainCheck::InvalidIdentity,[](Fixture& f){f.geometry.clear();}},
        {"material-mode",TerrainCheck::Unsupported,[](Fixture& f){f.material.mode=static_cast<TerrainMode>(99);}},
        {"material-overlay",TerrainCheck::Unsupported,[](Fixture& f){f.material.parcelOwnershipOverlay=true;}},
        {"material-scale",TerrainCheck::InvalidData,[](Fixture& f){f.material.regionScale=0;}},
        {"material-tier",TerrainCheck::Unsupported,[](Fixture& f){f.material.pbrDetailMode=1;}},
        {"empty-textures",TerrainCheck::Missing,[](Fixture& f){f.images.clear();}},
        {"missing-role",TerrainCheck::Missing,[](Fixture& f){f.images.pop_back();}},
        {"duplicate-role",TerrainCheck::InvalidData,[](Fixture& f){f.images.push_back(f.images.front());}},
        {"unknown-role",TerrainCheck::Unsupported,[](Fixture& f){f.images[0].role=static_cast<TerrainTextureRole>(99);}},
        {"texture-identity",TerrainCheck::InvalidIdentity,[](Fixture& f){f.images[0].revision=0;}},
        {"texture-swizzle",TerrainCheck::Unsupported,[](Fixture& f){f.images[0].swizzle[0]=static_cast<TerrainTextureComponent>(99);}},
        {"texture-bytes",TerrainCheck::InvalidData,[](Fixture& f){f.images[0].mips[0].bytes.pop_back();}},
        {"mip-extent",TerrainCheck::InvalidData,[](Fixture& f){f.images[0].mips[1].width=3;}},
        {"texture-count",TerrainCheck::Limit,[](Fixture& f){const auto sample=f.images.front();f.images.resize(TerrainSnapshot::maxTextures+1,sample);}}
    };
    for(bool pbr:{false,true})for(const auto& mutation:mutations)
    {
        Fixture previous(pbr),bad(pbr);TerrainSnapshot moved,copied;
        need(moved.capture(previous.identity,previous.material,previous.images.data(),previous.images.size(),previous.geometry)==TerrainCheck::Ready &&
            copied.capture(previous.identity,previous.material,previous.images.data(),previous.images.size(),previous.geometry)==TerrainCheck::Ready,
            "invalid recapture begins with independently valid prior snapshots");
        const auto old=moved;const auto oldPointers=pointers(moved.textures());const auto* oldOuter=moved.textures().data();
        mutation.change(bad);const auto input=bad.images;const auto inputPointers=pointers(bad.images);const auto* inputOuter=bad.images.data();
        const auto movedCheck=moved.capture(bad.identity,bad.material,std::move(bad.images),bad.geometry);
        const auto copiedCheck=copied.capture(bad.identity,bad.material,bad.images.data(),bad.images.size(),bad.geometry);
        if(movedCheck!=mutation.expected || copiedCheck!=mutation.expected)std::cerr<<"case="<<mutation.label<<" pbr="<<pbr<<" moved="<<unsigned(movedCheck)<<" copied="<<unsigned(copiedCheck)<<'\n';
        need(movedCheck==mutation.expected && copiedCheck==mutation.expected,"copy and move APIs reject the same invalid identity, geometry, material and texture matrix");
        need(sameSnapshot(moved,old) && moved.textures().data()==oldOuter && pointers(moved.textures())==oldPointers,
            "new failed move capture leaves the previous ready snapshot and exact pixel owners unchanged");
        need(sameImages(bad.images,input) && bad.images.data()==inputOuter && pointers(bad.images)==inputPointers,
            "new failed move capture never consumes or modifies any caller image owner");
        need(!copied.ready() && copied.status()==mutation.expected,"old copy API retains its original clear-on-failure contract");
    }
}
// The original fake uses1024..32. Override just its authored asset extent and
// pixel producer to replay the actual2048..64 RGB8 six-level shape, not a GPU.
struct SourceApi
{
    static void level(GLuint texture,GLint mip,GLenum name,GLint* output)
    {
        if(name==GL_TEXTURE_WIDTH || name==GL_TEXTURE_HEIGHT){require(texture==41 && mip>=0 && mip<6,"known source mip query");*output=2048>>mip;}
        else MockApi::level(texture,mip,name,output);
    }
    static void image(GLuint texture,GLint mip,GLenum format,GLenum type,GLsizei bytes,void* output)
    {
        require(texture==41 && mip>=0 && mip<6 && format==GL_RGBA && type==GL_UNSIGNED_BYTE,"actual RGB8 readback expands to RGBA8");
        const auto extent=2048u>>static_cast<unsigned>(mip);const auto pixels=extent*extent;
        require(bytes==static_cast<GLsizei>(pixels*4u) && active->packBuffer==0 && active->pack[0]==1,"source readback receives exact tightly-packed budget");
        for(std::size_t at=1;at<active->pack.size();++at)require(active->pack[at]==0,"source pack row state normalized");
        auto* target=static_cast<std::uint8_t*>(output);
        for(unsigned at=0;at<pixels;++at){std::memcpy(target+at*4,active->pixels.data()+(at%2)*3,3);target[at*4+3]=255;}
        ++active->imageCalls;++active->imageCallsPerLevel[static_cast<std::size_t>(mip)];
    }
    decltype(&MockApi::integer) glGetTextureParameteriv=&MockApi::integer;
    decltype(&MockApi::real) glGetTextureParameterfv=&MockApi::real;
    decltype(&level) glGetTextureLevelParameteriv=&level;
    decltype(&MockApi::bind) glBindBuffer=&MockApi::bind;
    decltype(&image) glGetTextureImage=&image;
};
void budgets()
{
    constexpr std::uint64_t remaining=30818000,chainBytes=22364160;
    TextureFixture fixture;active=&fixture;fixture.internalFormat=GL_RGB8;fixture.mipmapped=fixture.liveBoundaryTexture=true;
    const auto pack=fixture.pack;SourceApi api;SkyTextureSnapshot output;std::string diagnostic;
    const auto read=[&](std::uint64_t budget){return captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,41,output,&diagnostic,nullptr,budget);};
    need(read(remaining/2)==SkyTextureCheck::Limit && fixture.imageCalls==0 && output.mips.empty() &&
        diagnostic.find("reason=aggregate-byte-limit")!=std::string::npos && diagnostic.find("width=2048 height=2048")!=std::string::npos,
        "actual original texture helper reproduces live half-budget refusal before first16,777,216-byte read");
    for(const auto budget:{remaining,chainBytes,(std::numeric_limits<std::uint64_t>::max)()})
    {
        const auto before=fixture.imageCalls;
        need(read(budget)==SkyTextureCheck::Ready && fixture.imageCalls==before+6 && output.mips.size()==6,
            "full remaining, exact and maximal budgets admit all six actual source mips");
        std::uint64_t actual=0;bool exact=true;
        for(unsigned level=0;level<6;++level){const auto& mip=output.mips[level];const auto extent=2048u>>level;actual+=mip.bytes.size();
            exact=exact && mip.width==extent && mip.height==extent && mip.bytes.size()==std::size_t(extent)*extent*4 &&
                mip.bytes[0]==17 && mip.bytes[1]==63 && mip.bytes[2]==129 && mip.bytes[3]==255;}
        need(actual==chainBytes && exact && output.validate()==SkyTextureCheck::Ready,"owned six-level source shape preserves every extent and defined RGB/alpha expansion");
        need(fixture.pack==pack && fixture.packBuffer==23,"original asset reads restore every poisoned pack/PBO state");
    }
    const auto before=fixture.imageCalls;const auto perLevel=fixture.imageCallsPerLevel;
    need(read(chainBytes-1)==SkyTextureCheck::Limit && fixture.imageCalls==before+5 && fixture.imageCallsPerLevel[5]==perLevel[5] && output.mips.empty(),
        "one byte short rejects the last original mip before its read and publishes no partial chain");
    const auto beforeZero=fixture.imageCalls;
    need(read(0)==SkyTextureCheck::Limit && fixture.imageCalls==beforeZero && output.mips.empty(),"zero budget rejects before image allocation/readback");
    Fixture f;TerrainSnapshot moved;
    need(moved.capture(f.identity,f.material,std::move(f.images),f.geometry)==TerrainCheck::Ready,"small transferred terrain produces real final payload");
    ProbeEnvironmentBatch environment;environment.observed=true;ReflectionProbeSourceTerrainBatch batch;
    batch.snapshot=std::move(moved);batch.view=f.view;environment.terrain.push_back(std::move(batch));
    std::size_t payload=0,exact=0;
    need(ProbeSourcePayloadLimits::maxFaceBytes==2048ull*1024ull*1024ull &&
        ProbeSourcePayloadLimits::validFaceBytes(256u*1024u*1024u) && SkyTextureSnapshot::maxBytes==64ull*1024*1024 &&
        TerrainTexture::maxBytes==64ull*1024*1024 && probeEnvironmentPayload(environment,payload) && payload<ProbeSourcePayloadLimits::maxFaceBytes,
        "production retained-environment helper has a 2GiB hard ceiling, selectable historical 256MiB and unchanged 64MiB image bound");
    need(probeEnvironmentPayload(environment,exact,payload) && exact==payload && !probeEnvironmentPayload(environment,exact,payload-1),
        "final retained payload admits its exact measured size and rejects one byte short after ownership transfer");
    need(probeEnvironmentPayload(environment,exact,256u*1024u*1024u) && exact==payload,
        "same moved original terrain retains its explicit historical256MiB helper admission");
    ReflectionProbeViewerCapture actor;ProbeSourceContext context;context.identity={1,71,81,91,0};context.frame=71;context.defaultEnvironment=true;
    context.resolution=64;context.sourceExtent={256,256};context.nearClip=.25f;context.resetFade=1;context.baseAmbiance=1;
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    need(actor.beginSameLevelDefault(context,config,{1,2,3,71,4,5},1),"real source actor begins checked reservation overflow control");
    const auto available=actor.remainingSource();
    need(!actor.reserveSource((std::numeric_limits<std::size_t>::max)(),2) && actor.remainingSource()==available && actor.failed,
        "real source count-times-stride overflow cannot wrap remaining budget or consume a reservation");
    active=nullptr;
}
}
int main()
{
    try
    {
        terrain_move_test::ownership();terrain_move_test::invalidInputs();terrain_move_test::budgets();
        std::cout<<"[PASS] Terrain move-owned source CPU controls: "<<terrain_move_test::checks
            <<"; original pixel owners transferred, old copy semantics retained, exact live-budget replay; GLContext=0 GPUExecuted=0 fullSceneComplete=0\n";
        return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
