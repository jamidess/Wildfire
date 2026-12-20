// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded legacy MATERIAL/BLEND spatial probes, using complete unchanged GL
// providers/materialV/F and the accepted frozen terminal equations.
#pragma push_macro("main")
#undef main
#define main legacySpatialUnusedSsrMain
#include "firedodo_native_legacy_ssr_test.cpp"
#undef main
#pragma pop_macro("main")

namespace legacy_spatial_test {
namespace accepted=legacy_ssr_test;
namespace frozen=firedodo_native_test;
namespace common=mesh_spatial_test;
namespace gl=spatial_alpha_test::gl_oracle;
using accepted::info; using accepted::samplers; using accepted::clears;
using accepted::parameters; using accepted::history; using accepted::probe; using accepted::alpha; using accepted::lighting;
using accepted::Scene; using accepted::Pixels; using accepted::Pixel; using accepted::Image; using accepted::Alpha; using accepted::History;
using Data=pbr_spatial_test::Data;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,deferredPairs=0,alphaPairs=0,activeDeferred=0,activeAlpha=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Stock:accepted::Stock {
    const Data* spatial=nullptr;
    using Result=accepted::Stock::Result;
    void bank(const TerrainPbrLightingSnapshot& pbr,std::array<GLuint,2>& arrays) {
        if(!spatial) { accepted::Stock::bank(pbr,arrays); return; }
        const auto packet=spatial->capture(); std::vector<unsigned char> bytes(static_cast<std::size_t>(blockSize),0);
        const auto put=[&](GLint at,const void* from,std::size_t size) { require(at>=0&&static_cast<std::size_t>(at)+size<=bytes.size(),"legacy spatial original UBO write bounds"); std::memcpy(bytes.data()+at,from,size); };
        for(std::size_t i=0;i<spatial->volume.influences.size();++i) { const auto& p=spatial->volume.influences[i]; const GLint n=static_cast<GLint>(i);
            put(offsets[0]+n*64,p.box.data(),sizeof(p.box)); put(offsets[1]+n*16,p.sphere.data(),sizeof(p.sphere));
            put(offsets[2]+n*16,p.parameters.data(),sizeof(p.parameters)); put(offsets[3]+n*16,p.index.data(),sizeof(p.index));
            if(p.index[1]>=0&&!p.neighbors.empty()) put(offsets[4]+p.index[1]*16,p.neighbors.data(),p.neighbors.size()*sizeof(std::int32_t)); }
        for(unsigned i=0;i<256;++i) put(offsets[5]+static_cast<GLint>(i)*16,&spatial->volume.buckets[i],4);
        const GLint count=static_cast<GLint>(spatial->volume.influences.size()); put(offsets[6],&count,4);
        api.glBindBuffer(GL_UNIFORM_BUFFER,ubo); api.glBufferData(GL_UNIFORM_BUFFER,blockSize,bytes.data(),GL_STATIC_DRAW); api.glBindBufferBase(GL_UNIFORM_BUFFER,0,ubo);
        glGenTextures(2,arrays.data());
        api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,arrays[0]);
        for(unsigned level=0;level<packet.defaultRadiance().mips().size();++level) {
            const auto& mip=packet.defaultRadiance().mips()[level]; const std::size_t cubeValues=static_cast<std::size_t>(mip.width)*mip.height*24;
            std::vector<float> values(packet.defaultRadiance().arrayCubes()*cubeValues,0); std::copy(mip.rgba.begin(),mip.rgba.end(),values.begin());
            for(const auto& local:packet.localRadiance().cubes()) std::copy(local.mips[level].rgba.begin(),local.mips[level].rgba.end(),values.begin()+local.cubeIndex*cubeValues);
            api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,static_cast<GLint>(level),GL_RGBA32F,mip.width,mip.height,packet.defaultRadiance().arrayCubes()*6,0,GL_RGBA,GL_FLOAT,values.data()); }
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(packet.defaultRadiance().mips().size()-1));
        for(GLenum wrap:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,wrap,GL_CLAMP_TO_EDGE);
        api.glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,arrays[1]); const auto& ambient=packet.ambient().irradiance(); const auto& mip=ambient.cubes()[0].mips[0];
        const std::size_t cubeValues=static_cast<std::size_t>(mip.width)*mip.height*24; std::vector<float> values(ambient.arrayCubes()*cubeValues,0);
        for(const auto& cube:ambient.cubes()) std::copy(cube.mips[0].rgba.begin(),cube.mips[0].rgba.end(),values.begin()+cube.cubeIndex*cubeValues);
        api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,0,GL_RGBA32F,mip.width,mip.height,ambient.arrayCubes()*6,0,GL_RGBA,GL_FLOAT,values.data());
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        for(GLenum wrap:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,wrap,GL_CLAMP_TO_EDGE);
        api.glUniform1i(api.glGetUniformLocation(program,"reflectionProbes"),3); api.glUniform1i(api.glGetUniformLocation(program,"irradianceProbes"),4);
        f("max_probe_lod",packet.maxProbeLod()); api.glUniformMatrix3fv(api.glGetUniformLocation(program,"env_mat"),1,GL_TRUE,packet.ambient().environmentTransform().data());
    }
    void configure(const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const History& source,const SsrParameters& p,
        std::array<GLuint,2>& cubes,std::array<GLuint,2>& textures,bool disableSsr,const AlphaBlendAtmosphereParameters* fog=nullptr) {
        api.glUseProgram(program); api.glUniform1i(api.glGetUniformLocation(program,"cube_snapshot"),disableSsr?1:0);
        api.glUniform1i(api.glGetUniformLocation(program,"classic_mode"),light.classicMode>=.5f?1:0); api.glUniform1i(api.glGetUniformLocation(program,"sun_up_factor"),1);
        v3("sun_dir",light.lightDirection); v3("moon_dir",light.lightDirection); v3("lightnorm",light.lightNorm); v3("sunlight_color",light.sunlight); v3("moonlight_color",light.sunlight);
        v3("ambient_color",light.ambient); v3("blue_density",light.blueDensity); f("haze_density",light.hazeDensity); f("cloud_shadow",light.cloudShadow); f("density_multiplier",light.densityMultiplier);
        f("max_y",light.maxY); f("sky_sunlight_scale",light.skySunlightScale); f("sky_ambient_scale",light.skyAmbientScale);
        const auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{}; v3("blue_horizon",atmosphere.blueHorizon); v3("glow",atmosphere.glow); f("haze_horizon",atmosphere.hazeHorizon);
        f("distance_multiplier",atmosphere.distanceMultiplier); f("sun_moon_glow_factor",atmosphere.sunMoonGlowFactor); f("sky_hdr_scale",atmosphere.skyHdrScale);
        v4("waterFogColor",atmosphere.waterFogColor); f("waterFogDensity",atmosphere.waterFogDensity); f("waterFogKS",atmosphere.waterFogKS); f("mirror_flag",0);
        for(const auto& setting:std::array<std::pair<const char*,float>,6>{{{"iterationCount",p.iterationCount},{"rayStep",p.rayStep},{"distanceBias",p.distanceBias},
            {"depthRejectBias",p.depthRejectBias},{"glossySampleCount",p.glossySampleCount},{"adaptiveStepMultiplier",p.adaptiveStepMultiplier}}}) f(setting.first,setting.second);
        const std::array<float,2> resolution{{float(side),float(side)}}; vec2(api.glGetUniformLocation(program,"screen_res"),1,resolution.data());
        matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_FALSE,p.projection.data()); matrix(api.glGetUniformLocation(program,"inv_modelview_delta"),1,GL_FALSE,p.inverseModelViewDelta.data());
        auto inverse=p.inverseProjection; for(unsigned c=0;c<4;++c) { inverse[8+c]=p.inverseProjection[8+c]*.5f; inverse[12+c]=p.inverseProjection[8+c]*.5f+p.inverseProjection[12+c]; }
        matrix(api.glGetUniformLocation(program,"inv_proj"),1,GL_FALSE,inverse.data()); bank(pbr,cubes);
        std::vector<float> color(side*side*4),depth(side*side); for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto from=y*side+x,to=(side-1-y)*side+x;
            for(unsigned c=0;c<4;++c) color[to*4+c]=source.color[from][c]/(c<3?source.owner->preExposure():1.f); depth[to]=source.depth[from]; }
        glGenTextures(2,textures.data());
        const auto wrap=[](SsrTextureWrap v) { return v==SsrTextureWrap::Repeat?GL_REPEAT:(v==SsrTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE5+role); glBindTexture(GL_TEXTURE_2D,textures[role]);
            glTexImage2D(GL_TEXTURE_2D,0,role==0?GL_RGBA16F:GL_R32F,side,side,0,role==0?GL_RGBA:GL_RED,GL_FLOAT,role==0?color.data():depth.data());
            const bool linear=role==0?p.colorLinear:p.depthLinear; glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(role==0?p.colorWrapU:p.depthWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(role==0?p.colorWrapV:p.depthWrapV)); }
        api.glUniform1i(api.glGetUniformLocation(program,"sceneMap"),5); api.glUniform1i(api.glGetUniformLocation(program,"sceneDepth"),6);
    }
    Result read() {
        Result result; for(unsigned role=0;role<4;++role) { std::vector<float> bottom(side*side*4); glReadBuffer(GL_COLOR_ATTACHMENT0+role); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c) { const auto value=bottom[((side-1-y)*side+x)*4+c];
                if(role==0) result.terminal.pixels[y*side+x][c]=value; else result.environment[role-1][y*side+x][c]=value; } }
        glReadBuffer(GL_COLOR_ATTACHMENT0); require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual complete unchanged legacy SSR GL execution clean"); return result;
    }
    void renderState() { api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glBindVertexArray(vao); glViewport(0,0,side,side);
        glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); }
    Result deferred(const Scene& scene,const TerrainLightingParameters& light,const History& source,const SsrParameters& p,bool disabled=false) {
        program=programs[2]; std::array<GLuint,2> cubes{},historyTextures{}; configure(light,scene.pbr,source,p,cubes,historyTextures,disabled);
        std::array<std::vector<float>,3> input; for(auto& plane:input) plane.resize(side*side*4);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x,to=((side-1-y)*side+x)*4;
            const auto eye=common::decodedEye(scene,x,y),n=common::decodedNormal(scene,at); auto ambient=common::atmosphericAmbient(n,light);
            if(light.classicMode==0) { const float gray=ambient[0]*.2126f+ambient[1]*.7152f+ambient[2]*.0722f; ambient={{gray,gray,gray}}; }
            for(unsigned c=0;c<3;++c) { input[0][to+c]=eye[c]; input[1][to+c]=n[c]; input[2][to+c]=ambient[c]; }
            input[0][to+3]=scene.planes[2][at][2]; input[1][to+3]=scene.planes[1][at][3]; }
        std::array<GLuint,3> textures{}; glGenTextures(3,textures.data()); for(unsigned role=0;role<3;++role) { api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,textures[role]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,input[role].data()); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api.glUniform1i(api.glGetUniformLocation(program,std::array<const char*,3>{{"oraclePosition","oracleNormal","oracleAmbient"}}[role]),role); }
        renderState(); glDrawArrays(GL_TRIANGLES,0,3); const auto result=read(); glDeleteTextures(3,textures.data()); glDeleteTextures(2,cubes.data()); glDeleteTextures(2,historyTextures.data()); return result;
    }
    Result forward(const Alpha& input,const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const History& source,const SsrParameters& p,
        const AlphaBlendAtmosphereParameters* fog=nullptr,unsigned mode=0,bool disabled=false) {
        program=programs[input.skinned?1:0]; std::array<GLuint,2> cubes{},historyTextures{}; configure(light,pbr,source,p,cubes,historyTextures,disabled,fog);
        api.glUniform1i(api.glGetUniformLocation(program,"observerMode"),mode); v4("specular_color",input.material.specularColor); f("env_intensity",input.material.envIntensity); f("emissive_brightness",input.material.emissiveBrightness);
        v4("waterPlane",input.state.waterPlane); f("waterSign",input.state.waterSign); auto mvp=input.pose.modelViewProjection;
        for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=input.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        if(input.skinned) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(input.pose.skin.joints.size()),GL_FALSE,input.pose.skin.joints[0].data());
        const auto lights=input.hasLights?input.lights:LegacyAlphaLights{}; vec4(api.glGetUniformLocation(program,"light_position"),8,lights.position[0].data()); vec4(api.glGetUniformLocation(program,"light_attenuation"),8,lights.attenuation[0].data());
        std::array<float,24> direction{},diffuse{}; for(unsigned i=0;i<8;++i) for(unsigned c=0;c<3;++c) { direction[i*3+c]=lights.direction[i][c]; diffuse[i*3+c]=lights.diffuse[i][c]; }
        vec3(api.glGetUniformLocation(program,"light_direction"),8,direction.data()); vec3(api.glGetUniformLocation(program,"light_diffuse"),8,diffuse.data());
        std::array<GLuint,4> textures{}; glGenTextures(4,textures.data()); for(unsigned role=0;role<4;++role) { api.glActiveTexture(role<3?GL_TEXTURE0+role:GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D,textures[role]);
            const auto& image=role<3?input.textures[role]:pbr.legacyLightFunc; const auto& mip=image.mips[0]; require(image.format==SkyTextureFormat::LinearRGBA32F,"forward legacy actual GL uses original encoded raw float material/LUT");
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,role==3?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,role==3?GL_CLAMP_TO_EDGE:GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,role==3?GL_CLAMP_TO_EDGE:GL_REPEAT);
            api.glUniform1i(api.glGetUniformLocation(program,std::array<const char*,4>{{"diffuseMap","bumpMap","specularMap","lightFunc"}}[role]),role<3?role:7); }
        struct Vertex { std::array<float,3> position,normal; std::array<float,4> tangent,color,weights; std::array<std::array<float,2>,3> uv; };
        std::array<Vertex,6> vertices{}; for(unsigned i=0;i<6;++i) { const auto& from=input.vertices[input.indices[i]]; auto& to=vertices[i]; to.position=from.position; to.normal=from.normal;
            to.tangent=from.tangent; to.weights=from.weights; to.uv=from.uv; for(unsigned c=0;c<4;++c) to.color[c]=from.color[c]/255.f; }
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto bind=[&](const char* name,unsigned size,std::size_t offset) { const auto index=attribute(program,name); if(index<0) return;
            enable(index); pointer(index,size,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset)); enabled.push_back(index); };
        bind("position",3,offsetof(Vertex,position)); bind("normal",3,offsetof(Vertex,normal)); bind("tangent",4,offsetof(Vertex,tangent)); bind("diffuse_color",4,offsetof(Vertex,color)); bind("weight4",4,offsetof(Vertex,weights));
        for(unsigned role=0;role<3;++role) bind(std::array<const char*,3>{{"texcoord0","texcoord1","texcoord2"}}[role],2,offsetof(Vertex,uv)+role*2*sizeof(float));
        renderState(); glDrawArrays(GL_TRIANGLES,0,6); const auto result=read(); for(auto index:enabled) disable(index); api.glDeleteBuffers(1,&buffer);
        glDeleteTextures(4,textures.data()); glDeleteTextures(2,cubes.data()); glDeleteTextures(2,historyTextures.data()); return result;
    }
};

