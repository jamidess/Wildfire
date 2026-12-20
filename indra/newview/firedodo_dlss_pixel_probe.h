// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_dlss
{
// Diagnostic DSA readback: no framebuffer or texture binding changes. Caller
// supplies a valid single-sample texture and an in-bounds texel coordinate.
template<typename Api>
bool readProbePixel(Api& api, GLuint texture, GLenum format, int x, int y,
                    void* output, GLsizei bytes, GLenum type = GL_FLOAT, int width=1, int height=1)
{
    if (!texture || !api.glGetTextureSubImage || !api.glBindBuffer) return false;
    struct Restore
    {
        Api& api;
        GLint buffer = 0, values[8] = {};
        const GLenum names[8] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH,
            GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS, GL_PACK_SWAP_BYTES,
            GL_PACK_LSB_FIRST, GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES};
        explicit Restore(Api& a) : api(a)
        {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            for (int i=0;i<8;++i)
            {
                glGetIntegerv(names[i], &values[i]);
                glPixelStorei(names[i], i == 0 ? 1 : 0);
            }
        }
        ~Restore()
        {
            for (int i=0;i<8;++i) glPixelStorei(names[i], values[i]);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
        }
    } restore(api);
    api.glGetTextureSubImage(texture, 0, x, y, 0, width, height, 1,
                             format, type, bytes, output);
    // GL errors remain visible to the existing viewer/test error boundary.
    return true;
}
}
