// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <locale>
#include <limits>
#include <cstdint>
namespace firedodo_native
{
enum class SkyUniformType { Scalar, Vector3, Integer, Matrix3 };
struct SkyUniformDefinition { const char* name; SkyUniformType type; };
inline constexpr SkyUniformDefinition skyUniformDefinitions[]={
    {"camPosLocal",SkyUniformType::Vector3}, {"lightnorm",SkyUniformType::Vector3},
    {"sunlight_color",SkyUniformType::Vector3}, {"moonlight_color",SkyUniformType::Vector3},
    {"sun_up_factor",SkyUniformType::Integer}, {"ambient_color",SkyUniformType::Vector3},
    {"blue_horizon",SkyUniformType::Vector3}, {"blue_density",SkyUniformType::Vector3},
    {"haze_horizon",SkyUniformType::Scalar}, {"haze_density",SkyUniformType::Scalar},
    {"cloud_shadow",SkyUniformType::Scalar}, {"density_multiplier",SkyUniformType::Scalar},
    {"distance_multiplier",SkyUniformType::Scalar}, {"max_y",SkyUniformType::Scalar},
    {"glow",SkyUniformType::Vector3}, {"sun_moon_glow_factor",SkyUniformType::Scalar},
    {"cube_snapshot",SkyUniformType::Integer}, {"cloud_color",SkyUniformType::Vector3},
    {"cloud_scale",SkyUniformType::Scalar}, {"cloud_pos_density1",SkyUniformType::Vector3},
    {"cloud_pos_density2",SkyUniformType::Vector3}, {"cloud_variance",SkyUniformType::Scalar},
    {"blend_factor",SkyUniformType::Scalar}, {"moisture_level",SkyUniformType::Scalar},
    {"droplet_radius",SkyUniformType::Scalar}, {"ice_level",SkyUniformType::Scalar},
    {"sky_hdr_scale",SkyUniformType::Scalar}, {"hdri_split_screen",SkyUniformType::Scalar},
    {"env_mat",SkyUniformType::Matrix3}
};
inline constexpr unsigned skyUniformComponents(SkyUniformType type)
{
    return type==SkyUniformType::Matrix3 ? 9u : type==SkyUniformType::Vector3 ? 3u : 1u;
}
enum class SkyUniformStatus { Unavailable, Inactive, Invalid, Captured };
struct SkyUniformValue
{
    SkyUniformStatus status=SkyUniformStatus::Unavailable;
    std::array<float,9> values={}; // Matrix3 is GL column-major.
};
struct SkyUniformSnapshot
{
    std::array<SkyUniformValue,sizeof(skyUniformDefinitions)/sizeof(skyUniformDefinitions[0])> fields={};
    bool validEncoding() const
    {
        for(unsigned i=0;i<fields.size();++i) {
            const auto& field=fields[i];
            if(static_cast<unsigned>(field.status)>static_cast<unsigned>(SkyUniformStatus::Captured)) return false;
            const unsigned count=skyUniformComponents(skyUniformDefinitions[i].type);
            for(unsigned c=0;c<field.values.size();++c) {
                if(!std::isfinite(field.values[c])) return false;
                if((field.status!=SkyUniformStatus::Captured || c>=count) && field.values[c]!=0) return false;
            }
        }
        return true;
    }
};
// Reader must validate reflected type and array size BEFORE writing values.
// Fresh value ownership on each call prevents stale values across programs/frames.
template<class Reader> SkyUniformSnapshot captureSkyUniforms(Reader&& read)
{
    SkyUniformSnapshot snapshot;
    for(unsigned i=0;i<snapshot.fields.size();++i) {
        auto& field=snapshot.fields[i]; const auto& definition=skyUniformDefinitions[i];
        field.status=read(definition,field.values);
        if(field.status==SkyUniformStatus::Captured) {
            for(unsigned c=0;c<skyUniformComponents(definition.type);++c)
                if(!std::isfinite(field.values[c])) field.status=SkyUniformStatus::Invalid;
        }
        if(field.status!=SkyUniformStatus::Captured) field.values={};
    }
    return snapshot;
}
inline std::string skyUniformReport(const SkyUniformSnapshot& snapshot,std::uint64_t frame,unsigned pass)
{
    std::ostringstream out; out.imbue(std::locale::classic());
    out<<std::setprecision(std::numeric_limits<float>::max_digits10);
    out<<"NativeSkyUniforms v1 frame="<<frame<<" pass="<<pass;
    for(unsigned i=0;i<snapshot.fields.size();++i) {
        const auto& field=snapshot.fields[i]; const auto& definition=skyUniformDefinitions[i];
        out<<' '<<definition.name<<'=';
        if(field.status==SkyUniformStatus::Captured) {
            for(unsigned c=0;c<skyUniformComponents(definition.type);++c) {
                if(c) out<<',';
                out<<field.values[c];
            }
        } else out<<(field.status==SkyUniformStatus::Inactive ? "inactive" :
            field.status==SkyUniformStatus::Invalid ? "invalid" : "unavailable");
    }
    out<<" scope=effective-selected-uniforms complete=false texturesCaptured=false nativeSubmission=false";
    return out.str();
}
}
