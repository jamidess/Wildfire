// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Include GL declarations first. Caller owns GL_SCISSOR_TEST enable/restore
// (LLGLEnable in the viewer); this scope changes ONLY the box, not GL caches.
#pragma once
#include <algorithm>
class FiredodoCompositeScissorBox
{
    using SetBox = void (*)(GLint, GLint, GLsizei, GLsizei);
    GLint previous[4]{};
    SetBox setBox;

    static void setGLBox(GLint x, GLint y, GLsizei width, GLsizei height)
    {
        glScissor(x, y, width, height);
    }
public:
    explicit FiredodoCompositeScissorBox(const int* rect, SetBox setter = setGLBox) : setBox(setter)
    {
        glGetIntegerv(GL_SCISSOR_BOX,previous);
        GLint box[4]={rect[0],rect[1],rect[2],rect[3]};
        if (glIsEnabled(GL_SCISSOR_TEST))
        {
            // Never widen an existing caller clip. Use wide arithmetic for
            // arbitrary legal GL box offsets and extents.
            const long long x=std::max<long long>(box[0],previous[0]);
            const long long y=std::max<long long>(box[1],previous[1]);
            const long long r=std::min<long long>(static_cast<long long>(box[0])+box[2],static_cast<long long>(previous[0])+previous[2]);
            const long long t=std::min<long long>(static_cast<long long>(box[1])+box[3],static_cast<long long>(previous[1])+previous[3]);
            box[0]=GLint(x); box[1]=GLint(y);
            box[2]=GLint(std::max(0LL,r-x)); box[3]=GLint(std::max(0LL,t-y));
        }
        setBox(box[0],box[1],box[2],box[3]);
    }
    ~FiredodoCompositeScissorBox() { setBox(previous[0],previous[1],previous[2],previous[3]); }
    FiredodoCompositeScissorBox(const FiredodoCompositeScissorBox&)=delete;
    FiredodoCompositeScissorBox& operator=(const FiredodoCompositeScissorBox&)=delete;
};
