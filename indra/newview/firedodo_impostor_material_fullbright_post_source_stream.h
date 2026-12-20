// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_mesh_source_stream.h"
#include "firedodo_native_fullbright.h"
#include "firedodo_native_impostor_material_source.h"

namespace firedodo_native {
struct ImpostorMaterialFullbrightStreamRun {
    std::vector<FullbrightVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::uint32_t texture=0;
    std::uint16_t node=0;
    ImpostorMeshSourceRunSpan span;
};
// Fullbright consumes no normal stream. Only referenced vertices are copied;
// the final corner is the stock flat integer texture selector for a triangle.
inline bool captureImpostorMaterialFullbrightStream(const ImpostorMeshSourceStreamInput& input,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,std::vector<ImpostorMaterialFullbrightStreamRun>& output)
{
    output.clear();
    if(input.last<input.first || !input.indices || !input.count || input.count%3 || ranges.empty() ||
       ranges.size()>ImpostorMeshSourcePacket::maxDraws || !input.paletteSize || input.paletteSize>32 ||
       (!input.indexed && input.paletteSize!=1) || input.count>FullbrightSnapshot::maxIndices ||
       input.offset>input.indexBytes/sizeof(std::uint16_t) || input.count>input.indexBytes/sizeof(std::uint16_t)-input.offset ||
       std::uint64_t(input.offset)+input.count>(std::numeric_limits<std::uint32_t>::max)())return false;
    const auto read=[&](const ImpostorMeshSourceStreamField& field,std::uint32_t index,void* target,std::size_t bytes) {
        if(!field.data || field.stride<bytes || field.stride>4096 || index>field.bytes/field.stride ||
           bytes>field.bytes-std::size_t(index)*field.stride)return false;
        std::memcpy(target,field.data+std::size_t(index)*field.stride,bytes);return true;
    };
    std::uint64_t cursor=input.offset;std::size_t total=0;
    try {
        std::vector<ImpostorMaterialFullbrightStreamRun> runs;
        for(const auto& range:ranges) {
            if(range.node>=ImpostorMeshSourcePacket::maxNodes || range.last<range.first || range.first<input.first || range.last>input.last ||
               std::uint64_t(range.last)-range.first+1>FullbrightSnapshot::maxVertices ||
               range.offset!=cursor || !range.count || range.count%3 || range.count>std::uint64_t(input.offset)+input.count-cursor)return false;
            std::vector<std::uint32_t> remap;
            for(std::uint32_t triangle=0;triangle<range.count;triangle+=3) {
                std::array<std::uint16_t,3> elements{};
                for(unsigned corner=0;corner<3;++corner) {
                    std::memcpy(&elements[corner],input.indices+(std::size_t(range.offset)+triangle+corner)*2,2);
                    if(elements[corner]<range.first || elements[corner]>range.last)return false;
                }
                std::uint32_t texture=0;
                if(input.indexed) {
                    std::array<std::uint8_t,16> packed{};
                    if(!read(input.positions,elements[2],packed.data(),packed.size()))return false;
                    std::memcpy(&texture,packed.data()+12,4);
                }
                if(texture>=input.paletteSize)return false;
                if(!triangle || runs.back().texture!=texture) {
                    if(runs.size()>=ImpostorMeshSourcePacket::maxDraws)return false;
                    ImpostorMaterialFullbrightStreamRun run;run.texture=texture;run.node=range.node;run.span.firstIndex=range.offset+triangle;
                    runs.push_back(std::move(run));remap.assign(std::size_t(range.last)-range.first+1,(std::numeric_limits<std::uint32_t>::max)());
                }
                auto& run=runs.back();
                for(const auto element:elements) {
                    auto& mapped=remap[std::size_t(element)-range.first];
                    if(mapped==(std::numeric_limits<std::uint32_t>::max)()) {
                        if(total==FullbrightSnapshot::maxVertices)return false;
                        FullbrightVertex vertex;
                        if(!read(input.positions,element,vertex.position.data(),12) || !read(input.uvs,element,vertex.uv.data(),8) ||
                           !read(input.colors,element,vertex.color.data(),4) || (input.rigged && !read(input.weights,element,vertex.weights.data(),16)))return false;
                        for(float value:vertex.position)if(!std::isfinite(value))return false;
                        for(float value:vertex.uv)if(!std::isfinite(value))return false;
                        if(input.rigged && !validSkinWeights(vertex.weights,SkinPalette::maxJoints))return false;
                        mapped=static_cast<std::uint32_t>(run.vertices.size());run.vertices.push_back(vertex);++total;
                    }
                    run.indices.push_back(mapped);
                }
                run.span.indexCount+=3;cursor+=3;
            }
        }
        if(cursor!=std::uint64_t(input.offset)+input.count)return false;
        output=std::move(runs);return true;
    }catch(...){output.clear();return false;}
}
}
