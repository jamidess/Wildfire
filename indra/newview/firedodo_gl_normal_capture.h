// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_texture_mips.h"

namespace firedodo_texture
{
// Api supplies DSA and buffer entry points; GL 1.1 pixel-store calls are shared
// by the viewer and hidden-context regression. Never alter texture bindings.
// Also used for legacy specular maps: both retain linear RGBA bytes and the
// driver's resident mip chain; the lighting shader owns color-space decoding.
template<typename Api>
bool captureNormal(Api& api, GLuint texture, bool hasAnisotropy,
                   std::vector<Level>& levels, float& anisotropy)
{
    levels.clear(); anisotropy = 1.f;
    if (!texture || !api.glGetTextureImage || !api.glGetTextureParameteriv ||
        !api.glGetTextureParameterfv || !api.glGetTextureLevelParameteriv || !api.glBindBuffer) return false;
    GLint minFilter = 0, magFilter = 0, wrapS = 0, wrapT = 0, base = 0, maxLevel = 0;
    api.glGetTextureParameteriv(texture, GL_TEXTURE_MIN_FILTER, &minFilter);
    api.glGetTextureParameteriv(texture, GL_TEXTURE_MAG_FILTER, &magFilter);
    api.glGetTextureParameteriv(texture, GL_TEXTURE_WRAP_S, &wrapS);
    api.glGetTextureParameteriv(texture, GL_TEXTURE_WRAP_T, &wrapT);
    api.glGetTextureParameteriv(texture, GL_TEXTURE_BASE_LEVEL, &base);
    api.glGetTextureParameteriv(texture, GL_TEXTURE_MAX_LEVEL, &maxLevel);
    GLfloat bias = 0, minLod = 0, maxLod = 0;
    api.glGetTextureParameterfv(texture, GL_TEXTURE_LOD_BIAS, &bias);
    api.glGetTextureParameterfv(texture, GL_TEXTURE_MIN_LOD, &minLod);
    api.glGetTextureParameterfv(texture, GL_TEXTURE_MAX_LOD, &maxLod);
    if (hasAnisotropy) api.glGetTextureParameterfv(texture, 0x84FE /* MAX_ANISOTROPY_EXT */, &anisotropy);
    if (glGetError() != GL_NO_ERROR || magFilter != GL_LINEAR ||
        (minFilter != GL_LINEAR && minFilter != GL_LINEAR_MIPMAP_LINEAR) ||
        wrapS != GL_REPEAT || wrapT != GL_REPEAT || base < 0 || base > 12 || maxLevel < base ||
        bias != 0.f || minLod > 0.f || maxLod < 12.f ||
        (anisotropy != 1.f && anisotropy != 2.f && anisotropy != 4.f && anisotropy != 8.f && anisotropy != 16.f))
        return false;
    struct PackState
    {
        Api& api;
        GLint buffer = 0, values[6] = {};
        const GLenum names[6] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_PIXELS,
            GL_PACK_SKIP_ROWS, GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES};
        explicit PackState(Api& a) : api(a)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
            for (int i = 0; i < 6; ++i) { glGetIntegerv(names[i], &values[i]); glPixelStorei(names[i], i == 0 ? 1 : 0); }
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        }
        ~PackState()
        {
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
            for (int i = 0; i < 6; ++i) glPixelStorei(names[i], values[i]);
        }
    } pack(api);
    UINT expectedW = 0, expectedH = 0;
    for (GLint mip = base; mip <= maxLevel && mip < base + 13; ++mip)
    {
        GLint w = 0, h = 0;
        api.glGetTextureLevelParameteriv(texture, mip, GL_TEXTURE_WIDTH, &w);
        api.glGetTextureLevelParameteriv(texture, mip, GL_TEXTURE_HEIGHT, &h);
        if (w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
            (mip != base && (UINT(w) != expectedW || UINT(h) != expectedH))) { levels.clear(); return false; }
        Level level; level.width = w; level.height = h; level.rgba.resize(size_t(w) * h * 4);
        api.glGetTextureImage(texture, mip, GL_RGBA, GL_UNSIGNED_BYTE,
            static_cast<GLsizei>(level.rgba.size()), level.rgba.data());
        if (glGetError() != GL_NO_ERROR) { levels.clear(); return false; }
        levels.push_back(std::move(level));
        if (minFilter == GL_LINEAR || (w == 1 && h == 1) || mip == maxLevel) return true;
        expectedW = w > 1 ? w / 2 : 1; expectedH = h > 1 ? h / 2 : 1;
    }
    levels.clear(); return false;
}
}
