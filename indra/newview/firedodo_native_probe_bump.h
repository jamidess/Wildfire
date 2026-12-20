// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable admission of the stock deferred BUMP source family.
#pragma once

#include "firedodo_native_legacy_material.h"

namespace firedodo_native
{
// BUMP reuses the material container, not the material pool's 24-pass order.
// Its two invocations are all static draws followed by all rigged draws.
inline bool probeBumpSourceOrder(const LegacyMaterialSnapshot& source)
{
    bool rigged=false;
    for(const auto& draw:source.draws())
    {
        const auto& material=draw.material;
        if((rigged && !draw.skinned) || !material.hasNormalMap || material.hasSpecularMap ||
            material.emissiveBrightness!=0 || !std::isfinite(material.minimumAlpha) ||
            material.minimumAlpha<0 || material.minimumAlpha>1 ||
            draw.textureIndices[2]!=draw.textureIndices[0] || draw.samplerIndices[2]!=draw.samplerIndices[0] ||
            (material.alphaMode!=LegacyMaterialAlphaMode::Opaque &&
             material.alphaMode!=LegacyMaterialAlphaMode::AlphaMask))return false;
        rigged|=draw.skinned;
    }
    return true;
}
inline bool probeBumpSourceInputEmpty(const LegacyMaterialSnapshot& source,const GrassFrameView& view)
{
    const auto& id=source.identity();
    return !id.frame && !id.epoch && !id.resource && !id.revision &&
        source.vertices().empty() && source.indices().empty() && source.draws().empty() &&
        source.textures().empty() && source.samplerTextureIndices().empty() &&
        !view.width && !view.height && view.matrices.empty() && view.clear==std::array<float,4>{};
}
inline bool probeBumpSourceGeometryValid(const LegacyMaterialSnapshot& source,const GrassFrameView& view,
    Id frame,Extent extent)
{
    if(!frame || frame==invalidCompletion || !extent.valid() || !source.ready() ||
        source.identity().frame!=frame || !view.valid(source.draws().size()) ||
        view.width!=extent.width || view.height!=extent.height || !probeBumpSourceOrder(source))return false;
    for(const auto image:source.samplerTextureIndices())if(image>=source.textures().size())return false;
    for(std::size_t index=0;index<source.draws().size();++index)
    {
        const auto& draw=source.draws()[index];const auto& palette=view.matrices[index].skin.joints;
        if(draw.skinned!=!palette.empty() || !draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
            draw.firstVertex>source.vertices().size() || draw.vertexCount>source.vertices().size()-draw.firstVertex ||
            draw.firstIndex>source.indices().size() || draw.indexCount>source.indices().size()-draw.firstIndex)return false;
        for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
            if(source.indices()[at]<draw.firstVertex || source.indices()[at]-draw.firstVertex>=draw.vertexCount)return false;
        for(unsigned role=0;role<3;++role)
            if(draw.textureIndices[role]>=source.textures().size() ||
                draw.samplerIndices[role]>=source.samplerTextureIndices().size())return false;
        if(draw.skinned)for(std::size_t at=draw.firstVertex;
            at<static_cast<std::size_t>(draw.firstVertex)+draw.vertexCount;++at)
            if(!validSkinWeights(source.vertices()[at].weights,palette.size()))return false;
    }
    return true;
}
}
