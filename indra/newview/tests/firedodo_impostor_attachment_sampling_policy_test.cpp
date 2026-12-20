// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_native_impostor_sampling.h"
#include "../firedodo_native_grass_pipeline.h"
#include "../firedodo_native_impostor_geometry_metadata.h"
#include <iostream>
#include <limits>

namespace
{
unsigned checks=0;
void check(bool value,const char* label)
{
    ++checks;
    if(!value)throw std::runtime_error(label);
}
}
int main()
{
    using namespace firedodo_native;
    using Policy=ImpostorSourceSamplingPolicy;
    try {
        const std::string original=legacyGrassShader(false);
        const std::string material="float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*input.color;";
        const std::string entry="PSOut ps(VSOut input) { PSOut output;";
        for(const auto& canonical:std::array<std::string,2>{{original,nativeImpostorGeometrySimpleShader()}}) {
            check(impostorSimpleAttachmentSourceSamplingShader(canonical,Policy::CanonicalReference)==canonical,
                "canonical ordinary and depth-owning source programs remain exactly unchanged");
            for(auto requested:{Policy::Auto,Policy::QuadBottomRowNativeV1}) {
                for(const auto dimensions:std::array<std::array<unsigned,2>,3>{{{{16,16}},{{1,512}},{{511,2}}}}) {
                    const auto packed=packImpostorAvatarRasterViewport(dimensions[0],dimensions[1]);
                    const auto selected=selectImpostorSourceSamplingPolicy(requested,true,packed);
                    const auto changed=impostorSimpleAttachmentSourceSamplingShader(canonical,selected);
                    check(selected==Policy::QuadBottomRowNativeV1&&changed!=canonical,
                        "eligible source raster promotes ordinary and depth variants for each owned even-height extent");
                    const auto pixel=changed.find(entry),helper=changed.find(nativeImpostorQuadBottomRowSamplingShader());
                    check(helper!=std::string::npos&&helper<pixel&&changed.find(nativeImpostorQuadBottomRowSamplingShader(),helper+1)==std::string::npos,
                        "one exact existing native geometry helper precedes the original canonical pixel entry");
                    const auto originalPixel=canonical.find(entry);
                    check(changed.substr(0,helper)==canonical.substr(0,originalPixel),
                        "all actual original vertex and MRT structure text is preserved before helper insertion");
                    check(changed.find("uint packedViewport=(uint)alphaData.z;")!=std::string::npos&&
                        changed.find("precise float reciprocalW=1.0/input.position.w;")!=std::string::npos,
                        "only owned source extent and actual native pixel geometry supply the correction");
                    const auto implicit=changed.find("float4 implicitTap=diffuseMap.Sample("),rephase=changed.find("float4 rephaseTap=diffuseMap.SampleGrad("),
                        choose=changed.find("float4 color=(corrected.valid>.5?rephaseTap:implicitTap)*input.color;");
                    check(implicit<choose&&rephase<choose&&choose<changed.find("clip(color.a-alphaData.x)"),
                        "both derivative taps execute before selection and the original material alpha clip");
                    check(changed.substr(changed.find("#ifdef FIREDODO_OPAQUE_SIMPLE",choose))==
                        canonical.substr(canonical.find("#ifdef FIREDODO_OPAQUE_SIMPLE",canonical.find(material))),
                        "original alpha test, vertex alpha, normal, specular and depth-owner outputs remain byte-identical");
                    check(impostorSimpleAttachmentSourceSamplingShader(canonical,
                        selectImpostorSourceSamplingPolicy(requested,true,packed,true))==canonical,
                        "physically mirrored sources never rephase their samples a second time");
                    check(impostorSimpleAttachmentSourceSamplingShader(canonical,
                        selectImpostorSourceSamplingPolicy(requested,false,packed))==canonical,
                        "main or unsupported non-source scopes retain the original shader bytes");
                }
                for(float packed:{0.f,-1.f,.5f,1024.f,packImpostorAvatarRasterViewport(16,15),
                    std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
                    check(impostorSimpleAttachmentSourceSamplingShader(canonical,
                        selectImpostorSourceSamplingPolicy(requested,true,packed))==canonical,
                        "missing odd-height nonfinite and malformed extents keep the canonical source shader");
            }
        }
        for(auto policy:{Policy::Auto,static_cast<Policy>(99)}) {
            bool refused=false;
            try{(void)impostorSimpleAttachmentSourceSamplingShader(original,policy);}catch(const std::invalid_argument&){refused=true;}
            check(refused,"shader transformation requires a selected effective identity");
        }
        for(const auto& changed:std::array<std::string,4>{{"missing source",original+original,
            original.substr(0,original.find(entry)),original.substr(0,original.find(material))}}) {
            bool refused=false;
            try{(void)impostorSimpleAttachmentSourceSamplingShader(changed,Policy::QuadBottomRowNativeV1);}catch(const std::invalid_argument&){refused=true;}
            check(refused,"changed missing or ambiguous source sampling expressions fail closed before compilation");
        }
        check(std::string(legacyGrassShader(false))==original,"shared main-scene grass shader remains unchanged");
        std::cout<<"PASS "<<checks<<" attachment source sampling policy CPU controls devices=0 GLContexts=0\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
