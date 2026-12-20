// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <cstdint>
#include <string>

namespace firedodo_native
{
// Read the current draw's raster state against its actual source actor camera.
// This observer owns no GL/LL singleton: a same-level default source does not
// need to activate the independently owned local PBR collector.
template<class Api,class Observation>
bool captureProbeEnvironmentRaster(Api& api,std::uint32_t program,
    const Observation* source,Id currentFrame,std::string* diagnostic=nullptr)
{
    if(diagnostic)diagnostic->clear();
    const auto fail=[&](const char* reason){if(diagnostic)*diagnostic=reason;return false;};
    if(!program)return fail("program-missing");
    if(!source)return fail("source-camera-absent");
    if(!currentFrame || currentFrame==invalidCompletion || source->frame!=currentFrame)return fail("source-frame");
    if(!source->extent.valid())return fail("source-extent");
    if(!api.glGetIntegerv || !api.glGetBooleanv || !api.glGetDoublev ||
        !api.glGetBooleani_v || !api.glIsEnabled || !api.glGetError)return fail("missing-api");
    try
    {
        if(api.glGetError()!=0)return fail("upstream-gl-error");
        int current=0,depth=0,cull=0,front=0,profile=0,mode[2]{},viewport[4]{};
        unsigned char write=0;double range[2]{};
        api.glGetIntegerv(0x8b8d,&current); // GL_CURRENT_PROGRAM
        api.glGetIntegerv(0x0b74,&depth); // GL_DEPTH_FUNC
        api.glGetIntegerv(0x0b45,&cull); // GL_CULL_FACE_MODE
        api.glGetIntegerv(0x0b46,&front); // GL_FRONT_FACE
        api.glGetIntegerv(0x0b40,mode); // GL_POLYGON_MODE
        api.glGetIntegerv(0x9126,&profile); // GL_CONTEXT_PROFILE_MASK
        api.glGetIntegerv(0x0ba2,viewport); // GL_VIEWPORT
        api.glGetBooleanv(0x0b72,&write); // GL_DEPTH_WRITEMASK
        api.glGetDoublev(0x0b70,range); // GL_DEPTH_RANGE
        if(api.glGetError()!=0)return fail("raster-query-error");
        // Core profiles expose one polygon mode shared by both faces.
        // Compatibility profiles retain independent front/back modes.
        if(profile&1)mode[1]=mode[0]; // GL_CONTEXT_CORE_PROFILE_BIT
        if(current!=static_cast<int>(program))return fail("program");
        if(!api.glIsEnabled(0x0b71))return fail("depth-test");
        if(!write)return fail("depth-write");
        if(depth!=0x0203)return fail("depth-lequal");
        if(!api.glIsEnabled(0x0b44))return fail("cull-enabled");
        if(cull!=0x0405)return fail("cull-back");
        if(front!=0x0901)return fail("front-ccw");
        if(api.glIsEnabled(0x0be2))return fail("blend-enabled");
        if(api.glIsEnabled(0x0b90))return fail("stencil-enabled");
        if(api.glIsEnabled(0x8037))return fail("polygon-offset");
        if(api.glIsEnabled(0x864f))return fail("depth-clamp");
        if(api.glIsEnabled(0x8c89))return fail("rasterizer-discard");
        if(mode[0]!=0x1b02 || mode[1]!=0x1b02)return fail("polygon-fill");
        if(range[0]!=0. || range[1]!=1.)return fail("depth-range");
        if(viewport[0] || viewport[1] || viewport[2]!=static_cast<int>(source->extent.width) ||
            viewport[3]!=static_cast<int>(source->extent.height))return fail("viewport");
        int provoking=0,origin=0,clip=0;
        api.glGetIntegerv(0x8e4f,&provoking); // GL_PROVOKING_VERTEX
        api.glGetIntegerv(0x935c,&origin); // GL_CLIP_ORIGIN
        api.glGetIntegerv(0x935d,&clip); // GL_CLIP_DEPTH_MODE
        if(provoking!=0x8e4e)return fail("provoking-last");
        if(origin!=0x8ca1)return fail("clip-origin-lower-left");
        if(clip!=0x935e)return fail("clip-depth-negative-one-to-one");
        for(unsigned plane=0;plane<8;++plane)if(api.glIsEnabled(0x3000+plane))
            {if(diagnostic)*diagnostic="clip-distance-"+std::to_string(plane);return false;}
        for(unsigned target=0;target<4;++target)
        {
            unsigned char mask[4]{};
            api.glGetBooleani_v(0x0c23,target,mask); // GL_COLOR_WRITEMASK
            for(unsigned lane=0;lane<4;++lane)if(!mask[lane])
            {if(diagnostic)*diagnostic="color-mask-"+std::to_string(target)+"-"+std::to_string(lane);return false;}
        }
        if(api.glGetError()!=0)return fail("clip-or-mask-query-error");
        return true;
    }
    catch(...){return fail("query-exception");}
}
}
