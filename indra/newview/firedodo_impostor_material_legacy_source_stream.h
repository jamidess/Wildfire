// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_mesh_source_stream.h"
#include "firedodo_native_impostor_material_source.h"

namespace firedodo_native {
struct ImpostorMaterialLegacyStreamInput:ImpostorMeshSourceStreamInput {
    ImpostorMeshSourceStreamField normalUV,specularUV,tangents;
    bool hasNormal=false,hasSpecular=false;
};
struct ImpostorMaterialLegacyStreamRun {
    std::vector<LegacyMaterialVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::uint16_t node=0;
    ImpostorMeshSourceRunSpan span;
};
inline bool captureImpostorMaterialLegacyStream(const ImpostorMaterialLegacyStreamInput& input,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,std::vector<ImpostorMaterialLegacyStreamRun>& output)
{
    output.clear();
    if(input.indexed || input.paletteSize!=1 || input.last<input.first || !input.indices || !input.count || input.count%3 ||
       ranges.empty() || ranges.size()>ImpostorMaterialSourcePacket::maxDraws ||
       input.offset>input.indexBytes/sizeof(std::uint16_t) || input.count>input.indexBytes/sizeof(std::uint16_t)-input.offset ||
       input.count>PbrMeshSnapshot::maxIndices || std::uint64_t(input.offset)+input.count>(std::numeric_limits<std::uint32_t>::max)())return false;
    const auto read=[&](const ImpostorMeshSourceStreamField& field,std::uint32_t index,void* target,std::size_t bytes){
        if(!field.data || field.stride<bytes || field.stride>4096 || index>field.bytes/field.stride ||
           bytes>field.bytes-std::size_t(index)*field.stride)return false;
        std::memcpy(target,field.data+std::size_t(index)*field.stride,bytes);return true;
    };
    std::uint64_t cursor=input.offset;std::size_t vertices=0;
    try {
        std::vector<ImpostorMaterialLegacyStreamRun> runs;runs.reserve(ranges.size());
        for(const auto& range:ranges){
            if(range.node>=ImpostorMaterialSourcePacket::maxNodes || range.last<range.first || range.first<input.first ||
               range.last>input.last || range.offset!=cursor || !range.count || range.count%3 ||
               range.count>std::uint64_t(input.offset)+input.count-cursor)return false;
            const auto selected=std::uint64_t(range.last)-range.first+1;
            if(selected>PbrMeshSnapshot::maxVertices-vertices)return false;vertices+=std::size_t(selected);
            ImpostorMaterialLegacyStreamRun run;run.node=range.node;run.span={range.offset,range.count};
            run.vertices.resize(std::size_t(selected));run.indices.resize(range.count);
            for(std::size_t at=0;at<selected;++at){const auto source=range.first+std::uint32_t(at);auto& vertex=run.vertices[at];
                if(!read(input.positions,source,vertex.position.data(),12) || !read(input.normals,source,vertex.normal.data(),12) ||
                   !read(input.uvs,source,vertex.uv[0].data(),8) || !read(input.colors,source,vertex.color.data(),4) ||
                   (input.hasNormal && (!read(input.normalUV,source,vertex.uv[1].data(),8) || !read(input.tangents,source,vertex.tangent.data(),16))) ||
                   (input.hasSpecular && !read(input.specularUV,source,vertex.uv[2].data(),8)) ||
                   (input.rigged && !read(input.weights,source,vertex.weights.data(),16)))return false;
                if(!input.hasNormal)vertex.tangent={{1,0,0,1}}; // Unread descriptor-only lane, never shader input.
            }
            for(std::size_t at=0;at<range.count;++at){std::uint16_t element=0;
                std::memcpy(&element,input.indices+(std::size_t(range.offset)+at)*sizeof(element),sizeof(element));
                if(element<range.first || element>range.last)return false;run.indices[at]=std::uint32_t(element)-range.first;
            }
            LegacyMaterialMaterial material;material.hasNormalMap=input.hasNormal;material.hasSpecularMap=input.hasSpecular;
            if(compactLegacyMaterialIndexedVertices(run.vertices,run.indices)!=GrassCheck::Ready ||
               recoverLegacyMaterialInvalidUVs(run.vertices,run.indices,material)!=GrassCheck::Ready ||
               recoverLegacyMaterialInvalidFrames(run.vertices,run.indices,material)!=GrassCheck::Ready)return false;
            cursor+=range.count;runs.push_back(std::move(run));
        }
        if(cursor!=std::uint64_t(input.offset)+input.count)return false;output=std::move(runs);return true;
    }catch(...){output.clear();return false;}
}
}
