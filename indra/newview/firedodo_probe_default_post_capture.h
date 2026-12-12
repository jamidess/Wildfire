// Strict observers for the actual same-level default source post draws.
// Only linked uniforms, raster state and original target descriptions are read.
#pragma once
#include "firedodo_native_reflection_probe_viewer_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_tree.h"
#include "llglslshader.h"
#include "llrendertarget.h"
#include "llviewershadermgr.h"
#include "firedodo_probe_default_light_clip_capture.h"
#include <iomanip>
#include <sstream>

namespace firedodo_probe_default_post_capture
{
using namespace firedodo_native;
inline ReflectionProbeViewerCapture* source() noexcept
{
    auto& value=sameLevelDefaultProbeViewerCapture();
    return value.sameLevelMode && value.active()?&value:nullptr;
}
inline GLint uniform(GLuint program,const char* name,GLenum type)
{
    if(!glGetUniformIndices || !glGetActiveUniformsiv || !glGetUniformLocation)return -1;
    GLuint index=GL_INVALID_INDEX;glGetUniformIndices(program,1,&name,&index);
    if(index==GL_INVALID_INDEX)return -1;
    GLint actual=0,count=0;glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_TYPE,&actual);
    glGetActiveUniformsiv(program,1,&index,GL_UNIFORM_SIZE,&count);
    if(actual!=static_cast<GLint>(type) || count!=1)return -1;
    return glGetUniformLocation(program,name);
}
inline bool read(GLuint program,const char* name,GLenum type,float* output)
{
    const auto at=uniform(program,name,type);if(at<0)return false;
    if(!glGetUniformfv)return false;
    glGetUniformfv(program,at,output);return glGetError()==GL_NO_ERROR;
}
inline bool sampler(GLuint program,const char* name,GLuint texture,Extent extent,WaterSceneSampler& output)
{
    const auto at=uniform(program,name,GL_SAMPLER_2D);
    if(at<0 || !texture || !extent.valid() || !glGetUniformiv || !glActiveTexture)return false;
    GLint unit=-1,maximum=0,active=0;glGetUniformiv(program,at,&unit);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum);glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    if(unit<0 || unit>=maximum || active<GL_TEXTURE0 || active-GL_TEXTURE0>=maximum)return false;
    struct Restore{GLint active;~Restore(){glActiveTexture(static_cast<GLenum>(active));}} restore{active};
    glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
    GLint bound=0,binding=0,width=0,height=0;glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);
    glGetIntegerv(GL_SAMPLER_BINDING,&binding);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&height);
    if(bound<=0 || static_cast<GLuint>(bound)!=texture || binding || width!=static_cast<GLint>(extent.width) ||
        height!=static_cast<GLint>(extent.height))return false;
    const auto integer=[](GLenum field){GLint value=0;glGetTexParameteriv(GL_TEXTURE_2D,field,&value);return value;};
    GLfloat anisotropy=1;if(gGLManager.mHasAnisotropic)glGetTexParameterfv(GL_TEXTURE_2D,0x84fe,&anisotropy);
    return waterSceneSamplerFromGL(integer(GL_TEXTURE_MIN_FILTER),integer(GL_TEXTURE_MAG_FILTER),
        integer(GL_TEXTURE_WRAP_S),integer(GL_TEXTURE_WRAP_T),integer(GL_TEXTURE_BASE_LEVEL),
        integer(GL_TEXTURE_COMPARE_MODE),anisotropy,output) && glGetError()==GL_NO_ERROR;
}
inline void copy(bool atmosphere,LLGLSLShader& shader,LLRenderTarget& color,LLRenderTarget& depth,
    LLRenderTarget& checkpoint) noexcept
{
    auto* sink=source();if(!sink)return;
    try
    {
        auto& post=sink->sameLevelDefault->post;const auto extent=sink->scene()->observation.extent;
        if(!glGetTextureLevelParameteriv){sink->fail("same-level-default-post-missing-storage-query");return;}
        GLint current=0,colorFormat=0,depthFormat=0,viewport[4]={};
        GLboolean write=GL_FALSE,mask[4]={};glGetIntegerv(GL_CURRENT_PROGRAM,&current);
        glGetIntegerv(GL_VIEWPORT,viewport);glGetBooleanv(GL_DEPTH_WRITEMASK,&write);glGetBooleanv(GL_COLOR_WRITEMASK,mask);
        GLint function=0;glGetIntegerv(GL_DEPTH_FUNC,&function);
        if(&shader!=&gCopyDepthProgram || current<=0 || static_cast<GLuint>(current)!=shader.mProgramObject ||
            color.getNumTextures()!=1 || !depth.getDepth() || checkpoint.getNumTextures()!=1 || !checkpoint.getDepth() ||
            color.getWidth()!=extent.width || color.getHeight()!=extent.height || depth.getWidth()!=extent.width ||
            depth.getHeight()!=extent.height || !glIsEnabled(GL_DEPTH_TEST) || !write || function!=GL_ALWAYS ||
            mask[0] || mask[1] || mask[2] || mask[3] || viewport[0] || viewport[1] ||
            viewport[2]!=static_cast<GLint>(checkpoint.getWidth()) || viewport[3]!=static_cast<GLint>(checkpoint.getHeight()))
            {sink->fail("same-level-default-post-copy-state");return;}
        glGetTextureLevelParameteriv(checkpoint.getTexture(0),0,GL_TEXTURE_INTERNAL_FORMAT,&colorFormat);
        glGetTextureLevelParameteriv(checkpoint.getDepth(),0,GL_TEXTURE_INTERNAL_FORMAT,&depthFormat);
        WaterSceneSampling sampling;sampling.captured=true;
        if(colorFormat!=GL_RGBA16F || depthFormat!=GL_DEPTH_COMPONENT24 ||
            !sampler(shader.mProgramObject,"diffuseMap",color.getTexture(0),extent,sampling.samplers[0]) ||
            !sampler(shader.mProgramObject,"depthMap",depth.getDepth(),extent,sampling.samplers[1]) || glGetError()!=GL_NO_ERROR)
            {sink->fail("same-level-default-post-copy-sampling");return;}
        if(atmosphere){post.atmosphere.copySampling=sampling;
            post.atmosphere.checkpointExtent={checkpoint.getWidth(),checkpoint.getHeight()};}
        else {post.waterHaze.copySampling=sampling;post.waterHaze.checkpointExtent={checkpoint.getWidth(),checkpoint.getHeight()};}
    }
    catch(...){sink->fail("same-level-default-post-copy-exception");}
}
inline void beginAtmosphere(bool enabled) noexcept
{
    auto* sink=source();if(!sink)return;
    auto& post=sink->sameLevelDefault->post.atmosphere;
    if(post.observed){sink->fail("same-level-default-duplicate-atmosphere");return;}
    post.observed=true;post.enabled=enabled;post.frame=sink->scene()->observation.frame;
    post.extent=sink->scene()->observation.extent;
}
inline void atmosphere(LLRenderTarget& checkpoint) noexcept
{
    auto* sink=source();if(!sink)return;
    try
    {
        auto& output=sink->sameLevelDefault->post.atmosphere;auto& lighting=output.lighting;auto& air=output.atmosphere;
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;GLint current=0;glGetIntegerv(GL_CURRENT_PROGRAM,&current);
        const auto reject=[&](){sink->fail("same-level-default-atmosphere-effective-state");};
        if(shader!=&gHazeProgram || !shader->mProgramObject || !glGetUniformiv || current<=0 ||
            static_cast<GLuint>(current)!=shader->mProgramObject || !output.observed || !output.enabled)
            {reject();return;}
        const auto program=shader->mProgramObject;GLint sun=-1;const auto sunAt=uniform(program,"sun_up_factor",GL_INT);
        if(sunAt<0){reject();return;}glGetUniformiv(program,sunAt,&sun);
        std::array<float,16> inverse{};
        // Only the terminal additive/attenuation dataflow is retained. The
        // linker removes norm-dependent amblit, classic_mode and sky scales.
        if((sun!=0 && sun!=1) || !read(program,"inv_proj",GL_FLOAT_MAT4,inverse.data()) ||
            !read(program,"waterPlane",GL_FLOAT_VEC4,output.waterPlane.data()) ||
            !read(program,sun?"sun_dir":"moon_dir",GL_FLOAT_VEC3,lighting.lightDirection.data()) ||
            !read(program,"lightnorm",GL_FLOAT_VEC3,lighting.lightNorm.data()) ||
            !read(program,sun?"sunlight_color":"moonlight_color",GL_FLOAT_VEC3,lighting.sunlight.data()) ||
            !read(program,"ambient_color",GL_FLOAT_VEC3,lighting.ambient.data()) ||
            !read(program,"blue_density",GL_FLOAT_VEC3,lighting.blueDensity.data()) ||
            !read(program,"haze_density",GL_FLOAT,&lighting.hazeDensity) ||
            !read(program,"density_multiplier",GL_FLOAT,&lighting.densityMultiplier) ||
            !read(program,"max_y",GL_FLOAT,&lighting.maxY) ||
            !read(program,"cloud_shadow",GL_FLOAT,&lighting.cloudShadow) ||
            !read(program,"blue_horizon",GL_FLOAT_VEC3,air.blueHorizon.data()) ||
            !read(program,"haze_horizon",GL_FLOAT,&air.hazeHorizon) ||
            !read(program,"distance_multiplier",GL_FLOAT,&air.distanceMultiplier) ||
            !read(program,"glow",GL_FLOAT_VEC3,air.glow.data()) ||
            !read(program,"sun_moon_glow_factor",GL_FLOAT,&air.sunMoonGlowFactor) ||
            !read(program,"sky_hdr_scale",GL_FLOAT,&air.skyHdrScale) ||
            !sampler(program,"depthMap",checkpoint.getDepth(),output.checkpointExtent,output.depthSampler))
            {reject();return;}
        output.inverseProjection=treeMatrixFromOpenGL(inverse);lighting.preExposure=1;
        GLint viewport[4]={};glGetIntegerv(GL_VIEWPORT,viewport);GLboolean depthWrite=GL_FALSE,mask[4]={};
        glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite);glGetBooleanv(GL_COLOR_WRITEMASK,mask);
        const auto integer=[](GLenum field){GLint value=0;glGetIntegerv(field,&value);return value;};
        bool covers=true;if(glIsEnabled(GL_SCISSOR_TEST)){GLint box[4]={};glGetIntegerv(GL_SCISSOR_BOX,box);
            covers=box[0]<=0 && box[1]<=0 && std::int64_t(box[0])+box[2]>=output.extent.width &&
                std::int64_t(box[1])+box[3]>=output.extent.height;}
        if(glIsEnabled(GL_DEPTH_TEST) || depthWrite || !glIsEnabled(GL_BLEND) ||
            integer(GL_BLEND_SRC_RGB)!=GL_ONE || integer(GL_BLEND_DST_RGB)!=GL_SRC_ALPHA ||
            integer(GL_BLEND_SRC_ALPHA)!=GL_ZERO || integer(GL_BLEND_DST_ALPHA)!=GL_SRC_ALPHA ||
            integer(GL_BLEND_EQUATION_RGB)!=GL_FUNC_ADD || integer(GL_BLEND_EQUATION_ALPHA)!=GL_FUNC_ADD ||
            !mask[0] || !mask[1] || !mask[2] || !mask[3] || viewport[0] || viewport[1] ||
            viewport[2]!=static_cast<GLint>(output.extent.width) || viewport[3]!=static_cast<GLint>(output.extent.height) ||
            !covers || glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD) ||
            glIsEnabled(GL_COLOR_LOGIC_OP) || glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE) ||
            glIsEnabled(GL_SAMPLE_COVERAGE) || glIsEnabled(GL_SAMPLE_MASK) || glIsEnabled(GL_SAMPLE_SHADING) ||
            !output.validFor(output.frame,output.extent) || glGetError()!=GL_NO_ERROR)
            {reject();return;}
        GLint polygon[2]={};glGetIntegerv(GL_POLYGON_MODE,polygon);
        if(integer(GL_CONTEXT_PROFILE_MASK)&GL_CONTEXT_CORE_PROFILE_BIT)polygon[1]=polygon[0];
        if(polygon[0]!=GL_FILL || polygon[1]!=GL_FILL ||
            (glIsEnabled(GL_CULL_FACE) && (integer(GL_CULL_FACE_MODE)!=GL_BACK || integer(GL_FRONT_FACE)!=GL_CCW)))
            {reject();return;}
        for(unsigned plane=0;plane<8;++plane)if(glIsEnabled(GL_CLIP_DISTANCE0+plane)){reject();return;}
        if(glGetError()!=GL_NO_ERROR){reject();return;}
    }
    catch(...){sink->fail("same-level-default-atmosphere-exception");}
}
inline void observeLocalLights() noexcept
{if(auto* sink=source())sink->sameLevelDefault->post.localLightsObserved=true;}
inline void localLightDraw(const char* kind) noexcept
{
    if(auto* sink=source())
    {
        ++sink->sameLevelDefault->post.localLightDraws;
        try
        {
            LL_INFOS("Firedodo") << "NativeDefaultProbeLocalLight REJECT frame=" << sink->scene()->observation.frame
                << " draw=" << sink->sameLevelDefault->post.localLightDraws << " kind=" << kind
                << " reason=executed-light-stage-needs-native-replay sourceImageImports=0 probeImageImports=0 changedGLDraws=0" << LL_ENDL;
        }
        catch(...){ /* Diagnostic logging must not interrupt the original draw. */ }
        sink->fail("same-level-default-nonempty-local-light-stage");
    }
}
inline void localLightBoxDraw(bool spot,LLGLSLShader& shader,LLVertexBuffer& vertices) noexcept
{
    auto* sink=source();if(!sink)return;
    try
    {
        auto& post=sink->sameLevelDefault->post;
        ++post.localLightDraws;
        const auto& camera=sink->scene()->observation;
        ProbeLightClipProof proof;std::string diagnostic;unsigned plane=0;
        const bool empty=firedodo_probe_default_light_clip_capture::capture(
            spot,shader,vertices,camera.frame,camera.extent,proof,diagnostic,&plane);
        if(empty && post.clippedLocalLights.size()<ProbeDefaultPostSnapshot::maxClippedLocalLights &&
            sink->reserveSource(2,sizeof(ProbeLightClipProof)))
        {
            post.clippedLocalLights.push_back(proof);
            LL_INFOS("Firedodo") << "NativeDefaultProbeLocalLight PROVEN_CLIPPED frame=" << camera.frame
                << " draw=" << post.localLightDraws << " kind=" << (spot?"spot-box":"point-box")
                << " plane=" << plane << " reason=" << diagnostic
                << " sourceImageImports=0 probeImageImports=0 changedGLDraws=0" << LL_ENDL;
            return;
        }
        if(empty)diagnostic="clip-proof-storage-limit";
        else if(!spot && diagnostic=="intersecting-or-uncertain" && glGetUniformiv)
        {
            std::array<float,16> modelView{};
            TerrainPointLight light;
            light.radius=proof.size;
            GLint classicMode=-1;
            const auto classicAt=uniform(shader.mProgramObject,"classic_mode",GL_INT);
            if(classicAt>=0)glGetUniformiv(shader.mProgramObject,classicAt,&classicMode);
            bool viewMatches=false;
            if(read(shader.mProgramObject,"modelview_matrix",GL_FLOAT_MAT4,modelView.data()))
            {
                viewMatches=true;
                for(unsigned i=0;i<16;++i)
                    if(!std::isfinite(modelView[i]) || std::abs(modelView[i]-camera.view[i])>1e-4f)
                        {viewMatches=false;break;}
            }
            if(classicAt<0 || (classicMode!=0 && classicMode!=1))
                diagnostic="point-light-classic-mode";
            else if(!viewMatches)
                diagnostic="point-light-modelview-mismatch";
            else if(!read(shader.mProgramObject,"color",GL_FLOAT_VEC3,light.colorLinear.data()) ||
                !read(shader.mProgramObject,"falloff",GL_FLOAT,&light.falloff) ||
                glGetError()!=GL_NO_ERROR)
                diagnostic="point-light-color-or-falloff";
            else
            {
                const float glScale=classicMode?0.9f:1.f;
                const float nativeScale=(sink->scene()->lighting.valid() &&
                    sink->scene()->lighting.classicMode>0.5f)?0.9f:1.f;
                if(glScale!=nativeScale)
                    for(float& channel:light.colorLinear)channel*=glScale/nativeScale;
                for(unsigned axis=0;axis<3;++axis)
                    light.positionEye[axis]=camera.view[axis]*proof.center[0]+camera.view[4+axis]*proof.center[1]+
                        camera.view[8+axis]*proof.center[2]+camera.view[12+axis];
                if(post.pointLights.lights.empty())
                    post.pointLights.inverseProjection=terrainLightingInverseProjection(camera.projection);
                if(light.valid() && post.pointLights.lights.size()<TerrainPointLightSnapshot::maxLights &&
                    sink->reserveSource(2,sizeof(TerrainPointLight)))
                {
                    post.pointLights.lights.push_back(light);
                    LL_INFOS("Firedodo") << "NativeDefaultProbeLocalLight CAPTURED_POINT_BOX frame=" << camera.frame
                        << " draw=" << post.localLightDraws << " radius=" << light.radius
                        << " falloff=" << light.falloff << " classicMode=" << classicMode
                        << " sourceImageImports=0 probeImageImports=0 changedGLDraws=0" << LL_ENDL;
                    return;
                }
                diagnostic="point-light-validation-or-storage-limit";
            }
        }
        else if(spot && diagnostic=="intersecting-or-uncertain" && glGetUniformiv && glActiveTexture)
        {
            std::array<float,16> modelView{};
            TerrainSpotLight light;
            light.radius=proof.size;
            light.projectorParameters[3]=-1.f;
            GLint classicMode=-1,shadowIdx=-2,unit=-1,maximum=0,active=0,bound=0,samplerBinding=0;
            float shadowFade=1.f;
            const auto classicAt=uniform(shader.mProgramObject,"classic_mode",GL_INT);
            if(classicAt>=0)glGetUniformiv(shader.mProgramObject,classicAt,&classicMode);
            const auto shadowIdxAt=uniform(shader.mProgramObject,"proj_shadow_idx",GL_INT);
            if(shadowIdxAt>=0)glGetUniformiv(shader.mProgramObject,shadowIdxAt,&shadowIdx);
            const auto projTexAt=uniform(shader.mProgramObject,"projectionMap",GL_SAMPLER_2D);
            if(projTexAt>=0)
            {
                glGetUniformiv(shader.mProgramObject,projTexAt,&unit);
                glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&maximum);
                glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
                if(unit>=0 && unit<maximum && active>=GL_TEXTURE0 && active-GL_TEXTURE0<maximum)
                {
                    struct Restore{GLint active;~Restore(){glActiveTexture(static_cast<GLenum>(active));}} restore{active};
                    glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
                    glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);
                    glGetIntegerv(GL_SAMPLER_BINDING,&samplerBinding);
                }
            }
            bool viewMatches=false;
            if(read(shader.mProgramObject,"modelview_matrix",GL_FLOAT_MAT4,modelView.data()))
            {
                viewMatches=true;
                for(unsigned i=0;i<16;++i)
                    if(!std::isfinite(modelView[i]) || std::abs(modelView[i]-camera.view[i])>1e-4f)
                        {viewMatches=false;break;}
            }
            if(classicAt<0 || (classicMode!=0 && classicMode!=1))
                diagnostic="spot-light-classic-mode";
            else if(!viewMatches)
                diagnostic="spot-light-modelview-mismatch";
            else if(shadowIdxAt<0 || shadowIdx<-1 || shadowIdx>1 ||
                (shadowIdx>=0 && (!read(shader.mProgramObject,"shadow_fade",GL_FLOAT,&shadowFade) ||
                    !std::isfinite(shadowFade) || shadowFade<0.f)))
                diagnostic="spot-light-shadow-state";
            else if(bound<=0 || samplerBinding!=0)
                diagnostic="spot-light-projector-binding";
            else if(!read(shader.mProgramObject,"color",GL_FLOAT_VEC3,light.colorLinear.data()) ||
                !read(shader.mProgramObject,"falloff",GL_FLOAT,&light.falloff) ||
                !read(shader.mProgramObject,"proj_mat",GL_FLOAT_MAT4,light.projection.data()) ||
                !read(shader.mProgramObject,"proj_n",GL_FLOAT_VEC3,light.projectorNormalEye.data()) ||
                !read(shader.mProgramObject,"proj_origin",GL_FLOAT_VEC3,light.projectorOriginEye.data()) ||
                !read(shader.mProgramObject,"proj_ambiance",GL_FLOAT,&light.ambiance) ||
                !read(shader.mProgramObject,"proj_focus",GL_FLOAT,&light.projectorParameters[0]) ||
                !read(shader.mProgramObject,"proj_range",GL_FLOAT,&light.projectorParameters[1]) ||
                !read(shader.mProgramObject,"proj_lod",GL_FLOAT,&light.projectorParameters[2]) ||
                glGetError()!=GL_NO_ERROR)
                diagnostic="spot-light-uniforms";
            else
            {
                const float glScale=classicMode?0.9f:1.f;
                const float nativeScale=(sink->scene()->lighting.valid() &&
                    sink->scene()->lighting.classicMode>0.5f)?0.9f:1.f;
                if(glScale!=nativeScale)
                    for(float& channel:light.colorLinear)channel*=glScale/nativeScale;
                for(unsigned axis=0;axis<3;++axis)
                    light.positionEye[axis]=camera.view[axis]*proof.center[0]+camera.view[4+axis]*proof.center[1]+
                        camera.view[8+axis]*proof.center[2]+camera.view[12+axis];
                const GLuint projectorName=static_cast<GLuint>(bound);
                std::uint64_t existingProjectorBytes=0;
                std::size_t projectorAsset=post.spotLights.projectors.size();
                for(std::size_t i=0;i<post.spotLights.projectors.size();++i)
                {
                    for(const auto& mip:post.spotLights.projectors[i].mips)
                        existingProjectorBytes+=mip.bytes.size();
                    if(post.spotLights.projectors[i].resource==projectorName)
                        projectorAsset=i;
                }
                const bool newProjector=projectorAsset==post.spotLights.projectors.size();
                SkyTextureSnapshot projectorSnapshot;
                bool projectorReady=!newProjector;
                if(!light.valid() || post.spotLights.lights.size()>=TerrainSpotLightSnapshot::maxBatchLights)
                    diagnostic="spot-light-validation-or-storage-limit";
                else if(newProjector && (projectorAsset>=TerrainSpotLightSnapshot::maxProjectors ||
                    existingProjectorBytes>=TerrainSpotLightSnapshot::maxProjectorBytes))
                    diagnostic="spot-light-projector-limit";
                else
                {
                    if(newProjector)
                    {
                        struct ProjectorTextureApi
                        {
                            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                        } projectorApi;
                        std::string projectorDiagnostic;
                        const auto projectorCheck=captureCachedSkyTexture2D(sink->activeTextureCache(),
                            projectorApi,projectorName,0,gGLManager.mHasAnisotropic,
                            SkyTextureRole::Environment,projectorName,projectorSnapshot,
                            &projectorDiagnostic,nullptr,
                            TerrainSpotLightSnapshot::maxProjectorBytes-existingProjectorBytes,
                            sink->remainingPayloadBytes());
                        if(projectorCheck==SkyTextureCheck::Ready && !projectorSnapshot.mips.empty() &&
                            sink->reserveSource(1,sizeof(SkyTextureSnapshot)) &&
                            sink->reserveSource(projectorSnapshot.mips.size(),sizeof(SkyTextureMip)) &&
                            sink->reserveTextureMips(projectorName,projectorSnapshot))
                            projectorReady=true;
                        else
                            diagnostic="spot-light-projector-capture("+projectorDiagnostic+")";
                    }
                    if(projectorReady)
                    {
                        if(post.spotLights.lights.empty())
                            post.spotLights.inverseProjection=terrainLightingInverseProjection(camera.projection);
                        if(sink->reserveSource(1,sizeof(TerrainSpotLight)) &&
                            sink->reserveSource(1,sizeof(TerrainSpotLightBinding)))
                        {
                            if(newProjector)
                                post.spotLights.projectors.push_back(std::move(projectorSnapshot));
                            post.spotLights.lights.push_back(light);
                            post.spotLights.bindings.push_back({static_cast<std::uint32_t>(projectorAsset),-1});
                            LL_INFOS("Firedodo") << "NativeDefaultProbeLocalLight CAPTURED_SPOT_BOX frame=" << camera.frame
                                << " draw=" << post.localLightDraws << " radius=" << light.radius
                                << " falloff=" << light.falloff << " ambiance=" << light.ambiance
                                << " projector=" << projectorName << " asset=" << projectorAsset
                                << " classicMode=" << classicMode
                                << " sourceImageImports=0 probeImageImports=0 changedGLDraws=0" << LL_ENDL;
                            return;
                        }
                        diagnostic="spot-light-payload-limit";
                    }
                }
            }
        }
        // Keep a bounded record of actual linked input values so a genuinely
        // intersecting volume cannot be mistaken for another budget failure.
        std::ostringstream values;values<<std::setprecision(9);
        values<<" center="<<proof.center[0]<<","<<proof.center[1]<<","<<proof.center[2]
            <<" size="<<proof.size<<" mvp=";
        for(unsigned at=0;at<proof.modelViewProjectionGL.size();++at)
            values<<(at?",":"")<<proof.modelViewProjectionGL[at];
        LL_INFOS("Firedodo") << "NativeDefaultProbeLocalLight REJECT frame=" << camera.frame
            << " draw=" << post.localLightDraws << " kind=" << (spot?"spot-box":"point-box")
            << " observationFrame=" << proof.frame << " depthClamp=" << proof.depthClamp
            << " clipDepth=" << static_cast<unsigned>(proof.depthMode) << " reason=" << diagnostic
            << values.str() << " sourceImageImports=0 probeImageImports=0 changedGLDraws=0" << LL_ENDL;
        sink->fail("same-level-default-nonempty-or-unproven-local-light-stage");
    }
    catch(...){sink->fail("same-level-default-local-light-clip-ownership");}
}
}
