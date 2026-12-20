// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow.h"
#include "firedodo_native_impostor_contact.h"
#include "firedodo_gl_impostor_contact_depth.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
// Observe the actual linked classic avatar-alpha shadow receiver, after its
// draw and before its bindings change. mapSource supplies only native map
// identity/extents and the independently captured inverse projection. Every
// live receiver uniform below is read from this program. Texture names prove
// binding correspondence; no GL shadow image/depth pixels are read or copied.
template<class Api>
bool captureImpostorSourceShadowParameters(Api& api,std::uint32_t program,
    const DirectionalShadowParameters& mapSource,
    const std::array<std::uint32_t,4>& expectedTextures,
    DirectionalShadowParameters& output,std::array<float,2>& screenResolution,
    std::string& diagnostic,bool hasAnisotropy=false,
    ImpostorContactShadowParameters* contactOutput=nullptr,const ImpostorContactDepthProof* depthProof=nullptr)
{
    diagnostic.clear();
    const auto fail=[&](const auto& reason) {
        try { diagnostic=reason; } catch(...) { diagnostic.clear(); } return false;
    };
    if(!program || !mapSource.enabled || !mapSource.identity.valid() ||
       mapSource.identity.frame==invalidCompletion ||
       std::any_of(expectedTextures.begin(),expectedTextures.end(),[](std::uint32_t name) { return !name; }))
        return fail("invalid-impostor-shadow-native-map-identity");
    for(const auto extent:mapSource.cascadeExtent)
        if(!extent.width || !extent.height || extent.width>2048 || extent.height>2048 ||
           extent.width!=mapSource.cascadeExtent[0].width || extent.height!=mapSource.cascadeExtent[0].height)
            return fail("invalid-impostor-shadow-native-map-extents");
    if(!api.glGetIntegerv || !api.glGetProgramiv || !api.glGetActiveUniform ||
       !api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glActiveTexture || !api.glGetTexParameteriv || !api.glGetTexParameterfv ||
       !api.glGetTexLevelParameteriv || !api.glGetError)
        return fail("missing-impostor-shadow-state-entry-point");
    try {
        if(api.glGetError()!=0) return fail("impostor-shadow-preexisting-gl-error");
        const auto integer=[&](std::uint32_t name) { int value=0; api.glGetIntegerv(name,&value); return value; };
        const int current=integer(0x8b8d);
        if(api.glGetError()!=0 || current<=0 || static_cast<std::uint32_t>(current)!=program)
            return fail("impostor-shadow-current-program");
        int linked=0,count=0,capacity=0;
        api.glGetProgramiv(program,0x8b82,&linked); api.glGetProgramiv(program,0x8b86,&count);
        api.glGetProgramiv(program,0x8b87,&capacity);
        if(api.glGetError()!=0 || !linked || count<17 || count>16384 || capacity<=0 || capacity>4096)
            return fail("invalid-impostor-shadow-linked-reflection");
        struct Uniform { const char* name; std::uint32_t type; bool found=false; };
        std::array<Uniform,17> fields{{{"shadow_matrix[0]",0x8b5c,false},
            {"shadow_clip",0x8b52,false},{"shadow_res",0x8b50,false},
            {"shadow_bias",0x1406,false},{"shadow_offset",0x1406,false},
            {"sun_dir",0x8b51,false},{"moon_dir",0x8b51,false},
            {"sun_up_factor",0x1404,false},{"cube_snapshot",0x1404,false},
            {"rtx_contact_shadows",0x1404,false},{"rtx_replace_shadows",0x1404,false},
            {"rtx_shadow_penumbra",0x1406,false},{"screen_res",0x8b50,false},
            {"shadowMap0",0x8b62,false},{"shadowMap1",0x8b62,false},
            {"shadowMap2",0x8b62,false},{"shadowMap3",0x8b62,false}}};
        std::vector<char> name(static_cast<std::size_t>(capacity),0);
        for(int at=0;at<count;++at) {
            int length=0,size=0; std::uint32_t type=0;
            api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,&length,&size,&type,name.data());
            if(api.glGetError()!=0 || length<=0 || length>=capacity)
                return fail("impostor-shadow-active-uniform-query");
            const std::string observed(name.data(),static_cast<std::size_t>(length));
            if(observed.compare(0,14,"shadow_matrix[")==0 && observed!="shadow_matrix[0]")
                return fail("impostor-shadow-array-reflection-name");
            for(unsigned field=0;field<fields.size();++field) {
                auto& target=fields[field]; const auto n=std::strlen(target.name);
                if(field && observed.size()>n && observed.compare(0,n,target.name)==0 && observed[n]=='[')
                    return fail(std::string("impostor-shadow-indexed-scalar:")+target.name);
                if(observed==target.name) {
                    const bool shape=field==0?(size>=4 && size<=6):size==1;
                    if(target.found || !shape || type!=target.type)
                        return fail(std::string("impostor-shadow-uniform-type-or-count:")+target.name);
                    target.found=true;
                }
            }
        }
        std::array<int,17> locations{}; std::array<int,4> matrixLocations{};
        for(unsigned field=0;field<fields.size();++field) {
            if(!fields[field].found) return fail(std::string("missing-impostor-shadow-uniform:")+fields[field].name);
            locations[field]=api.glGetUniformLocation(program,fields[field].name);
            if(api.glGetError()!=0 || locations[field]<0)
                return fail(std::string("impostor-shadow-uniform-location:")+fields[field].name);
        }
        const char* matrixNames[]={"shadow_matrix[0]","shadow_matrix[1]","shadow_matrix[2]","shadow_matrix[3]"};
        for(unsigned cascade=0;cascade<4;++cascade) {
            matrixLocations[cascade]=api.glGetUniformLocation(program,matrixNames[cascade]);
            if(api.glGetError()!=0 || matrixLocations[cascade]<0)
                return fail(std::string("impostor-shadow-matrix-location:")+matrixNames[cascade]);
        }
        // All metadata and locations are proved before the first payload read.
        int sunUp=-1,cube=-1,contact=-1,replace=-1;
        api.glGetUniformiv(program,locations[7],&sunUp); api.glGetUniformiv(program,locations[8],&cube);
        api.glGetUniformiv(program,locations[9],&contact); api.glGetUniformiv(program,locations[10],&replace);
        if(api.glGetError()!=0) return fail("impostor-shadow-mode-uniform-query");
        const auto mode=[&](const char* name,int value) {
            return fail(std::string("unsupported-impostor-shadow-mode:")+name+"="+std::to_string(value));
        };
        if(sunUp!=0 && sunUp!=1) return mode("sun_up_factor",sunUp);
        if(cube!=0) return mode("cube_snapshot",cube);
        if(contact!=0 && contact!=1) return mode("rtx_contact_shadows",contact);
        if(replace!=0 && replace!=1) return mode("rtx_replace_shadows",replace);
        ImpostorContactShadowParameters contactCandidate;
        int contactDepthUnit=-1;
        if(contact==1) {
            if(!contactOutput || !depthProof || !depthProof->valid() ||
               depthProof->frame!=mapSource.identity.frame || depthProof->program!=program)
                return fail("impostor-contact-missing-current-source-depth-copy-proof");
            std::array<int,4> viewport{}; api.glGetIntegerv(0x0ba2,viewport.data());
            const int framebuffer=integer(0x8ca6);
            if(api.glGetError()!=0 || framebuffer!=static_cast<int>(depthProof->sourceFramebuffer) ||
               viewport!=std::array<int,4>{{0,0,static_cast<int>(depthProof->width),static_cast<int>(depthProof->height)}})
                return fail("impostor-contact-depth-proof-target-or-viewport");
            std::array<int,3> contactLocations{{-1,-1,-1}};
            constexpr std::array<const char*,3> contactNames{{"projection_matrix","inv_proj","depthMap"}};
            constexpr std::array<std::uint32_t,3> contactTypes{{0x8b5c,0x8b5c,0x8b5e}};
            std::array<bool,3> found{};
            for(int at=0;at<count;++at) {
                int length=0,size=0; std::uint32_t type=0;
                api.glGetActiveUniform(program,static_cast<std::uint32_t>(at),capacity,&length,&size,&type,name.data());
                if(api.glGetError()!=0 || length<=0 || length>=capacity)
                    return fail("impostor-contact-active-uniform-query");
                const std::string observed(name.data(),static_cast<std::size_t>(length));
                for(unsigned field=0;field<contactNames.size();++field) {
                    const auto n=std::strlen(contactNames[field]);
                    if(observed.size()>n && observed.compare(0,n,contactNames[field])==0 && observed[n]=='[')
                        return fail(std::string("impostor-contact-indexed-uniform:")+contactNames[field]);
                    if(observed==contactNames[field]) {
                        if(found[field] || size!=1 || type!=contactTypes[field])
                            return fail(std::string("impostor-contact-uniform-type-or-count:")+contactNames[field]);
                        found[field]=true;
                    }
                }
            }
            for(unsigned field=0;field<contactNames.size();++field) {
                if(!found[field]) return fail(std::string("missing-impostor-contact-uniform:")+contactNames[field]);
                contactLocations[field]=api.glGetUniformLocation(program,contactNames[field]);
                if(api.glGetError()!=0 || contactLocations[field]<0)
                    return fail(std::string("impostor-contact-uniform-location:")+contactNames[field]);
            }
            std::array<std::array<float,16>,2> glMatrices{};
            for(unsigned matrix=0;matrix<2;++matrix) {
                api.glGetUniformfv(program,contactLocations[matrix],glMatrices[matrix].data());
                if(api.glGetError()!=0) return fail("impostor-contact-projection-query");
            }
            for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
                contactCandidate.projection[row*4+column]=glMatrices[0][column*4+row];
                contactCandidate.inverseProjection[row*4+column]=glMatrices[1][column*4+row];
            }
            contactCandidate.enabled=true;
            contactCandidate.viewport={{0,0,float(depthProof->width),float(depthProof->height)}};
            if(!contactCandidate.valid({depthProof->width,depthProof->height}))
                return fail("invalid-impostor-contact-linked-projection-or-inverse");
            api.glGetUniformiv(program,contactLocations[2],&contactDepthUnit);
            if(api.glGetError()!=0 || contactDepthUnit<0)
                return fail("impostor-contact-depth-sampler-unit");
        }
        DirectionalShadowParameters candidate=mapSource;
        candidate.sunUp=sunUp==1; candidate.replaceShadows=replace==1;
        std::array<float,2> resolution{},screen{};
        const auto floats=[&](unsigned field,float* destination) {
            api.glGetUniformfv(program,locations[field],destination);
            if(api.glGetError()!=0) {
                fail(std::string("impostor-shadow-uniform-query:")+fields[field].name); return false;
            }
            return true;
        };
        if(!floats(1,candidate.clip.data()) || !floats(2,resolution.data()) ||
           !floats(3,&candidate.bias) || !floats(4,&candidate.offset) ||
           !floats(5,candidate.sunDirection.data()) || !floats(6,candidate.moonDirection.data()) ||
           !floats(11,&candidate.penumbra) || !floats(12,screen.data())) return false;
        if(resolution!=std::array<float,2>{{float(mapSource.cascadeExtent[0].width),float(mapSource.cascadeExtent[0].height)}})
            return fail("impostor-shadow-linked-map-resolution-mismatch");
        for(float value:screen) if(!std::isfinite(value) || value<=0 || value>16384)
            return fail("impostor-shadow-invalid-linked-screen-resolution");
        for(unsigned cascade=0;cascade<4;++cascade) {
            std::array<float,16> gl{};
            // GetUniformfv reads exactly this one matrix element, not MAT4[6].
            api.glGetUniformfv(program,matrixLocations[cascade],gl.data());
            if(api.glGetError()!=0) return fail("impostor-shadow-matrix-query");
            for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
                candidate.eyeToShadow[cascade][row*4+column]=gl[column*4+row];
        }
        if(!candidate.valid()) return fail("invalid-impostor-shadow-linked-receiver-parameters");
        constexpr std::uint32_t texture0=0x84c0;
        const int original=integer(0x84e0),maxUnits=integer(0x8b4d);
        if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
           static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
            return fail("impostor-shadow-original-texture-unit");
        struct Restore {
            Api& api; std::uint32_t original; bool done=false;
            ~Restore() { if(!done) { try { api.glActiveTexture(original); } catch(...) {} } }
            bool restore() { api.glActiveTexture(original); done=true; return api.glGetError()==0; }
        } restore{api,static_cast<std::uint32_t>(original)};
        for(unsigned cascade=0;cascade<4;++cascade) {
            int unit=-1; api.glGetUniformiv(program,locations[13+cascade],&unit);
            if(api.glGetError()!=0 || unit<0 || unit>=maxUnits) return fail("impostor-shadow-sampler-unit");
            api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
            const int binding=integer(0x8069),sampler=integer(0x8919);
            if(api.glGetError()!=0 || binding<=0 || static_cast<std::uint32_t>(binding)!=expectedTextures[cascade] || sampler!=0)
                return fail("impostor-shadow-map-binding-or-sampler-object");
            constexpr std::array<std::uint32_t,7> names{{0x2801,0x2800,0x2802,0x2803,0x813c,0x884c,0x884d}};
            constexpr std::array<int,7> expected{{0x2601,0x2601,0x812f,0x812f,0,0x884e,0x0203}};
            for(unsigned field=0;field<names.size();++field) {
                int value=0; api.glGetTexParameteriv(0x0de1,names[field],&value);
                if(api.glGetError()!=0 || value!=expected[field])
                    return fail("unsupported-impostor-shadow-comparison-sampler-metadata");
            }
            std::array<int,4> swizzle{}; api.glGetTexParameteriv(0x0de1,0x8e46,swizzle.data());
            int width=0,height=0,format=0;
            api.glGetTexLevelParameteriv(0x0de1,0,0x1000,&width);
            api.glGetTexLevelParameteriv(0x0de1,0,0x1001,&height);
            api.glGetTexLevelParameteriv(0x0de1,0,0x1003,&format);
            float bias=0,minLod=0,maxLod=0,anisotropy=1;
            api.glGetTexParameterfv(0x0de1,0x8501,&bias); api.glGetTexParameterfv(0x0de1,0x813a,&minLod);
            api.glGetTexParameterfv(0x0de1,0x813b,&maxLod);
            if(hasAnisotropy) api.glGetTexParameterfv(0x0de1,0x84fe,&anisotropy);
            const auto extent=mapSource.cascadeExtent[cascade];
            // Native maps use the same fixed D24 comparison/reference semantics.
            if(api.glGetError()!=0 || swizzle!=std::array<int,4>{{0x1903,0x1904,0x1905,0x1906}} ||
               width!=static_cast<int>(extent.width) || height!=static_cast<int>(extent.height) || format!=0x81a6 ||
               !std::isfinite(bias) || bias!=0 || !std::isfinite(minLod) || minLod>0 ||
               !std::isfinite(maxLod) || maxLod<0 || !std::isfinite(anisotropy) || anisotropy!=1)
                return fail("unsupported-impostor-shadow-map-extent-format-swizzle-or-lod");
        }
        if(contactCandidate.enabled) {
            if(contactDepthUnit>=maxUnits) return fail("impostor-contact-depth-sampler-unit");
            api.glActiveTexture(texture0+static_cast<std::uint32_t>(contactDepthUnit));
            const int binding=integer(0x8069),sampler=integer(0x8919);
            if(api.glGetError()!=0 || binding!=static_cast<int>(depthProof->snapshotDepth) || sampler!=0 ||
               binding==static_cast<int>(depthProof->sourceDepth))
                return fail("impostor-contact-depth-copy-binding-or-sampler");
            constexpr std::array<std::uint32_t,7> contactMetadataFields{{0x2801,0x2800,0x2802,0x2803,0x813c,0x813d,0x884c}};
            constexpr std::array<int,7> values{{0x2600,0x2600,0x812f,0x812f,0,0,0}};
            for(unsigned field=0;field<contactMetadataFields.size();++field) {
                int value=0; api.glGetTexParameteriv(0x0de1,contactMetadataFields[field],&value);
                if(api.glGetError()!=0 || value!=values[field])
                    return fail("impostor-contact-depth-copy-sampler-metadata");
            }
            std::array<int,4> swizzle{}; api.glGetTexParameteriv(0x0de1,0x8e46,swizzle.data());
            float lodBias=0,minLod=0,maxLod=0,anisotropy=1;
            api.glGetTexParameterfv(0x0de1,0x8501,&lodBias); api.glGetTexParameterfv(0x0de1,0x813a,&minLod);
            api.glGetTexParameterfv(0x0de1,0x813b,&maxLod);
            if(hasAnisotropy) api.glGetTexParameterfv(0x0de1,0x84fe,&anisotropy);
            if(api.glGetError()!=0 || swizzle!=std::array<int,4>{{0x1903,0x1904,0x1905,0x1906}} ||
               !std::isfinite(lodBias) || lodBias!=0 || !std::isfinite(minLod) || minLod>0 ||
               !std::isfinite(maxLod) || maxLod<0 || !std::isfinite(anisotropy) || anisotropy!=1)
                return fail("impostor-contact-depth-copy-swizzle-or-lod");
            int width=0,height=0,format=0;
            api.glGetTexLevelParameteriv(0x0de1,0,0x1000,&width);
            api.glGetTexLevelParameteriv(0x0de1,0,0x1001,&height);
            api.glGetTexLevelParameteriv(0x0de1,0,0x1003,&format);
            if(api.glGetError()!=0 || width!=static_cast<int>(depthProof->width) ||
               height!=static_cast<int>(depthProof->height) || format!=0x81a6)
                return fail("impostor-contact-depth-copy-extent-or-format");
        }
        if(!restore.restore()) return fail("impostor-shadow-active-texture-restore");
        output=candidate; screenResolution=screen;
        if(contactOutput) *contactOutput=contactCandidate;
        return true;
    }
    catch(...) { return fail("impostor-shadow-state-observation-exception"); }
}
}