static void cpu() {
    Data data; auto packet=data.capture(); const auto localHash=packet.localRadiance().contentHash();
    check(packet.validFor(801)&&!packet.validFor(802)&&packet.ambient().volume().influences().size()==3&&packet.localRadiance().cubes().size()==2,
        "legacy spatial receives actual sparse default0/local3/9 packet, exact generation and complete mip chains");
    auto owned=packet; packet.clear(); data.volume.influences.clear();
    check(!packet.ready()&&owned.ready()&&owned.localRadiance().contentHash()==localHash,"legacy spatial packet survives original volume/mip/cube owner destruction");
    Data empty; empty.volume.influences.resize(1); packet=empty.capture();
    check(packet.ready()&&packet.localRadiance().emptyValidated()&&packet.localRadiance().cubes().empty(),"explicit default-only local bank is validated, not a missing packet");
    PbrProbeResources resources; check(resources.create(nullptr,owned)==E_INVALIDARG&&!resources.ready(),"legacy spatial native resource admission needs canonical device");
    for(unsigned kind=0;kind<4;++kind) {
        Data original; auto ambient=original.ambient(); auto global=original.defaultRadiance(); auto local=original.localRadiance();
        if(kind==0) ambient=original.ambient(802); else if(kind==1) local=original.localRadiance(801,2); else if(kind==2) global.clear(); else local.clear();
        packet=owned; check(packet.capture(std::move(ambient),std::move(global),std::move(local),3)!=PbrProbeCheck::Ready&&!packet.ready(),
            "invalid spatial source frame/revision/missing arrays clears old legacy generation atomically");
    }
    std::cout<<"[PASS] Legacy spatial CPU ownership/source/default-empty checks="<<cpuChecks<<std::endl;
}
static TerrainPbrLightingSnapshot defaultProbe(const Data& data) {
    auto pbr=accepted::probe(); const auto packet=data.capture(); pbr.radiance=packet.defaultRadiance();
    const auto& zero=packet.ambient().irradiance().cubes()[0];
    require(zero.cubeIndex==0&&pbr.irradiance.capture(801,1,92501,1,zero.mips)==WaterProbeCheck::Ready,"matching actual default irradiance cube ownership");
    const auto& influence=data.volume.influences[0]; pbr.defaultProbeCenterEye={{influence.sphere[0],influence.sphere[1],influence.sphere[2]}};
    pbr.irradianceScale=influence.parameters[0]; pbr.radianceScale=influence.parameters[1]; pbr.maxProbeLod=data.maxLod; pbr.environmentTransform=data.volume.environment;
    return pbr;
}
static Pixels deferredDraw(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const TerrainLightingParameters& light,
    const frozen::LegacyLightingFixture& controls,const PbrProbeSnapshot* supplied,const SsrInput* historyInput=nullptr,History* retireOwner=nullptr,SsrInput* retireInput=nullptr) {
    auto pbr=scene.pbr; auto spatial=supplied?*supplied:PbrProbeSnapshot{}; auto ssr=historyInput?*historyInput:SsrInput{};
    TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,controls.ao);
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"legacy spatial actual deferred list");
    TerrainLightingDiagnosticFrame output; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    const auto hr=ssr_test::record(output,device,commands.list(),scene,light,&pbr,supplied?&spatial:nullptr,historyInput?&ssr:nullptr,&diagnostic,true,&shadow,&ao);
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<"Legacy spatial deferred "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid()&&output.spatialProbeInfluenceCount()==(supplied?supplied->ambient().volume().influences().size():0)&&
        output.ssrEnabled()==(historyInput!=nullptr),"native legacy deferred captures local/default volume and optional SSR telemetry");
    CloudReadback read; require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color())),"legacy spatial actual terminal half HDR readback");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"second fence holds legacy spatial deferred consumer");
    std::weak_ptr<const SsrSceneHistory> weak=ssr.history; if(retireOwner) retireOwner->owner.reset(); if(retireInput) *retireInput={}; pbr={}; spatial.clear(); ssr={}; shadow={}; ao={};
    if(historyInput) require(!weak.expired(),"legacy spatial deferred retains destroyed native history until second fence");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"legacy spatial native cube/volume/history owners retire only after consumer fence");
    return common::readImage(read);
}
static Image alphaDraw(ID3D12Device* device,ID3D12CommandQueue* queue,Alpha input,const TerrainLightingParameters& light,TerrainPbrLightingSnapshot pbr,
    const PbrProbeSnapshot* supplied,const SsrInput* historyInput=nullptr,const AlphaBlendAtmosphereParameters* fog=nullptr,
    V4 background={{0,0,0,0}},bool occluder=false,const DirectionalShadowRenderer* shadows=nullptr,History* retireOwner=nullptr,SsrInput* retireInput=nullptr) {
    auto packet=frozen_pbr::snapshot({input}); auto camera=frozen_pbr::view({input}); auto spatial=supplied?*supplied:PbrProbeSnapshot{};
    auto ssr=historyInput?*historyInput:SsrInput{}; auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{};
    LegacyAlphaSceneRecorder owner; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    const auto hr=owner.create(device,packet,camera,light,&diagnostic,fog?&atmosphere:nullptr,&pbr,nullptr,shadows,historyInput?&ssr:nullptr,supplied?&spatial:nullptr);
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<"Legacy spatial BLEND "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&owner.ready()&&owner.spatialProbesEnabled()==(supplied!=nullptr)&&owner.spatialProbeLevel()==(supplied?3u:0u)&&
        owner.spatialProbeInfluenceCount()==(supplied?supplied->ambient().volume().influences().size():0)&&owner.spatialReflectionDrawCount()==(supplied?1u:0u)&&
        owner.riggedSpatialReflectionDrawCount()==(supplied&&input.skinned?1u:0u)&&owner.ssrEnabled()==(historyInput!=nullptr),
        "successful actual static/weighted legacy local reflection telemetry represents classic and modern consumers");
    packet.clear(); camera={}; pbr={}; spatial.clear(); input={}; atmosphere={}; frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"legacy spatial native forward list"); const auto clear=accepted::info->GetNumStoredMessages();
    target.clear(commands.list(),background,occluder); accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(owner.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,0)==E_INVALIDARG&&!owner.recorded(),"invalid empty range leaves spatial upload generation retryable");
    require(SUCCEEDED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&owner.recorded(),"legacy spatial replay survives caller texture/volume/geometry/skin destruction");
    require(FAILED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"legacy spatial immutable forward generation refuses duplicate replay");
    std::weak_ptr<const SsrSceneHistory> weak=ssr.history;
    return alpha_ssr_test::retiredReadback(device,queue,target,commands,[&] { if(retireOwner) retireOwner->owner.reset(); if(retireInput) *retireInput={}; ssr={}; if(historyInput) require(!weak.expired(),"legacy spatial+SSR forward retains last native history owner through second fence"); });
}
static void compareDeferred(const Pixels& actual,const Scene& scene,const frozen::LegacyFixture& input,const TerrainLightingParameters& light,
    const frozen::LegacyLightingFixture& controls,const Stock::Result& reference,const char* label) {
    accepted::compareDeferred(actual,scene,input,light,controls,reference,label); ++deferredPairs;
}
static void compareAlpha(const Image& actual,const Alpha& input,const TerrainLightingParameters& light,const Stock::Result& reference,const char* label,
    V4 background={{0,0,0,0}},bool occluder=false) { accepted::compareAlpha(actual,input,light,reference,label,background,occluder); ++alphaPairs; }
