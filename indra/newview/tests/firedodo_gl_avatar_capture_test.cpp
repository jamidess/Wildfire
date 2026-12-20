// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure controlled observations for rigid and45-row system-avatar source draws.
#include "../firedodo_gl_avatar_capture.h"
#pragma push_macro("main")
#undef main
#define main avatarUnusedPostCaptureMain
#include "firedodo_gl_post_bump_capture_test.cpp"
#undef main
#pragma pop_macro("main")
#include <cstring>

namespace avatar_capture_test {
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool value,const char* label) { ++checks; if(!value) throw std::runtime_error(label); }
struct Mock:post_bump_capture_test::Mock {
    int paletteSize=45; unsigned paletteType=0x8b52; bool linked=true,hasPalette=true,activeClothing=false;
    std::array<std::array<unsigned char,4>,4> mrtMasks{{{{1,1,1,1}},{{1,1,1,1}},{{1,1,1,1}},{{1,1,1,1}}}};
    std::array<bool,4> mrtBlend{}; unsigned paletteReads=0,integerQueries=0,blendColorReads=0;
    std::array<AvatarBlendTargetState,4> mrtBlendState{};
    std::array<float,4> sourceBlendConstant{{.25f,.5f,.75f,.8f}};
    std::vector<std::pair<unsigned,unsigned>> indexedBlendQueries;
    unsigned failIndexedTarget=std::numeric_limits<unsigned>::max(),failIndexedName=0;
    bool failBlendColor=false,failSubpixel=false;
    unsigned subpixelReads=0; int subpixelBits=8;
    std::function<void(unsigned,unsigned,int,int*,int*,unsigned*,char*)> glGetActiveUniform;
    std::function<void(unsigned,unsigned,int*)> glGetProgramiv;
    std::function<int(unsigned,const char*)> glGetAttribLocation;
    Mock() {
        depthWrite=1; enabled[0x8037]=enabled[0xbe2]=false; locations.erase("texture0"); locations.erase("texture1");
        locations["diffuseMap"]=6; unitsAt[6]=3; locations["minimum_alpha"]=9; uniforms[9]={}; uniforms[9][0]=.2f;
        locations["normal_matrix"]=13; uniforms[13]={{1,0,0,0,1,0,0,0,1}};
        for(unsigned row=0;row<45;++row) { locations["matrixPalette["+std::to_string(row)+"]"]=static_cast<int>(100+row);
            uniforms[static_cast<int>(100+row)]={{float(row)*.01f,float(row)+1,float(row)*-.02f,float(row)+4}}; }
        locations["gWindDir"]=10; locations["gSinWaveParams"]=11; locations["gGravity"]=12;
        uniforms[10]={{.1f,.2f,.3f,.4f}}; uniforms[11]={{7,8,9,-1}}; uniforms[12]={{0,0,-.7f,0}};
        const auto baseInteger=glGetIntegerv;
        glGetIntegerv=[this,baseInteger](unsigned name,int* out) {
            ++integerQueries;
            if(name==0x0d50) { ++subpixelReads; *out=subpixelBits; if(failSubpixel) error=0x502; }
            else baseInteger(name,out);
        };
        glGetIntegeri_v=[this](unsigned name,unsigned target,int* out) {
            indexedBlendQueries.emplace_back(target,name);
            if(target>=4 || (target==failIndexedTarget && name==failIndexedName)) { error=0x502; return; }
            const auto& blend=mrtBlendState[target];
            switch(name) {
            case 0x80c9: *out=static_cast<int>(blend.sourceRgb); break;
            case 0x80c8: *out=static_cast<int>(blend.destinationRgb); break;
            case 0x80cb: *out=static_cast<int>(blend.sourceAlpha); break;
            case 0x80ca: *out=static_cast<int>(blend.destinationAlpha); break;
            case 0x8009: *out=static_cast<int>(blend.equationRgb); break;
            case 0x883d: *out=static_cast<int>(blend.equationAlpha); break;
            default: error=0x500; break;
            }
        };
        glGetFloatv=[this](unsigned name,float* out) {
            if(name!=0x8005) { error=0x500; return; }
            ++blendColorReads; if(failBlendColor) { error=0x502; return; }
            std::copy(sourceBlendConstant.begin(),sourceBlendConstant.end(),out);
        };
        glGetBooleani_v=[this](unsigned name,unsigned target,unsigned char* out) {
            if(name!=0xc23||target>=4) { error=0x500; return; } std::copy(mrtMasks[target].begin(),mrtMasks[target].end(),out); };
        glIsEnabledi=[this](unsigned name,unsigned target) { if(name==0xbe2&&target<4) return static_cast<unsigned char>(mrtBlend[target]);
            if(name==0xc11&&target==0) return static_cast<unsigned char>(enabled[name]); error=0x500; return static_cast<unsigned char>(0); };
        glGetUniformfv=[this](unsigned p,int location,float* out) { if(p!=program||!uniforms.count(location)) { error=0x502; return; }
            if(location>=100&&location<145) ++paletteReads; std::copy_n(uniforms[location].begin(),16,out); };
        glGetProgramiv=[this](unsigned p,unsigned name,int* out) { if(p!=program) { error=0x501; return; }
            if(name==0x8b82) *out=linked; else if(name==0x8b86) *out=1; else if(name==0x8b87) *out=64; else error=0x500; };
        glGetActiveUniform=[this](unsigned p,unsigned at,int capacity,int* length,int* count,unsigned* type,char* name) {
            if(p!=program||at||capacity<20) { error=0x501; return; }
            const char* text=hasPalette?"matrixPalette[0]":"unrelated"; *length=static_cast<int>(std::strlen(text));
            *count=paletteSize; *type=paletteType; std::memcpy(name,text,static_cast<std::size_t>(*length)+1); };
        glGetAttribLocation=[this](unsigned p,const char* name) { if(p!=program) { error=0x501; return -1; }
            return std::string(name)=="clothing"&&activeClothing?5:-1; };
    }
};
struct Captured {
    AvatarDrawState state; AvatarDrawMatrices pose; unsigned texture=0,sampler=0; std::string diagnostic;
    bool capture(Mock& api,bool body=false,bool cloth=false,AvatarDrawScope scope=AvatarDrawScope::MainOpaque,bool transparentBody=false) {
        return captureAvatarDrawState(api,Mock::program,state,pose,texture,sampler,diagnostic,body,cloth,true,scope,transparentBody);
    }
    void dirty() { texture=sampler=999; pose.modelViewProjection[0]=8;
        pose.hasSourceProjectionGLZ=true; pose.sourceProjectionGLZ={{9,8,7,6}}; pose.sourceRasterSubpixelBits=7; }
    bool empty() const { return !texture&&!sampler&&pose.modelViewProjection==AvatarDrawMatrices{}.modelViewProjection&&
        !pose.hasSourceProjectionGLZ&&pose.sourceProjectionGLZ==std::array<float,4>{}&&!pose.sourceRasterSubpixelBits&&!diagnostic.empty(); }
};
static void reject(const std::function<void(Mock&)>& modify,const char* label,bool body=false,bool cloth=false) {
    Mock api; modify(api); Captured captured; captured.dirty(); const auto active=api.active;
    check(!captured.capture(api,body,cloth)&&captured.empty()&&api.active==active,label);
}
static void generationReject(const std::function<void(Mock&)>& modify,const char* label) {
    Mock api; api.mrtBlend[0]=true; modify(api); Captured captured; captured.dirty(); const auto active=api.active;
    check(!captured.capture(api,true,false,AvatarDrawScope::ImpostorGeneration,true)&&captured.empty()&&
        captured.state.scope==AvatarDrawScope::MainOpaque&&!captured.state.transparentBody&&!captured.state.blendEnabled&&
        captured.state.blends==AvatarDrawState{}.blends&&captured.state.blendConstant==AvatarDrawState{}.blendConstant&&api.active==active,label);
}
static void generation() {
    Mock api; api.mrtBlend={{false,true,false,true}};
    api.mrtBlendState[1].sourceRgb=0x0302; api.mrtBlendState[1].destinationRgb=0x0303;
    api.mrtBlendState[1].sourceAlpha=1; api.mrtBlendState[1].destinationAlpha=0; api.mrtBlendState[1].equationAlpha=0x8008;
    api.mrtBlendState[3].sourceRgb=0x0306; api.mrtBlendState[3].destinationRgb=0x0300;
    api.mrtBlendState[3].sourceAlpha=0x8003; api.mrtBlendState[3].destinationAlpha=0x8004;
    api.mrtBlendState[3].equationRgb=0x800B; api.mrtBlendState[3].equationAlpha=0x800A;
    api.mrtMasks[1]={{1,1,0,1}}; api.mrtMasks[3]={{0,1,1,0}};
    Captured output; check(output.capture(api,true,false,AvatarDrawScope::ImpostorGeneration,true)&&
        output.state.scope==AvatarDrawScope::ImpostorGeneration&&output.state.transparentBody&&output.state.blendEnabled&&
        !output.state.blends[0].enabled&&output.state.blends[1].enabled&&!output.state.blends[2].enabled&&output.state.blends[3].enabled&&
        output.state.blends[1].sourceRgb==0x0302&&output.state.blends[1].destinationRgb==0x0303&&output.state.blends[1].equationAlpha==0x8008&&
        output.state.blends[3].sourceRgb==0x0306&&output.state.blends[3].destinationRgb==0x0300&&output.state.blends[3].equationRgb==0x800B&&
        output.state.blends[3].sourceAlpha==0x8003&&output.state.blends[3].destinationAlpha==0x8004&&output.state.blends[3].equationAlpha==0x800A&&
        output.state.colorWriteMasks[1]==11&&output.state.colorWriteMasks[3]==6&&output.state.blendConstant==api.sourceBlendConstant,
        "explicit deferred generation owns independent enabled indexed MRT1/MRT3 factors equations masks and raw shared blend color");
    check(api.indexedBlendQueries.size()==12&&api.blendColorReads==1&&api.paletteReads==45&&
        std::all_of(api.indexedBlendQueries.begin(),api.indexedBlendQueries.end(),[](const auto& query){return query.first==1||query.first==3;})&&
        output.state.blends[0]==AvatarBlendTargetState{}&&output.state.blends[2]==AvatarBlendTargetState{},
        "all enabled targets including optional fourth are queried exactly once per field; disabled targets keep harmless defaults without factor queries");
    const auto capturedConstants=output.state.blendConstant; const auto capturedThird=output.state.blends[3];
    api.sourceBlendConstant={{1,0,0,0}}; api.mrtBlendState[3].sourceRgb=0;
    check(output.state.blendConstant==capturedConstants&&output.state.blends[3]==capturedThird,
        "captured blend factors and constants survive source mutation rather than retaining caller arrays");
    Mock unused; unused.glGetIntegeri_v={}; unused.glGetFloatv={}; Captured disabled;
    check(disabled.capture(unused,true,false,AvatarDrawScope::ImpostorGeneration)&&!disabled.state.blendEnabled&&
        disabled.state.blends==AvatarDrawState{}.blends&&disabled.state.blendConstant==AvatarDrawState{}.blendConstant&&unused.paletteReads==45,
        "unblended generation never requires unused indexed factors or blend color entry points");
    Mock masked; masked.glGetIntegeri_v={}; masked.glGetFloatv={}; Captured hair;
    check(hair.capture(masked,true,false,AvatarDrawScope::ImpostorGeneration,true)&&
        hair.state.transparentBody&&!hair.state.blendEnabled&&hair.state.minimumAlpha==.2f&&
        hair.state.blends==AvatarDrawState{}.blends&&masked.indexedBlendQueries.empty()&&masked.blendColorReads==0,
        "alpha-tested generation hair retains transparent mesh census with actual MRT blending disabled");
    Mock ordinary; ordinary.mrtBlend[3]=true; ordinary.glGetIntegeri_v={}; ordinary.glGetFloatv={}; Captured opaque;
    check(!opaque.capture(ordinary,true)&&opaque.empty()&&ordinary.indexedBlendQueries.empty()&&ordinary.blendColorReads==0,
        "default main opaque policy still refuses indexed fourth-target blending without needing generation observers");
    for(unsigned kind=0;kind<3;++kind) { Mock invalid; Captured rejected;
        const auto scope=kind==0?static_cast<AvatarDrawScope>(99):(kind==1?AvatarDrawScope::MainOpaque:AvatarDrawScope::ImpostorGeneration);
        const bool body=kind!=2; check(!rejected.capture(invalid,body,false,scope,true)&&rejected.empty()&&invalid.integerQueries==0&&invalid.paletteReads==0,
            "unknown scope or transparent main/rigid classification refuses before any source query");
    }
    generationReject([](Mock& a){a.glGetIntegeri_v={};},"enabled generation MRT requires indexed factor observer");
    generationReject([](Mock& a){a.glGetFloatv={};},"enabled generation MRT requires actual shared blend color observer");
    for(unsigned name:{0x80c9u,0x80c8u,0x80cbu,0x80cau,0x8009u,0x883du})
        generationReject([name](Mock& a){a.mrtBlend[3]=true;a.failIndexedTarget=3;a.failIndexedName=name;},
            "error querying each fourth-target RGB/alpha factor/equation clears all output state before publication");
    generationReject([](Mock& a){a.failBlendColor=true;},"shared blend-color query error clears prior indexed observations atomically");
    generationReject([](Mock& a){a.sourceBlendConstant[3]=std::numeric_limits<float>::quiet_NaN();},"nonfinite raw blend color refuses instead of fabricating native factor");
    generationReject([](Mock& a){a.sourceBlendConstant[0]=1.1f;},"out-of-range blend color refuses source state instead of silently clamping");
    generationReject([](Mock& a){a.mrtBlendState[0].sourceRgb=0x88f9;},"unsupported dual-source blend factor refuses instead of translated fallback");
    generationReject([](Mock& a){a.mrtBlendState[0].equationAlpha=0;},"unrepresented indexed alpha equation refuses");
    generationReject([](Mock& a){a.mrtBlend[3]=true;a.mrtBlendState[0].sourceRgb=0x8001;a.mrtBlendState[3].sourceRgb=0x8003;},
        "unequal shared RGB constant color and constant alpha cannot collapse into one native OM vector");
    Mock corrected; corrected.mrtBlend[3]=true; corrected.failIndexedTarget=3; corrected.failIndexedName=0x883d; Captured retry;
    check(!retry.capture(corrected,true,false,AvatarDrawScope::ImpostorGeneration,true)&&retry.empty(),"partial fourth-target generation observer fails initially");
    corrected.failIndexedTarget=std::numeric_limits<unsigned>::max();
    check(retry.capture(corrected,true,false,AvatarDrawScope::ImpostorGeneration,true)&&retry.state.blends[3].enabled&&corrected.blendColorReads==1,
        "same outputs capture corrected actual indexed source after failed partial generation query");
    Mock alphaConstant; alphaConstant.mrtBlend[0]=true; alphaConstant.mrtBlendState[0].sourceRgb=0x8003; Captured alpha;
    check(alpha.capture(alphaConstant,true,false,AvatarDrawScope::ImpostorGeneration,true)&&
        alpha.state.blendConstant==alphaConstant.sourceBlendConstant&&avatarNativeBlendConstant(alpha.state)==std::array<float,4>{{.8f,.8f,.8f,.8f}},
        "raw GL constant alpha remains owned while native RGB vector conversion explicitly replicates alpha");
    std::cout<<"[PASS] Deferred impostor generation indexed blend CPU/mock: separate MRT factors/equations/constants, main opaque guards retained, no GL/device"<<std::endl;
}
static void run() {
    Mock api; Captured rigid;
    check(rigid.capture(api)&&rigid.texture==301&&rigid.sampler==17&&api.active==static_cast<int>(Mock::texture0+12),
        "rigid avatar observes actual nonzero linked texture/sampler and restores active unit");
    check(rigid.pose.textureMatrix[3]==.375f&&rigid.pose.modelViewProjection[10]==.5f&&rigid.pose.modelViewProjection[11]==.5f&&
        !rigid.pose.body&&!rigid.pose.cloth&&rigid.state.minimumAlpha==.2f&&rigid.state.colorWriteMasks==std::array<std::uint8_t,4>{{15,15,15,15}},
        "rigid source owns synced clip/normal/texture/raw cutoff and four indexed MRT masks");
    Mock noUnused; noUnused.locations.erase("projection_matrix"); noUnused.locations.erase("modelview_matrix");
    noUnused.glGetProgramiv={}; noUnused.glGetActiveUniform={}; noUnused.glGetAttribLocation={}; Captured simple;
    check(simple.capture(noUnused)&&noUnused.paletteReads==0,"rigid source never requires unused body palette/projection/modelview/cloth controls");
    Mock body; body.locations.erase("modelview_projection_matrix"); body.locations.erase("normal_matrix"); body.locations.erase("texture_matrix0");
    body.locations.erase("modelview_matrix"); Captured weighted;
    check(weighted.capture(body,true)&&body.paletteReads==45&&weighted.pose.body&&!weighted.pose.cloth&&
        weighted.pose.palette[44][3]==48&&weighted.pose.palette[30][2]==body.uniforms[130][2]&&weighted.pose.textureMatrix==AvatarDrawMatrices{}.textureMatrix,
        "body owns all 45 raw linked bank rows already in eye space and literal untransformed UV without objectSkin conversion");
    body.uniforms[144][3]=99; check(weighted.pose.palette[44][3]==48,"captured raw palette tail survives later source uniform mutation");
    Mock cloth; cloth.activeClothing=true; Captured wind;
    check(wind.capture(cloth,true,true)&&wind.pose.cloth&&wind.pose.wind==std::array<float,4>{{.1f,.2f,.3f,.4f}}&&wind.pose.sine[3]==-1&&wind.pose.gravity[2]==-.7f,
        "active linked cloth owns wind/sine/gravity regardless of UI define value 0 or 1");
    Mock masks; masks.mrtMasks[2]={{1,0,1,0}}; masks.depthWrite=0; masks.enabled[0xb44]=false; Captured raster;
    check(raster.capture(masks)&&raster.state.colorWriteMasks[2]==5&&!raster.state.depthWrite&&!raster.state.cullEnabled,
        "represented depth/cull and independent target2 mask are preserved rather than normalized");
    reject([](Mock& a){a.current=43;},"different source current program rejects atomically");
    reject([](Mock& a){a.glGetUniformfv={};},"missing source query entry point rejects");
    reject([](Mock& a){a.locations.erase("normal_matrix");},"rigid actual normal transform is required");
    reject([](Mock& a){a.locations.erase("projection_matrix");},"body projection is required",true);
    reject([](Mock& a){a.glGetProgramiv={};},"body needs linked palette reflection",true);
    reject([](Mock& a){a.paletteSize=44;},"short linked avatar palette refuses guessed 45 rows",true);
    reject([](Mock& a){a.paletteSize=46;},"wrong linked avatar palette capacity rejects",true);
    reject([](Mock& a){a.paletteType=0x8b51;},"FLOAT_VEC3 cannot masquerade as source float4 banks",true);
    reject([](Mock& a){a.hasPalette=false;},"unrelated linked uniform cannot supply avatar palette",true);
    reject([](Mock& a){a.linked=false;},"unlinked body program rejects before palette reads",true);
    reject([](Mock& a){a.locations.erase("matrixPalette[44]");},"actual last linked row is required even after short source upload",true);
    reject([](Mock& a){a.uniforms[144][0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite retained tail rejects",true);
    reject([](Mock& a){a.activeClothing=true;},"active cloth cannot be silently disabled",true);
    reject([](Mock&) {},"inactive cloth cannot be silently enabled",true,true);
    reject([](Mock& a){a.activeClothing=true;a.locations.erase("gWindDir");},"active cloth needs actual wind",true,true);
    reject([](Mock& a){a.activeClothing=true;a.uniforms[11][0]=std::numeric_limits<float>::infinity();},"nonfinite active sine controls reject",true,true);
    reject([](Mock& a){a.uniforms[9][0]=1.01f;},"unsupported raw minimum alpha rejects");
    reject([](Mock& a){a.mrtBlend[3]=true;},"independently blended fourth target rejects instead of dropping source state");
    reject([](Mock& a){a.enabled[0xb90]=true;},"unrepresented stencil refuses");
    reject([](Mock& a){a.enabled[0x8037]=true;},"system avatar does not inherit unrelated emboss offset");
    reject([](Mock& a){a.enabled[0xc11]=true;a.scissor[2]=99;},"clipping scissor refuses expanded coverage");
    reject([](Mock& a){a.depthRange[1]=.75;},"source depth-range mismatch rejects");
    reject([](Mock& a){a.integers[0x935d]=0x935f;},"source clip-depth mismatch rejects");
    reject([](Mock& a){a.uniforms[4][0]=1;},"active mirror clipping rejects");
    reject([](Mock& a){a.textures[3]=0;},"unbound source image refuses invented material");
    reject([](Mock& a){a.unitsAt[6]=a.limit;},"out-of-range linked sampler unit refuses");
    reject([](Mock& a){a.failBinding=true;},"binding query error restores active unit");
    reject([](Mock& a){a.failRestore=true;},"active-unit restoration error prevents publication");
    Mock corrected; Captured retry; corrected.paletteSize=44; check(!retry.capture(corrected,true),"wrong body array initially rejects"); corrected.paletteSize=45;
    check(retry.capture(corrected,true)&&corrected.paletteReads==45,"corrected body source retries atomically on same outputs");
    std::vector<AvatarVertex> vertices(4); for(auto& v:vertices) { v.normal={{0,0,1}}; v.uv={{.25f,.5f}}; }
    vertices[3].normal={}; vertices[3].uv[0]=std::numeric_limits<float>::quiet_NaN(); std::vector<std::uint32_t> indices{0,2,1};
    check(compactAvatarIndexedVertices(vertices,indices)==GrassCheck::Ready&&vertices.size()==3,"unused invalid source slots compact away before admission without changing used attributes");
    SkyTextureSnapshot image; image.resource=image.revision=1; image.role=SkyTextureRole::Environment; image.format=SkyTextureFormat::LinearRGBA8;
    SkyTextureMip mip; mip.width=mip.height=1; mip.bytes={128,64,32,255}; image.mips.push_back(mip); AvatarDrawSource source;
    source.resource=source.revision=1; source.vertices=vertices.data(); source.vertexCount=vertices.size(); source.indices=indices.data(); source.indexCount=indices.size(); source.texture=&image;
    AvatarSnapshot packet; check(packet.capture({1,1,1,1},&source,1)==GrassCheck::Ready,"valid raw compacted avatar source remains independently owned");
    vertices[0].normal={}; check(packet.capture({1,1,1,1},&source,1)==GrassCheck::InvalidData&&!packet.ready(),"used zero normal rejects with no invented normal recovery");
    vertices[0].normal={{0,0,1}}; vertices[0].uv[0]=std::numeric_limits<float>::quiet_NaN();
    check(packet.capture({1,1,1,1},&source,1)==GrassCheck::InvalidData&&!packet.ready(),"used nonfinite UV rejects with no donor recovery");
    // The optional witness receives the original linked GL words only after
    // complete success. It must not reconstruct GL projection from rounded
    // native clip matrices, or perform additional GL state reads.
    for(bool bodyMode:{false,true}) {
        Mock observed,ordinary; Captured got,control;
        const auto name=bodyMode?"projection_matrix":"modelview_projection_matrix";
        const auto location=observed.locations[name];
        const std::array<float,16> expected{{1.25f,.13f,.37f,.11f,.24f,2.5f,.63f,.17f,
            .31f,.41f,-1.007f,-1.f,.19f,.23f,-1.777f,-0.f}};
        observed.uniforms[location]=expected; ordinary.uniforms[ordinary.locations[name]]=expected;
        std::array<float,16> raw{}; raw.fill(-77.f);
        check(captureAvatarDrawState(observed,Mock::program,got.state,got.pose,got.texture,got.sampler,
            got.diagnostic,bodyMode,false,true,AvatarDrawScope::ImpostorGeneration,false,&raw),
            "optional witness accepts rigid/body effective source uniform without extra native policy");
        check(std::memcmp(raw.data(),expected.data(),sizeof(raw))==0,
            "witness preserves exact column-major raw GL words including negative zero");
        check(control.capture(ordinary,bodyMode,false,AvatarDrawScope::ImpostorGeneration)&&
            got.pose.modelViewProjection==control.pose.modelViewProjection&&got.state.minimumAlpha==control.state.minimumAlpha&&
            got.texture==control.texture&&got.sampler==control.sampler&&observed.integerQueries==ordinary.integerQueries&&
            observed.paletteReads==ordinary.paletteReads,
            "optional witness changes neither native transform/state nor existing state-query count");
        Mock failed; failed.failRestore=true; Captured rejected; std::array<float,16> prior{}; prior.fill(-99.f); const auto sentinel=prior;
        check(!captureAvatarDrawState(failed,Mock::program,rejected.state,rejected.pose,rejected.texture,rejected.sampler,
            rejected.diagnostic,bodyMode,false,true,AvatarDrawScope::ImpostorGeneration,false,&prior)&&prior==sentinel,
            "late capture failure leaves caller diagnostic projection untouched");
    }
    // Optional source precision never changes admission of ordinary captured
    // rendering. The owned original row is published only with full success.
    for(bool bodyMode:{false,true}) {
        Mock mainApi,sourceApi; Captured mainOutput,sourceOutput;
        check(mainOutput.capture(mainApi,bodyMode)&&!mainOutput.pose.hasSourceProjectionGLZ&&
            mainOutput.pose.sourceProjectionGLZ==std::array<float,4>{}&&!mainOutput.pose.sourceRasterSubpixelBits&&
            mainApi.subpixelReads==0,
            "ordinary main capture keeps absent source metadata and performs no subpixel query");
        const auto location=sourceApi.locations[bodyMode?"projection_matrix":"modelview_projection_matrix"];
        sourceApi.uniforms[location][2]=.37f; sourceApi.uniforms[location][6]=-.63f;
        sourceApi.uniforms[location][10]=-1.007f; sourceApi.uniforms[location][14]=-1.777f;
        const std::array<float,4> expected{{.37f,-.63f,-1.007f,-1.777f}};
        check(sourceOutput.capture(sourceApi,bodyMode,false,AvatarDrawScope::ImpostorGeneration)&&
            sourceOutput.pose.hasSourceProjectionGLZ&&sourceOutput.pose.sourceProjectionGLZ==expected&&
            sourceOutput.pose.sourceRasterSubpixelBits==8&&sourceApi.subpixelReads==1,
            "source capture owns exact column-major GL Z words and one actual raster precision query");
        sourceApi.uniforms[location][2]=99;
        check(sourceOutput.pose.sourceProjectionGLZ==expected,"owned source row survives mutation of original GL uniform storage");
        Mock late; late.failRestore=true; Captured failed; failed.dirty();
        check(!failed.capture(late,bodyMode,false,AvatarDrawScope::ImpostorGeneration)&&failed.empty()&&late.subpixelReads==1,
            "late source failure clears all owned row/precision metadata without partial publication");
    }
    for(int precision:{0,-1,4,7,9,31}) {
        Mock unknown; unknown.subpixelBits=precision; Captured output;
        check(output.capture(unknown,true,false,AvatarDrawScope::ImpostorGeneration)&&output.pose.hasSourceProjectionGLZ&&
            output.pose.sourceRasterSubpixelBits==static_cast<unsigned>((std::max)(precision,0))&&unknown.subpixelReads==1,
            "unknown precision remains an owned optional observation and never rejects original rendering");
    }
    Mock precisionError; precisionError.failSubpixel=true; Captured optionalError;
    check(optionalError.capture(precisionError,true,false,AvatarDrawScope::ImpostorGeneration)&&
        optionalError.pose.hasSourceProjectionGLZ&&!optionalError.pose.sourceRasterSubpixelBits&&precisionError.subpixelReads==1,
        "only optional precision query's own error disables raster adjustment while complete capture continues");
    Mock earlyFailure; earlyFailure.failUniform="mirror_flag"; Captured early;
    check(!early.capture(earlyFailure,true,false,AvatarDrawScope::ImpostorGeneration)&&early.empty()&&earlyFailure.subpixelReads==0,
        "unrelated earlier query error is not consumed by optional precision observation");
    generation();
    std::cout<<"[PASS] System avatar GL capture CPU/mock="<<checks<<" GLcalls=mock GPU=0 sourceBindingsMutated=0"<<std::endl;
}
}
int main() { avatar_capture_test::run(); return 0; }
