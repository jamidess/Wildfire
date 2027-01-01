// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_ui_shapes.h
 * @brief What the new interface is drawn with: round boxes, soft light, short strokes and text in changing colours.
 *
 * Everything is drawn from numbers, so it is sharp at every interface size and needs no picture files. All measures are
 * in the interface's own units, from the bottom left of the view that is being drawn.
 */

#pragma once

#include "llfontgl.h"
#include "llrect.h"
#include "llstring.h"
#include "v2math.h"
#include "v4color.h"

#include <initializer_list>

namespace wildfire_ui
{
    // The colour as it is written on the web: 0xff8c38 and how much of it is seen.
    LLColor4 rgb(U32 hex, F32 opacity = 1.f);

    // Quick at first and soft at the end: how much of a way from 0 to 1 is done after this part of its time.
    F32 eased(F32 part);

    // How large one of the screen's own pixels is.
    F32 pixel();

    // The same box with its edges moved to the nearest pixels, which keeps thin lines sharp at every interface size.
    LLRectf snapped(const LLRectf& box);
    LLRectf snapped(const LLRect& box);

    // A colour that changes from the top edge, over a point on the way (0 is the top, 1 the bottom), to the bottom edge.
    struct Shade
    {
        Shade(const LLColor4& all) : top(all), middle(all), bottom(all), at(0.5f) {}
        Shade(const LLColor4& from, const LLColor4& over, F32 where, const LLColor4& to)
        :   top(from), middle(over), bottom(to), at(where) {}

        LLColor4 top, middle, bottom;
        F32 at;
        F32 begins = 0.f;   // the first colour lasts until here
    };

    void roundBox(const LLRectf& box, F32 radius, const Shade& shade);
    // A line along the inside of the box's edge.
    void roundLine(const LLRectf& box, F32 radius, F32 width, const LLColor4& color);
    // The light on the upper edge of something solid, this high in the middle and thinner where the edge turns down.
    void topLight(const LLRectf& box, F32 radius, F32 height, const LLColor4& color);
    // Light around a box, as wide as a shadow with this blur on the web.
    void glow(const LLRectf& box, F32 blur, const LLColor4& color);
    // A solid shape without dents that reaches this far out from its points. They follow each other to the left around it.
    void solid(std::initializer_list<LLVector2> points, F32 radius, const LLColor4& color);
    // Strokes with round ends from point to point.
    void strokes(std::initializer_list<LLVector2> points, F32 width, const LLColor4& color);
    // A box that goes from one colour to another, from left to right or from the bottom up.
    void fadeAcross(const LLRectf& box, const LLColor4& left, const LLColor4& right);
    void fadeUp(const LLRectf& box, const LLColor4& bottom, const LLColor4& top);

    // The font for a size in interface units. Weights are 400, 500, 600 and 700; where the chosen font files lack one of
    // them the nearest of the plain and the bold is used.
    const LLFontGL* font(S32 weight, F32 size);

    // Text whose letters stand closer or wider than the font's own by "spacing". It is drawn on its baseline.
    F32 textWidth(const LLFontGL* font, const LLWString& text, F32 spacing = 0.f);
    void drawText(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, const LLColor4& color);
    // The colour changes from the first letter over a point on the way to the last one.
    void drawText(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, const Shade& along);
    // For a text with a number in it that changes: every digit gets as much room as the widest one, so that the rest of the
    // line stands still.
    F32 countingWidth(const LLFontGL* font, const LLWString& text, F32 spacing = 0.f);
    void drawCounting(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, const Shade& along);
    // The baseline that puts a line of text in the middle of a row.
    F32 baselineFor(const LLFontGL* font, F32 middle);
    // The text, cut and ended with three dots if it is wider than there is room for.
    LLWString fitted(const LLFontGL* font, const LLWString& text, F32 spacing, F32 room);
}
