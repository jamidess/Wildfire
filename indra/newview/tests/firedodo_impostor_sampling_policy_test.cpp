// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_impostor_sampling.h"
#include <iostream>
#include <limits>

namespace
{
unsigned checks=0;
void check(bool value,const char* label)
{
    ++checks;
    if(!value) throw std::runtime_error(label);
}
}

int main()
{
    using namespace firedodo_native;
    using Policy=ImpostorSourceSamplingPolicy;
    try {
        for(auto requested:{Policy::Auto,Policy::QuadBottomRowNativeV1}) {
            for(auto width:{1u,511u,512u}) for(auto height:{2u,512u}) {
                const auto packed=packImpostorAvatarRasterViewport(width,height);
                check(selectImpostorSourceSamplingPolicy(requested,true,packed)==Policy::QuadBottomRowNativeV1,
                    "eligible even-height source selects native geometry sampling including odd width");
                check(selectImpostorSourceSamplingPolicy(requested,false,packed)==Policy::CanonicalReference,
                    "non-source or non-D24 scope always selects original canonical shader");
                check(selectImpostorSourceSamplingPolicy(requested,true,packed,true)==Policy::CanonicalReference,
                    "physically mirrored source already matches GL quad rows and never applies old unmirrored rephasing");
                check(selectImpostorSourceSamplingPolicy(requested,true,packed,false)==
                    selectImpostorSourceSamplingPolicy(requested,true,packed),
                    "explicit unmirrored orientation retains every original three-argument sampling-policy result");
            }
            for(auto height:{1u,3u,511u})
                check(selectImpostorSourceSamplingPolicy(requested,true,
                    packImpostorAvatarRasterViewport(512,height))==Policy::CanonicalReference,
                    "odd source height selects original PS at whole-packet admission");
            for(float packed:{0.f,-1.f,.5f,1024.f,512.f,525825.f,
                std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
                check(selectImpostorSourceSamplingPolicy(requested,true,packed)==Policy::CanonicalReference,
                    "missing invalid nonfinite and out-of-bounds packed extents retain original PS");
        }
        check(selectImpostorSourceSamplingPolicy(Policy::CanonicalReference,true,
            packImpostorAvatarRasterViewport(512,512))==Policy::CanonicalReference,
            "explicit historical reference never promotes");
        const auto invalid=static_cast<Policy>(99);
        check(!validImpostorSourceSamplingPolicy(invalid) &&
            selectImpostorSourceSamplingPolicy(invalid,true,524800.f)==Policy::CanonicalReference,
            "invalid policy is not an effective Quad shader identity");
        const std::string canonical=R"(
VOut vs(VIn input) { return canonicalVertex(input); }
struct POut { float4 diffuse:SV_Target0; float4 specular:SV_Target1; float4 normal:SV_Target2; };
POut ps(VOut input) {
    POut output; float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);
    clip(tap.a-drawData.z); output.diffuse=float4(tap.rgb,0);
    output.specular=0; output.normal=float4(input.normal.xy,0,.34); return output;
}
)";
        check(impostorSourceSamplingShader(canonical,Policy::CanonicalReference)==canonical,
            "canonical source is byte-preserved");
        for(auto requested:{Policy::Auto,Policy::CanonicalReference,Policy::QuadBottomRowNativeV1})
            check(impostorSourceSamplingShader(canonical,selectImpostorSourceSamplingPolicy(requested,true,
                packImpostorAvatarRasterViewport(512,512),true))==canonical,
                "every mirrored positive-viewport request compiles the unchanged canonical pixel shader");
        const auto selected=impostorSourceSamplingShader(canonical,Policy::QuadBottomRowNativeV1);
        const auto body=selected.find("POut ps(VOut input)");
        check(body!=std::string::npos && selected.find(nativeImpostorQuadBottomRowSamplingShader())<body,
            "one shared admitted helper is embedded before actual pixel entry");
        check(selected.find("VOut vs(VIn input) { return canonicalVertex(input); }")==canonical.find(
            "VOut vs(VIn input) { return canonicalVertex(input); }"),"original VS text is untouched");
        check(selected.find("precise float reciprocalW=1.0/input.position.w;")!=std::string::npos &&
            selected.find("float2 sourceExtent=float2(packedViewport&1023u,packedViewport>>10);")!=std::string::npos,
            "geometry reciprocal-W and existing packed source extent supply helper");
        check(selected.find("float4 implicitTap=diffuseMap.Sample(",body)<selected.find("float4 tap=corrected.valid",body) &&
            selected.find("float4 rephaseTap=diffuseMap.SampleGrad(",body)<selected.find("float4 tap=corrected.valid",body) &&
            selected.find("float4 tap=corrected.valid>.5?rephaseTap:implicitTap;",body)<selected.find("clip(tap.a",body),
            "ordinary fallback and explicit tap execute before selection and original discard");
        check(selected.find("output.specular=0; output.normal=float4(input.normal.xy,0,.34);")!=std::string::npos,
            "original non-sampling MRT expressions are untouched");
        const auto emissive="#define FIREDODO_AVATAR_EMISSIVE 1\n"+canonical;
        check(impostorSourceSamplingShader(emissive,Policy::CanonicalReference)==emissive &&
            impostorSourceSamplingShader(emissive,Policy::QuadBottomRowNativeV1).find(
                "#define FIREDODO_AVATAR_EMISSIVE 1\n")==0,"emissive source prefix remains exact in both policies");
        for(const auto& changed:std::array<std::string,3>{{"missing canonical entry",canonical+canonical,
            canonical.substr(0,canonical.find("POut ps(VOut input)"))}}) {
            bool rejected=false;
            try { (void)impostorSourceSamplingShader(changed,Policy::QuadBottomRowNativeV1); }
            catch(const std::invalid_argument&) { rejected=true; }
            check(rejected,"ambiguous or changed canonical source fails closed before compilation");
        }
        bool rejectedAuto=false;
        try { (void)impostorSourceSamplingShader(canonical,Policy::Auto); }
        catch(const std::invalid_argument&) { rejectedAuto=true; }
        check(rejectedAuto,"shader generation requires a selected policy rather than an Auto request");
        std::cout<<"PASS "<<checks<<" source sampling policy CPU controls\n";
        return 0;
    }
    catch(const std::exception& error) {
        std::cerr<<"FAIL "<<error.what()<<"\n"; return 1;
    }
}
