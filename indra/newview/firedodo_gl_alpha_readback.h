// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstdint>
#include <vector>

namespace firedodo_alpha_capture
{
template<typename Api>
bool readRGBA(Api& api, int& width, int& height, GLuint texture, std::vector<float>& pixels)
{
    struct Restore
    {
        Api& api;
        GLint buffer = 0, binding = 0;
        GLint values[8] = {};
        const GLenum names[8] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH,
            GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS, GL_PACK_SWAP_BYTES,
            GL_PACK_LSB_FIRST, GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES};
        explicit Restore(Api& a) : api(a)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            for (int i = 0; i < 8; ++i)
            {
                glGetIntegerv(names[i], &values[i]);
                glPixelStorei(names[i], i == 0 ? 1 : 0);
            }
        }
        ~Restore()
        {
            for (int i = 0; i < 8; ++i) glPixelStorei(names[i], values[i]);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
            glBindTexture(GL_TEXTURE_2D, binding);
        }
    } restore(api);
    pixels.clear();
    if (texture)
    {
        glBindTexture(GL_TEXTURE_2D, texture);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    }
    if (width <= 0 || height <= 0 || uint64_t(width) * height > 16777216) return false;
    pixels.resize(size_t(width) * height * 4);
    if (texture) glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, pixels.data());
    else
    {
        GLint readFbo = 0, drawFbo = 0, drawBuffer = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
        glGetIntegerv(GL_DRAW_BUFFER0, &drawBuffer);
        api.glBindFramebuffer(GL_READ_FRAMEBUFFER, drawFbo);
        GLint targetReadBuffer = 0;
        glGetIntegerv(GL_READ_BUFFER, &targetReadBuffer);
        glReadBuffer(drawBuffer);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, pixels.data());
        glReadBuffer(targetReadBuffer);
        api.glBindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
    }
    // Leave errors for the caller's existing GL error boundary.
    return true;
}

// Read one attached depth texture as normalized float values while preserving
// all texture and pixel-pack state touched by glGetTexImage. Unlike readRGBA,
// depth capture deliberately requires a texture: the caller must first prove
// which framebuffer attachment is being measured.
template<typename Api>
bool readDepth(Api& api, int& width, int& height, GLuint texture, std::vector<float>& pixels)
{
    struct Restore
    {
        Api& api;
        GLint buffer = 0, binding = 0;
        GLint values[8] = {};
        const GLenum names[8] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH,
            GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS, GL_PACK_SWAP_BYTES,
            GL_PACK_LSB_FIRST, GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES};
        explicit Restore(Api& a) : api(a)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            for (int i = 0; i < 8; ++i)
            {
                glGetIntegerv(names[i], &values[i]);
                glPixelStorei(names[i], i == 0 ? 1 : 0);
            }
        }
        ~Restore()
        {
            for (int i = 0; i < 8; ++i) glPixelStorei(names[i], values[i]);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
            glBindTexture(GL_TEXTURE_2D, binding);
        }
    } restore(api);
    pixels.clear();
    if (!texture) return false;
    glBindTexture(GL_TEXTURE_2D, texture);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    if (width <= 0 || height <= 0 || uint64_t(width) * height > 16777216) return false;
    pixels.resize(size_t(width) * height);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GL_FLOAT, pixels.data());
    // Leave errors for the caller's existing GL error boundary.
    return true;
}

// Read one single-channel color texture (for example the R8 water-exclusion
// mask) as normalized float values with the same strict pack-state ownership.
template<typename Api>
bool readRed(Api& api, int& width, int& height, GLuint texture, std::vector<float>& pixels)
{
    struct Restore
    {
        Api& api;
        GLint buffer = 0, binding = 0;
        GLint values[8] = {};
        const GLenum names[8] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH,
            GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS, GL_PACK_SWAP_BYTES,
            GL_PACK_LSB_FIRST, GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES};
        explicit Restore(Api& a) : api(a)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            for (int i = 0; i < 8; ++i)
            {
                glGetIntegerv(names[i], &values[i]);
                glPixelStorei(names[i], i == 0 ? 1 : 0);
            }
        }
        ~Restore()
        {
            for (int i = 0; i < 8; ++i) glPixelStorei(names[i], values[i]);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
            glBindTexture(GL_TEXTURE_2D, binding);
        }
    } restore(api);
    pixels.clear();
    if (!texture) return false;
    glBindTexture(GL_TEXTURE_2D, texture);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    if (width <= 0 || height <= 0 || uint64_t(width) * height > 16777216) return false;
    pixels.resize(size_t(width) * height);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RED, GL_FLOAT, pixels.data());
    return true;
}
}
