// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_ui_shapes.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_ui_shapes.h"

#include "llfontregistry.h"
#include "llrender.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace wildfire_ui
{
namespace
{
    constexpr S32 kCornerSteps = 12;    // in a quarter of a circle: a tenth of a pixel off at the largest corner used

    // A point on the right half of a round box, from the top edge down.
    struct Rim
    {
        F32 x, y;       // on the edge itself
        F32 nx, ny;     // straight out from it
        F32 soft;       // how much of the pixel at the edge is blended: none where the edge follows the pixels
    };

    struct Contour
    {
        std::array<Rim, 2 * (kCornerSteps + 1) + 1> points;
        S32 count = 0;
    };

    // Straight edges lie on the pixels already and would only get blurred. The blending comes in as soon as the edge turns.
    F32 softness(F32 angle)
    {
        return llmin(1.f, 8.f * fabsf(sinf(2.f * angle)));
    }

    Contour rightHalf(const LLRectf& box, F32 radius, F32 extra_height)
    {
        Contour contour;
        const F32 r = llclamp(radius, 0.f, 0.5f * llmin(box.getWidth(), box.getHeight()));
        const F32 x = box.mRight - r;
        const auto add = [&](F32 middle, F32 angle)
        {
            const F32 nx = cosf(angle), ny = sinf(angle);
            contour.points[contour.count++] = { x + r * nx, middle + r * ny, nx, ny, r > 0.f ? softness(angle) : 0.f };
        };
        for (S32 i = 0; i <= kCornerSteps; ++i)
        {
            add(box.mTop - r, F_PI_BY_TWO * (1.f - (F32)i / kCornerSteps));
        }
        if (extra_height < box.mTop - r && extra_height > box.mBottom + r)
        {
            contour.points[contour.count++] = { box.mRight, extra_height, 1.f, 0.f, 0.f };
        }
        for (S32 i = 0; i <= kCornerSteps; ++i)
        {
            add(box.mBottom + r, -F_PI_BY_TWO * (F32)i / kCornerSteps);
        }
        return contour;
    }

    void put(F32 x, F32 y, const LLColor4& color)
    {
        gGL.color4fv(color.mV);
        gGL.vertex2f(x, y);
    }

    struct Corner { F32 x, y; LLColor4 color; };

    // Four corners in turn around the box.
    void four(const Corner& a, const Corner& b, const Corner& c, const Corner& d)
    {
        put(a.x, a.y, a.color);
        put(b.x, b.y, b.color);
        put(c.x, c.y, c.color);
        put(a.x, a.y, a.color);
        put(c.x, c.y, c.color);
        put(d.x, d.y, d.color);
    }

    void beginShapes()
    {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
        gGL.begin(LLRender::TRIANGLES);
    }

    LLColor4 between(const Shade& shade, F32 t)
    {
        if (t <= shade.begins) return shade.top;
        if (t >= 1.f) return shade.bottom;
        if (t < shade.at) return lerp(shade.top, shade.middle, (t - shade.begins) / (shade.at - shade.begins));
        return lerp(shade.middle, shade.bottom, (t - shade.at) / llmax(1.f - shade.at, 0.0001f));
    }

    LLColor4 clear(LLColor4 color)
    {
        color.mV[VALPHA] = 0.f;
        return color;
    }

    // How much of a shadow with this spread is left at a place between or outside two edges.
    F32 shadowAt(F32 place, F32 low, F32 high, F32 sigma)
    {
        const F32 scale = 1.f / (sigma * F_SQRT2);
        return 0.5f * (erff((place - low) * scale) - erff((place - high) * scale));
    }

    // Where the shadow has to be worked out along one side: close together around the edges, nothing in a flat middle.
    std::vector<F32> shadowSteps(F32 low, F32 high, F32 sigma)
    {
        const F32 reach = 2.6f * sigma, step = 0.5f * sigma;
        std::vector<F32> places;
        const auto spread = [&](F32 from, F32 to)
        {
            const S32 count = llmax(1, llceil((to - from) / step));
            for (S32 i = 0; i <= count; ++i)
            {
                places.push_back(from + (to - from) * (F32)i / (F32)count);
            }
        };
        if (high - low > 2.f * reach + step)
        {
            spread(low - reach, low + reach);
            spread(high - reach, high + reach);
        }
        else
        {
            spread(low - reach, high + reach);
        }
        return places;
    }

    F32 letterAt(const LLFontGL* font, const LLWString& text, S32 index, F32 spacing, F32& width)
    {
        width = font->getWidthF32(text.c_str(), index, 1);
        return font->getWidthF32(text.c_str(), 0, index + 1) - width + spacing * (F32)index;
    }

    bool isDigit(llwchar letter)
    {
        return letter >= '0' && letter <= '9';
    }

    F32 widestDigit(const LLFontGL* font)
    {
        F32 widest = 0.f;
        for (llwchar digit = '0'; digit <= '9'; ++digit)
        {
            widest = llmax(widest, font->getWidthF32(&digit, 0, 1));
        }
        return widest;
    }
}

LLColor4 rgb(U32 hex, F32 opacity)
{
    return LLColor4((F32)((hex >> 16) & 0xff) / 255.f, (F32)((hex >> 8) & 0xff) / 255.f, (F32)(hex & 0xff) / 255.f, opacity);
}

F32 eased(F32 part)
{
    const F32 left = 1.f - llclamp(part, 0.f, 1.f);
    return 1.f - left * left * left;
}

F32 pixel()
{
    return 1.f / llmax(gGL.getUIScale().mV[VY], 0.1f);
}

LLRectf snapped(const LLRectf& box)
{
    const LLVector3 moved = gGL.getUITranslation(), scale = gGL.getUIScale();
    const auto snap = [&](F32 place, S32 axis)
    {
        return (F32)ll_round((place + moved.mV[axis]) * scale.mV[axis]) / scale.mV[axis] - moved.mV[axis];
    };
    return LLRectf(snap(box.mLeft, VX), snap(box.mTop, VY), snap(box.mRight, VX), snap(box.mBottom, VY));
}

LLRectf snapped(const LLRect& box)
{
    return snapped(LLRectf((F32)box.mLeft, (F32)box.mTop, (F32)box.mRight, (F32)box.mBottom));
}

void roundBox(const LLRectf& box, F32 radius, const Shade& shade)
{
    const F32 height = box.getHeight();
    if (height <= 0.f || box.getWidth() <= 0.f) return;

    const Contour contour = rightHalf(box, radius, box.mTop - shade.at * height);
    const F32 half = 0.5f * pixel(), sides = box.mLeft + box.mRight;
    const auto at = [&](const Rim& rim, bool left, F32 out)
    {
        const F32 x = rim.x + rim.nx * out, y = rim.y + rim.ny * out;
        return Corner{ left ? sides - x : x, y, between(shade, (box.mTop - y) / height) };
    };

    beginShapes();
    for (S32 i = 0; i + 1 < contour.count; ++i)
    {
        const Rim& a = contour.points[i];
        const Rim& b = contour.points[i + 1];
        four(at(a, true, -half * a.soft), at(a, false, -half * a.soft), at(b, false, -half * b.soft), at(b, true, -half * b.soft));
        for (bool left : { false, true })
        {
            if (a.soft <= 0.f && b.soft <= 0.f) continue;
            Corner out_a = at(a, left, half * a.soft), out_b = at(b, left, half * b.soft);
            out_a.color = clear(out_a.color);
            out_b.color = clear(out_b.color);
            four(at(a, left, -half * a.soft), out_a, out_b, at(b, left, -half * b.soft));
        }
    }
    gGL.end();
}

void roundLine(const LLRectf& box, F32 radius, F32 width, const LLColor4& color)
{
    if (box.getHeight() <= 0.f || box.getWidth() <= 0.f) return;

    // A whole number of pixels, so that the straight parts are as sharp as the corners.
    const F32 one = pixel(), half = 0.5f * one;
    width = one * (F32)llmax(1, ll_round(width / one));
    const Contour contour = rightHalf(box, radius, F32_MAX);
    const F32 sides = box.mLeft + box.mRight;
    const LLColor4 none = clear(color);

    // Around the whole box: down on the right, and up again on the left.
    const S32 count = 2 * contour.count;
    const auto at = [&](S32 index, F32 out, F32 soft, const LLColor4& shade)
    {
        index %= count;
        const bool left = index >= contour.count;
        const Rim& rim = contour.points[left ? count - 1 - index : index];
        const F32 along = out + soft * rim.soft;
        const F32 x = rim.x + rim.nx * along, y = rim.y + rim.ny * along;
        return Corner{ left ? sides - x : x, y, shade };
    };

    beginShapes();
    for (S32 i = 0; i < count; ++i)
    {
        four(at(i, 0.f, half, none), at(i + 1, 0.f, half, none), at(i + 1, 0.f, -half, color), at(i, 0.f, -half, color));
        four(at(i, 0.f, -half, color), at(i + 1, 0.f, -half, color), at(i + 1, -width, half, color), at(i, -width, half, color));
        four(at(i, -width, half, color), at(i + 1, -width, half, color), at(i + 1, -width, -half, none), at(i, -width, -half, none));
    }
    gGL.end();
}

void topLight(const LLRectf& box, F32 radius, F32 height, const LLColor4& color)
{
    const Contour contour = rightHalf(box, radius, F32_MAX);
    const F32 half = 0.5f * pixel(), sides = box.mLeft + box.mRight;
    // Up the left corner, along the top and down the right corner. It gets weaker as the edge turns away from the light.
    const auto at = [&](S32 index, F32 out, F32 down, F32 part)
    {
        const bool left = index <= kCornerSteps;
        const Rim& rim = contour.points[left ? kCornerSteps - index : index - kCornerSteps - 1];
        const F32 x = rim.x + rim.nx * out * rim.soft, y = rim.y + rim.ny * out * rim.soft - down;
        LLColor4 shade = color;
        shade.mV[VALPHA] *= part * rim.ny * rim.ny;
        return Corner{ left ? sides - x : x, y, shade };
    };

    beginShapes();
    for (S32 i = 0; i < 2 * kCornerSteps + 1; ++i)
    {
        four(at(i, half, 0.f, 0.f), at(i + 1, half, 0.f, 0.f), at(i + 1, -half, 0.f, 1.f), at(i, -half, 0.f, 1.f));
        four(at(i, -half, 0.f, 1.f), at(i + 1, -half, 0.f, 1.f), at(i + 1, 0.f, height - half, 1.f), at(i, 0.f, height - half, 1.f));
        four(at(i, 0.f, height - half, 1.f), at(i + 1, 0.f, height - half, 1.f), at(i + 1, 0.f, height + half, 0.f), at(i, 0.f, height + half, 0.f));
    }
    gGL.end();
}

void glow(const LLRectf& box, F32 blur, const LLColor4& color)
{
    const F32 sigma = 0.5f * blur;
    if (sigma <= 0.f || color.mV[VALPHA] <= 0.f) return;

    const std::vector<F32> across = shadowSteps(box.mLeft, box.mRight, sigma), up = shadowSteps(box.mBottom, box.mTop, sigma);
    std::vector<F32> part_across(across.size()), part_up(up.size());
    std::transform(across.begin(), across.end(), part_across.begin(), [&](F32 x) { return shadowAt(x, box.mLeft, box.mRight, sigma); });
    std::transform(up.begin(), up.end(), part_up.begin(), [&](F32 y) { return shadowAt(y, box.mBottom, box.mTop, sigma); });
    const auto at = [&](std::size_t i, std::size_t j)
    {
        LLColor4 shade = color;
        shade.mV[VALPHA] *= part_across[i] * part_up[j];
        return Corner{ across[i], up[j], shade };
    };

    beginShapes();
    for (std::size_t j = 0; j + 1 < up.size(); ++j)
    {
        for (std::size_t i = 0; i + 1 < across.size(); ++i)
        {
            four(at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
        }
    }
    gGL.end();
}

void solid(std::initializer_list<LLVector2> points, F32 radius, const LLColor4& color)
{
    constexpr S32 steps = 8;    // in the round of each corner
    const F32 half = 0.5f * pixel();
    const LLColor4 none = clear(color);
    const std::size_t count = points.size();
    const auto way = [&](std::size_t from, std::size_t to)
    {
        const LLVector2 step = points.begin()[to % count] - points.begin()[from % count];
        return atan2f(step.mV[VY], step.mV[VX]);
    };

    std::vector<Corner> inner, outer;
    for (std::size_t i = 0; i < count; ++i)
    {
        const LLVector2& middle = points.begin()[i];
        const F32 comes = way(i + count - 1, i);
        F32 turn = way(i, i + 1) - comes;
        if (turn <= 0.f) turn += F_TWO_PI;
        for (S32 step = 0; step <= steps; ++step)
        {
            const F32 angle = comes - F_PI_BY_TWO + turn * (F32)step / steps;
            const F32 nx = cosf(angle), ny = sinf(angle);
            inner.push_back({ middle.mV[VX] + nx * (radius - half), middle.mV[VY] + ny * (radius - half), color });
            outer.push_back({ middle.mV[VX] + nx * (radius + half), middle.mV[VY] + ny * (radius + half), none });
        }
    }

    beginShapes();
    for (std::size_t i = 0; i < inner.size(); ++i)
    {
        const std::size_t next = (i + 1) % inner.size();
        put(inner[0].x, inner[0].y, color);
        put(inner[i].x, inner[i].y, color);
        put(inner[next].x, inner[next].y, color);
        four(inner[i], outer[i], outer[next], inner[next]);
    }
    gGL.end();
}

void strokes(std::initializer_list<LLVector2> points, F32 width, const LLColor4& color)
{
    for (const LLVector2* point = points.begin(); point + 1 < points.end(); ++point)
    {
        solid({ point[0], point[1] }, 0.5f * width, color);
    }
}

void fadeAcross(const LLRectf& box, const LLColor4& left, const LLColor4& right)
{
    beginShapes();
    four({ box.mLeft, box.mBottom, left }, { box.mRight, box.mBottom, right }, { box.mRight, box.mTop, right }, { box.mLeft, box.mTop, left });
    gGL.end();
}

void fadeUp(const LLRectf& box, const LLColor4& bottom, const LLColor4& top)
{
    beginShapes();
    four({ box.mLeft, box.mBottom, bottom }, { box.mRight, box.mBottom, bottom }, { box.mRight, box.mTop, top }, { box.mLeft, box.mTop, top });
    gGL.end();
}

const LLFontGL* font(S32 weight, F32 size)
{
    // Asked for with every frame, and looked up once. The fonts live as long as the viewer.
    static std::map<std::pair<S32, S32>, const LLFontGL*> known;
    const auto [place, is_new] = known.try_emplace({ weight, ll_round(size * 100.f) }, nullptr);
    if (is_new)
    {
        std::array<char, 16> digits{};
        const auto written = std::to_chars(digits.data(), digits.data() + digits.size(), size * 0.75f, std::chars_format::fixed, 2);
        const std::string points(digits.data(), written.ptr);
        const auto look = [&](const std::string& name, U8 style) { return LLFontGL::getFont(LLFontDescriptor(name, points, style)); };

        const LLFontGL* found = nullptr;
        if (weight == 500 || weight == 600)
        {
            found = look("SansSerif" + std::to_string(weight), LLFontGL::NORMAL);
        }
        if (!found)
        {
            found = look("SansSerif", weight >= 600 ? LLFontGL::BOLD : LLFontGL::NORMAL);
        }
        place->second = found ? found : LLFontGL::getFontSansSerif();
    }
    return place->second;
}

F32 textWidth(const LLFontGL* font, const LLWString& text, F32 spacing)
{
    if (text.empty()) return 0.f;
    return font->getWidthF32(text.c_str(), 0, (S32)text.size()) + spacing * (F32)(text.size() - 1);
}

void drawText(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, const LLColor4& color)
{
    if (spacing == 0.f)
    {
        font->render(text, 0, x, baseline, color, LLFontGL::LEFT, LLFontGL::BASELINE, LLFontGL::NORMAL, LLFontGL::NO_SHADOW);
        return;
    }
    for (S32 i = 0; i < (S32)text.size(); ++i)
    {
        F32 width = 0.f;
        const F32 left = letterAt(font, text, i, spacing, width);
        font->render(text, i, x + left, baseline, color, LLFontGL::LEFT, LLFontGL::BASELINE, LLFontGL::NORMAL, LLFontGL::NO_SHADOW, 1);
    }
}

void drawText(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, const Shade& along)
{
    const F32 whole = llmax(textWidth(font, text, spacing), 1.f);
    for (S32 i = 0; i < (S32)text.size(); ++i)
    {
        F32 width = 0.f;
        const F32 left = letterAt(font, text, i, spacing, width);
        font->render(text, i, x + left, baseline, between(along, (left + 0.5f * width) / whole),
                     LLFontGL::LEFT, LLFontGL::BASELINE, LLFontGL::NORMAL, LLFontGL::NO_SHADOW, 1);
    }
}

F32 countingWidth(const LLFontGL* font, const LLWString& text, F32 spacing)
{
    const F32 widest = widestDigit(font);
    F32 width = textWidth(font, text, spacing);
    for (llwchar letter : text)
    {
        if (isDigit(letter)) width += widest - font->getWidthF32(&letter, 0, 1);
    }
    return width;
}

void drawCounting(const LLFontGL* font, const LLWString& text, F32 x, F32 baseline, F32 spacing, const Shade& along)
{
    const F32 whole = llmax(countingWidth(font, text, spacing), 1.f), widest = widestDigit(font);
    F32 moved = 0.f;
    for (S32 i = 0; i < (S32)text.size(); ++i)
    {
        F32 width = 0.f;
        F32 left = letterAt(font, text, i, spacing, width) + moved;
        if (isDigit(text[i]))
        {
            left += 0.5f * (widest - width);
            moved += widest - width;
        }
        font->render(text, i, x + left, baseline, between(along, (left + 0.5f * width) / whole),
                     LLFontGL::LEFT, LLFontGL::BASELINE, LLFontGL::NORMAL, LLFontGL::NO_SHADOW, 1);
    }
}

F32 baselineFor(const LLFontGL* font, F32 middle)
{
    return middle - 0.5f * (font->getAscenderHeight() - font->getDescenderHeight());
}

LLWString fitted(const LLFontGL* font, const LLWString& text, F32 spacing, F32 room)
{
    if (textWidth(font, text, spacing) <= room) return text;

    LLWString cut = text;
    while (!cut.empty())
    {
        cut.pop_back();
        while (!cut.empty() && cut.back() == ' ') cut.pop_back();
        const LLWString with_dots = cut + (llwchar)0x2026;
        if (textWidth(font, with_dots, spacing) <= room) return with_dots;
    }
    return cut;
}
}