static unsigned differences(const Pixels& a,const Pixels& b,float minimum=.002f) {
    unsigned count=0; for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) count+=std::fabs(a[at][c]-b[at][c])>minimum; return count;
}
static unsigned differences(const Image& a,const Image& b,float minimum=.002f) { return differences(a.pixels,b.pixels,minimum); }
static void parity(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto history=accepted::history(device,queue,.3f); Data ordinary; const auto pbr=defaultProbe(ordinary); auto p=accepted::parameters(pbr); p.poisson=stock.poisson;
    // Full captured selector scenarios preserve original automatic/manual,
    // rotated box suppression, neighbors/order, camera-depth buckets, scales,
    // volume weights and environment basis without a scalar probe replacement.
    frozen::LegacyLightingFixture controls;
    for(unsigned kind=0;kind<12;++kind) {
        Data data; data.volume=spatial_alpha_test::scenario(kind); data.directional=kind==11; const auto packet=data.capture(); stock.spatial=&data;
        const bool weighted=kind%2!=0,masked=kind==4; const auto fixture=accepted::material(kind%2?1u:0u,masked);
        auto scene=accepted::produce(device,queue,fixture,weighted,controls); scene.pbr=pbr; const auto light=accepted::lighting(kind%3==0);
        const auto reference=stock.deferred(scene,light,history,p,true); const auto actual=deferredDraw(device,queue,scene,light,controls,&packet);
        legacy_spatial_test::compareDeferred(actual,scene,fixture,light,controls,reference,"actual native legacy material spatial selector/volume/cubes and frozen terminal equation");
        const auto alpha=accepted::alpha(weighted,kind%2?1u:0u); const auto forward=stock.forward(alpha,light,pbr,history,p,nullptr,0,true);
        legacy_spatial_test::compareAlpha(alphaDraw(device,queue,alpha,light,pbr,&packet),alpha,light,forward,"complete unchanged materialV/F local legacy radiance and mapped/animated/weighted inputs");
    }
    // Require a strong local signal independently for every consumer/mode,
    // rather than relying on default-heavy selector cases accidentally passing.
    Data local; local.volume.influences.resize(2); auto& manual=local.volume.influences[1]; manual.index[3]=1; manual.sphere={{0,0,-1,4}};
    local.directional=true; const auto packet=local.capture(); stock.spatial=&local;
    for(bool weighted:{false,true}) for(bool classic:{false,true}) {
        const auto light=accepted::lighting(classic); const auto fixture=accepted::decisiveMaterial(); auto scene=accepted::produce(device,queue,fixture,weighted); scene.pbr=pbr;
        const auto reference=stock.deferred(scene,light,history,p,true); const auto actual=deferredDraw(device,queue,scene,light,controls,&packet);
        legacy_spatial_test::compareDeferred(actual,scene,fixture,light,controls,reference,"strong actual local legacy MATERIAL static/weighted modern/classic");
        const auto count=differences(actual,deferredDraw(device,queue,scene,light,controls,nullptr)); require(count>0,"actual local opaque radiance contributes beyond matching default-only native path"); activeDeferred+=count;
        const auto alpha=accepted::alpha(weighted,1u); const auto forward=stock.forward(alpha,light,pbr,history,p,nullptr,0,true); const auto image=alphaDraw(device,queue,alpha,light,pbr,&packet);
        legacy_spatial_test::compareAlpha(image,alpha,light,forward,"strong local legacy BLEND reflection static/weighted modern/classic");
        const auto alphaCount=differences(image,alphaDraw(device,queue,alpha,light,pbr,nullptr)); require(alphaCount>0,"actual local transparent reflection contributes beyond original default-only radiance"); activeAlpha+=alphaCount;
        if(classic) for(unsigned at=0;at<side*side;++at) { auto n=common::decodedNormal(scene,at); const auto ambient=common::atmosphericAmbient(n,light);
            for(unsigned c=0;c<3;++c) frozen_pbr::close(reference.environment[0][at][c],ambient[c],"classic keeps atmosphere ambient while sampling spatial legacy radiance",.000003f); }
    }
    // Glossy LOD is independent of legacy perfect-env LOD0. Every actual
    // material pixel is checked at the original frozen terminal bound.
    std::array<Stock::Result,3> mips; std::array<frozen::LegacyFixture,3> mipFixtures; stock.spatial=&local;
    for(unsigned i=0;i<3;++i) { auto fixture=accepted::decisiveMaterial(); fixture.material.envIntensity=.2f; fixture.material.hasSpecularMap=false;
        fixture.material.specularColor={{1,1,1,1-i*.5f}}; mipFixtures[i]=fixture; const auto scene=accepted::produce(device,queue,fixture);
        const auto light=accepted::lighting(); mips[i]=stock.deferred(scene,light,history,p,true);
        legacy_spatial_test::compareDeferred(deferredDraw(device,queue,scene,light,controls,&packet),scene,fixture,light,controls,mips[i],"legacy spatial independent glossy LOD0/1.5/3 versus perfect environment"); }
    unsigned fractional=0,perfectPositive=0,wrongMiddle=0; auto wrong=mips[1]; wrong.environment[1]=mips[0].environment[1];
    const auto mipLight=accepted::lighting();
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x;
        const auto correctTerminal=accepted::expectedDeferred(mipFixtures[1],mipLight,controls,mips[1],x,y);
        const auto wrongTerminal=accepted::expectedDeferred(mipFixtures[1],mipLight,controls,wrong,x,y);
        for(unsigned c=0;c<3;++c) {
        fractional+=std::fabs(mips[0].environment[1][at][c]-mips[1].environment[1][at][c])>.01f;
        perfectPositive+=mips[1].environment[2][at][c]>.01f;
        frozen_pbr::close(mips[0].environment[2][at][c],mips[1].environment[2][at][c],"legacy perfect channel remains mip0 as glossy LOD changes",.000003f);
        frozen_pbr::close(mips[0].environment[2][at][c],mips[2].environment[2][at][c],"legacy perfect channel remains positive and invariant at the zero-gloss endpoint",.000003f);
        wrongMiddle+=std::fabs(correctTerminal[c]-wrongTerminal[c])>.002f+.001f*std::fabs(correctTerminal[c]); } }
    require(fractional>0&&perfectPositive>0&&wrongMiddle>0,"wrong glossy LOD0 in the actual middle material terminal exceeds the unchanged bound while perfect env stays positive at LOD0");
    std::cout<<"[PASS] Legacy spatial independent glossy LOD wrong-middle terminal channels="<<wrongMiddle<<" original bound unchanged"<<std::endl;
    Data empty; empty.volume.influences.resize(1); const auto emptyPacket=empty.capture(); const auto matching=defaultProbe(empty); stock.spatial=&empty;
    const auto fixture=accepted::material(); auto scene=accepted::produce(device,queue,fixture); scene.pbr=matching; const auto light=accepted::lighting();
    const auto reference=stock.deferred(scene,light,history,p,true); legacy_spatial_test::compareDeferred(deferredDraw(device,queue,scene,light,controls,&emptyPacket),scene,fixture,light,controls,reference,"actual explicit empty local bank samples owned default radiance/irradiance");
    const auto alpha=accepted::alpha(); const auto forward=stock.forward(alpha,light,matching,history,p,nullptr,0,true);
    legacy_spatial_test::compareAlpha(alphaDraw(device,queue,alpha,light,matching,&emptyPacket),alpha,light,forward,"explicit empty local bank retains full actual legacy forward default provider");
    stock.spatial=nullptr;
    std::cout<<"[PASS] Legacy spatial actual GL local/default/empty, sphere/box/priority/neighbor/bucket/scale/environment selector, independent glossy/perfect mips; active MATERIAL="<<activeDeferred<<" BLEND="<<activeAlpha<<std::endl;
}
static void preservation(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; data.volume.faceColor=true; data.volume.environment={{0,0,1,0,1,0,-1,0,0}};
    const auto packet=data.capture(); auto pbr=defaultProbe(data); stock.spatial=&data; auto p=accepted::parameters(pbr); p.poisson=stock.poisson;
    auto source=accepted::history(device,queue,.19f); p.distanceBias=.1f; SsrInput ssr; ssr.history=source.owner; ssr.parameters=p;
    auto input=accepted::alpha(true,1u); auto light=accepted::lighting(); light.preExposure=.125f;
    input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.04f,.11f,.18f,.12f}}; fog.waterFogDensity=.15f; fog.waterFogKS=.3f;
    auto reference=stock.forward(input,light,pbr,source,p,&fog,0,true);
    legacy_spatial_test::compareAlpha(alphaDraw(device,queue,input,light,pbr,&packet,nullptr,&fog),input,light,reference,"captured local legacy env/glare before underwater fog and current exposure");
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1;
    fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3;
    reference=stock.forward(input,light,pbr,source,p,&fog,0,true); const V4 background{{.1f,.2f,.3f,.8f}}; input.state.blendEnabled=true;
    legacy_spatial_test::compareAlpha(alphaDraw(device,queue,input,light,pbr,&packet,nullptr,&fog,background),input,light,reference,"spatial legacy full alpha/glare separate blending after atmospheric fog",background);
    legacy_spatial_test::compareAlpha(alphaDraw(device,queue,input,light,pbr,&packet,nullptr,&fog,background,true),input,light,reference,"local legacy BLEND preserves shared opaque occlusion and water-depth ordering",background,true);
    // The defined-hit geometry/controls come from the accepted decisive SSR
    // suite. Local HDR environment is mixed with native history BEFORE only
    // glossy clamps; perfect legacy env remains uncapped and glare-derived A.
    Data hdr; hdr.volume.influences.resize(2); hdr.volume.influences[1].sphere={{0,0,-1,4}}; hdr.volume.influences[1].index[3]=1;
    hdr.volume.influences[1].parameters[1]=40; const auto hdrPacket=hdr.capture(); stock.spatial=&hdr;
    frozen::LegacyLightingFixture controls; auto fixture=accepted::decisiveMaterial(); auto scene=accepted::produce(device,queue,fixture); scene.pbr=pbr;
    auto opaqueHistory=accepted::history(device,queue,.345f); ssr.history=opaqueHistory.owner; ssr.parameters=p; light=accepted::lighting();
    auto opaque=stock.deferred(scene,light,opaqueHistory,p); const auto opaqueImage=deferredDraw(device,queue,scene,light,controls,&hdrPacket,&ssr);
    legacy_spatial_test::compareDeferred(opaqueImage,scene,fixture,light,controls,opaque,"HDR local default/sphere dual environments coexist with defined native SSR before final glossy cap");
    require(differences(opaqueImage,deferredDraw(device,queue,scene,light,controls,&hdrPacket),.0005f)>0,"actual native opaque SSR still contributes when spatial legacy provider is active");
    unsigned hdrPerfect=0; for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) {
        require(opaque.environment[1][at][c]>=0&&opaque.environment[1][at][c]<=10,"unchanged stock clamps HDR glossy only after local/history mix"); hdrPerfect+=opaque.environment[2][at][c]>10; }
    require(hdrPerfect>0,"captured perfect legacy local environment remains HDR above glossy cap");
    controls.shadow=.37f; controls.ao=.62f; light.ssaoEffectValue=.8f; light.ssaoEffectSaturation=.4f;
    legacy_spatial_test::compareDeferred(deferredDraw(device,queue,scene,light,controls,&hdrPacket,&ssr),scene,fixture,light,controls,stock.deferred(scene,light,opaqueHistory,p),
        "local+SSR legacy material precedes unchanged sun-shadow/SSAO and frozen terminal policy");
    input=accepted::alpha(true,1u); ssr.history=source.owner; light=accepted::lighting(); reference=stock.forward(input,light,pbr,source,p);
    const auto alphaImage=alphaDraw(device,queue,input,light,pbr,&hdrPacket,&ssr); legacy_spatial_test::compareAlpha(alphaImage,input,light,reference,"HDR local legacy sharp low-gloss SSR, uncapped env/glare and complete stock materialV/F");
    require(differences(alphaImage,alphaDraw(device,queue,input,light,pbr,&hdrPacket),.0002f)>0,"actual sharp legacy BLEND SSR remains active beside local probes");
    auto one=accepted::history(device,queue,.19f,false,1); auto oneSsr=ssr; oneSsr.history=one.owner;
    const auto oneImage=alphaDraw(device,queue,input,light,pbr,&hdrPacket,&oneSsr); require(oneImage.pixels==alphaImage.pixels&&oneImage.depth==alphaImage.depth,
        "previous native history exposure1/2 undo remains bit-identical with captured spatial legacy provider");
    auto last=accepted::history(device,queue,.19f); auto lastSsr=ssr; lastSsr.history=last.owner; std::weak_ptr<const SsrSceneHistory> weak=last.owner;
    reference=stock.forward(input,light,pbr,last,p); legacy_spatial_test::compareAlpha(alphaDraw(device,queue,input,light,pbr,&hdrPacket,&lastSsr,nullptr,{{0,0,0,0}},false,nullptr,&last,&lastSsr),input,light,reference,
        "legacy spatial/history sources destroyed before second consumer fence retain complete typed resource banks"); require(weak.expired(),"last spatial+SSR caller and recorder ownership retires after second fence");
    auto lastOpaque=accepted::history(device,queue,.345f); auto lastOpaqueSsr=ssr; lastOpaqueSsr.history=lastOpaque.owner; std::weak_ptr<const SsrSceneHistory> opaqueWeak=lastOpaque.owner;
    const auto lastOpaqueReference=stock.deferred(scene,light,lastOpaque,p);
    legacy_spatial_test::compareDeferred(deferredDraw(device,queue,scene,light,controls,&hdrPacket,&lastOpaqueSsr,&lastOpaque,&lastOpaqueSsr),scene,fixture,light,controls,lastOpaqueReference,
        "last local legacy deferred history/source owner destroyed while second consumer fence is pending"); require(opaqueWeak.expired(),"last legacy spatial deferred owner retires after second fence");
    // Null spatial is the exact accepted specialization/base path, including
    // real directional maps, animated UV jitter, weighted skin and fog.
    stock.spatial=nullptr; auto maps=alpha_ssr_test::shadowMaps(device,queue); input=accepted::alpha(true,1);
    const auto newer=alphaDraw(device,queue,input,light,pbr,nullptr,&ssr,&fog,{{0,0,0,0}},false,maps.get());
    const auto older=accepted::alphaDraw(device,queue,input,light,pbr,ssr,true,&fog,{{0,0,0,0}},false,maps.get());
    require(newer.pixels==older.pixels&&newer.depth==older.depth,"null spatial preserves accepted legacy SSR/shadow/fog/weighted path bit-exactly");
    const auto newBase=alphaDraw(device,queue,input,light,pbr,nullptr,nullptr,&fog);
    const auto oldBase=accepted::alphaDraw(device,queue,input,light,pbr,SsrInput{},false,&fog);
    require(newBase.pixels==oldBase.pixels&&newBase.depth==oldBase.depth,"null spatial and null SSR retain original native legacy shader byte-exact output");
    auto disabled=pbr; disabled.probesEnabled=false;
    const auto disabledNew=alphaDraw(device,queue,input,light,disabled,nullptr),disabledOld=accepted::alphaDraw(device,queue,input,light,disabled,SsrInput{},false);
    require(disabledNew.pixels==disabledOld.pixels&&disabledNew.depth==disabledOld.depth,"null spatial disabled policy remains the original atmosphere-only native legacy path");
    std::cout<<"[PASS] Legacy spatial SSR/HDR/gloss cap/perfect env/glare, shadow/SSAO, fog/blend/depth, exposure/null/disabled identities and two-fence source retention"<<std::endl;
}
static void ordered(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; auto localPacket=data.capture(); stock.spatial=&data;
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; auto pbr=probe(controls); auto p=parameters(pbr); p.poisson=stock.poisson;
    p.distanceBias=.1f; auto source=history(device,queue,.19f); SsrInput ssr; ssr.history=source.owner; ssr.parameters=p; auto input=alpha(true,1); input.state.blendEnabled=true; input.state.depthWrite=false;
    auto light=lighting(); light.preExposure=1; const auto reference=stock.forward(input,light,pbr,source,p); const V4 background{{.1f,.2f,.3f,.8f}};
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>(); const auto begin=info->GetNumStoredMessages();
    require(SUCCEEDED(legacy->create(device,frozen_pbr::snapshot({input}),frozen_pbr::view({input}),light,nullptr,nullptr,&pbr,nullptr,nullptr,&ssr,&localPacket)),"sorted actual SSR legacy BLEND bank owns history/skin/animated material"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    std::array<GrassVertex,4> vertices{}; for(unsigned i=0;i<4;++i) { vertices[i].position=input.vertices[i].position; vertices[i].normal={{0,0,1}}; vertices[i].uv={{.1f,.1f}}; vertices[i].color={{255,255,255,128}}; }
    auto texture=frozen_pbr::texture(91501,{{.1f,.7f,.3f,.4f}}); std::array<AlphaBlendDrawSource,2> sources{};
    for(unsigned i=0;i<2;++i) { auto& draw=sources[i]; draw.geometry.resource=91502+i; draw.geometry.revision=1; draw.geometry.vertices=vertices.data(); draw.geometry.vertexCount=4;
        draw.geometry.indices=input.indices.data(); draw.geometry.indexCount=6; draw.geometry.texture=&texture; draw.state.fullbright=true; draw.state.cullMode=AlphaBlendCullMode::None; draw.state.depthWrite=i==1; }
    AlphaBlendSnapshot packet; require(packet.capture({801,1,91504,1},sources.data(),2)==GrassCheck::Ready,"actual unchanged Simple before/controlled water-depth after legacy SSR");
    GrassFrameView camera; camera.width=camera.height=side; for(float depth:{.5f,.2f}) { auto pose=frozen_pbr::matrices(); pose.modelViewProjection[10]=0; pose.modelViewProjection[11]=depth; camera.matrices.push_back(pose); }
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); const auto simpleBegin=info->GetNumStoredMessages(); require(SUCCEEDED(simple->create(device,packet,camera,light)),"actual independent Simple resource bank around SSR legacy"); samplers.emplace_back(simpleBegin,info->GetNumStoredMessages());
    OrderedAlphaSceneRecording tape; require(tape.append(std::move(simple),std::move(legacy),{{AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},{AlphaShaderFamily::Simple,1,1}}),"actual sorted Simple-LegacySSR-controlledWaterDepth stream");
    packet={}; camera={}; vertices={}; texture={}; sources={}; input={}; pbr={}; ssr={}; source.owner.reset(); localPacket.clear(); data.volume.influences.clear();
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual legacy SSR sorted family list");
    const auto clear=info->GetNumStoredMessages(); target.clear(commands.list(),background,false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(tape.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"sorted legacy SSR restores roots/descriptors around unchanged Simple/water-depth boundary");
    const auto result=alpha_ssr_test::retiredReadback(device,queue,target,commands); const V4 simpleColor{{frozen_pbr::linear(.1f),frozen_pbr::linear(.7f),frozen_pbr::linear(.3f),.4f*128/255.f}};
    AlphaBlendDrawState blend; unsigned discriminating=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { auto expected=particle_alpha_test::blend(simpleColor,background,blend);
        const auto wrong=particle_alpha_test::blend(simpleColor,expected,blend); expected=particle_alpha_test::blend(reference.terminal.pixels[y*side+x],expected,blend); expected=particle_alpha_test::blend(simpleColor,expected,blend);
        for(unsigned c=0;c<4;++c) { frozen_pbr::close(result.pixels[y*side+x][c],expected[c],"actual legacy SSR full RGBA sorted family and controlled water-depth blend",.002f); discriminating+=std::fabs(expected[c]-wrong[c])>.002f; }
        frozen_pbr::close(result.depth[y*side+x],.2f,"controlled water-depth after legacy SSR writes captured native D32",.002f); }
    require(discriminating>0,"wrong post-water ordering would occlude actual SSR legacy and change composite beyond old bounds");
    stock.spatial=nullptr; ++alphaPairs; std::cout<<"[PASS] Actual sorted Simple-LegacySSR-Simple controlled water-depth boundary, original RGBA/depth bound and retained source ownership; no WaterRenderer optical equation claim"<<std::endl;
}

static void admission(Stock& stock,ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Data data; auto spatial=data.capture(); auto stale=spatial;
    require(stale.capture(data.ambient(802),data.defaultRadiance(802),data.localRadiance(802),3)==PbrProbeCheck::Ready,"individually valid stale spatial generation control");
    auto scene=accepted::produce(device,queue,accepted::material()); auto pbr=defaultProbe(data); scene.pbr=pbr;
    auto source=accepted::history(device,queue,.19f); SsrInput ssr; ssr.history=source.owner; ssr.parameters=accepted::parameters(pbr); ssr.parameters.poisson=stock.poisson; ssr.parameters.distanceBias=.1f;
    const auto input=accepted::alpha(); const auto packet=frozen_pbr::snapshot({input}); const auto camera=frozen_pbr::view({input}); const auto light=accepted::lighting();
    LegacyAlphaSceneRecorder forward; TerrainLightingDiagnosticFrame deferred; CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"strict legacy spatial canonical open list");
    const auto reject=[&](const PbrProbeSnapshot& local,const TerrainPbrLightingSnapshot* cube,const SsrInput* reflection,ID3D12Device* suppliedDevice=nullptr) {
        auto* used=suppliedDevice?suppliedDevice:device; const auto before=info->GetNumStoredMessages();
        require(forward.create(used,packet,camera,light,nullptr,nullptr,cube,nullptr,nullptr,reflection,&local)==E_INVALIDARG&&!forward.ready()&&!forward.spatialProbesEnabled()&&
            forward.spatialProbeLevel()==0&&forward.spatialProbeInfluenceCount()==0&&forward.spatialReflectionDrawCount()==0&&forward.riggedSpatialReflectionDrawCount()==0&&
            ssr_test::record(deferred,used,commands.list(),scene,light,cube,&local,reflection,nullptr,true)==E_INVALIDARG&&!deferred.valid()&&
            deferred.spatialProbeInfluenceCount()==0&&info->GetNumStoredMessages()==before,"malformed spatial/policy/LUT/history/device rejects before allocations, commands and success metadata");
    };
    reject(PbrProbeSnapshot{},&pbr,nullptr); reject(stale,&pbr,nullptr); reject(spatial,nullptr,nullptr);
    auto disabled=pbr; disabled.probesEnabled=false; reject(spatial,&disabled,nullptr);
    auto missingLut=pbr; missingLut.legacyLightFunc={}; reject(spatial,&missingLut,nullptr);
    auto badSsr=ssr; badSsr.parameters.frame=802; reject(spatial,&pbr,&badSsr);
    badSsr=ssr; badSsr.parameters.extent.width=side-1; reject(spatial,&pbr,&badSsr);
    badSsr=ssr; badSsr.parameters.inverseProjection[0]+=1; reject(spatial,&pbr,&badSsr);
    badSsr=ssr; badSsr.parameters.projection[0]=std::numeric_limits<float>::quiet_NaN(); reject(spatial,&pbr,&badSsr);
    reject(spatial,&pbr,&ssr,foreign);
    LegacyAlphaResourceSet resource; const auto resourceBefore=info->GetNumStoredMessages();
    require(resource.create(device,packet,&pbr,nullptr,&ssr,&stale)==E_INVALIDARG&&!resource.ready()&&info->GetNumStoredMessages()==resourceBefore,
        "standalone legacy spatial resource bank rejects stale source before attempted allocation");
    const auto begin=info->GetNumStoredMessages();
    require(SUCCEEDED(forward.create(device,packet,camera,light,nullptr,nullptr,&pbr,nullptr,nullptr,&ssr,&spatial))&&forward.spatialProbesEnabled()&&forward.ssrEnabled()&&
        forward.spatialIrradianceCubeCount()==3&&forward.spatialLocalRadianceCubeCount()==2&&
        SUCCEEDED(ssr_test::record(deferred,device,commands.list(),scene,light,&pbr,&spatial,&ssr,nullptr,true))&&deferred.valid()&&deferred.spatialProbeInfluenceCount()==3,
        "same forward/deferred owners accept corrected canonical spatial+SSR inputs after atomic preallocation rejects");
    samplers.emplace_back(begin,info->GetNumStoredMessages());
    CloudReadback read; require(SUCCEEDED(read.create(device,deferred.color(),side,side))&&SUCCEEDED(read.record(commands.list(),deferred.color()))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"corrected legacy spatial deferred owner retires on canonical queue"); (void)common::readImage(read);
    frozen_pbr::Target target; target.create(device); CloudCommandContext replay; require(SUCCEEDED(replay.create(device,queue))&&SUCCEEDED(replay.begin()),"corrected legacy spatial forward owner list");
    const auto aliasBefore=info->GetNumStoredMessages();
    require(forward.record(replay.list(),source.owner->color(),target.depth.Get(),side,side)==E_INVALIDARG&&!forward.recorded()&&
        forward.record(replay.list(),target.color.Get(),source.owner->depth(),side,side)==E_INVALIDARG&&!forward.recorded()&&info->GetNumStoredMessages()==aliasBefore,
        "spatial+SSR source target aliases cannot consume upload generation or record commands");
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> otherQueue; require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&otherQueue))),"legacy spatial foreign canonical queue");
    CloudCommandContext other; require(SUCCEEDED(other.create(foreign,otherQueue.Get()))&&SUCCEEDED(other.begin()),"legacy spatial foreign direct list");
    require(forward.record(other.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!forward.recorded()&&
        forward.recordRange(replay.list(),target.color.Get(),target.depth.Get(),side,side,0,2)==E_INVALIDARG&&!forward.recorded(),"foreign list and out-of-range forward draw reject without poisoning corrected retry");
    TerrainLightingDiagnosticFrame wrong; const auto before=info->GetNumStoredMessages();
    require(ssr_test::record(wrong,device,other.list(),scene,light,&pbr,&spatial,&ssr,nullptr,true)==E_INVALIDARG&&!wrong.valid()&&info->GetNumStoredMessages()==before,
        "native spatial deferred canonical device/list identity is checked before any command or allocation");
    spatial.clear(); stale.clear(); pbr={}; ssr={}; source.owner.reset();
    const auto clear=info->GetNumStoredMessages(); target.clear(replay.list(),{{0,0,0,0}},false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(forward.record(replay.list(),target.color.Get(),target.depth.Get(),side,side)),"corrected retained spatial/history/UV/material bank replays after all caller owners clear");
    (void)alpha_ssr_test::retiredReadback(device,queue,target,replay);
    // Explicit default-only resource bank must own a typed NULL local SRV,
    // rather than inventing a local cube or admitting a missing packet.
    Data empty; empty.volume.influences.resize(1); auto emptyPacket=empty.capture(); PbrProbeResources emptyResources; const auto emptyBegin=info->GetNumStoredMessages();
    require(SUCCEEDED(emptyResources.create(device,emptyPacket))&&emptyResources.ready()&&!emptyResources.localRadiance()&&emptyResources.irradiance()->GetDesc().DepthOrArraySize==6,
        "legacy explicit empty local bank owns default/irradiance resources and typed NULL local radiance"); samplers.emplace_back(emptyBegin,info->GetNumStoredMessages());
    std::cout<<"[PASS] Legacy spatial strict source/policy/LUT/history/projection/device/list/alias/range guards, corrected retry, exact success metadata and caller destruction"<<std::endl;
}
}
int main(int argc,char** argv) {
    legacy_spatial_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"legacy spatial suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"legacy spatial actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"legacy spatial DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"legacy spatial hardware metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"legacy spatial requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded legacy spatial unfiltered retained diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"legacy spatial actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"legacy spatial foreign canonical device");
    spatial_alpha_test::gl_oracle::Context context; legacy_spatial_test::Stock stock;
    require(stock.poisson==ssrDefaultPoisson(),"actual unchanged legacy spatial programs retain exact stock SSR defaults");
    legacy_spatial_test::parity(stock,device.Get(),queue.Get()); legacy_spatial_test::preservation(stock,device.Get(),queue.Get());
    legacy_spatial_test::ordered(stock,device.Get(),queue.Get()); legacy_spatial_test::admission(stock,device.Get(),foreign.Get(),queue.Get()); legacy_ssr_test::validateDebug();
    std::cout<<"[PASS] Native legacy spatial probes materialPairs="<<legacy_spatial_test::deferredPairs<<" actualAlphaVFPairs="<<legacy_spatial_test::alphaPairs
        <<" actualProducerPixels="<<legacy_ssr_test::producerPixels<<" activeOpaqueChannels="<<legacy_spatial_test::activeDeferred<<" activeBlendChannels="<<legacy_spatial_test::activeAlpha
        <<" originalDeferredBound=.002+.001*abs originalAlphaRGBADepthBound=.002 GLsceneImageUploadsToNative=0 heroOrMirrorScope=0 ordinaryViewerTemporalParityClaim=0"<<std::endl; return 0;
}
