// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_d3d12_startup_menu.h"
#include <memory>
#include <utility>

namespace firedodo_login_menu_trial
{
using firedodo_d3d12_startup_menu::PixelRect;

struct MenuFrameKey
{
    const void* owner;
    std::uint64_t frame;
    std::uint32_t width, height;
};

struct MenuPacket
{
    MenuFrameKey key;
    PixelRect clip;
    std::shared_ptr<const firedodo_d3d12_debug_text::AtlasPages> pages;
    std::vector<firedodo_d3d12_debug_text::TerminalVertex> vertices;
    std::vector<firedodo_d3d12_debug_text::FullOverlayRun> runs;
};

struct MenuPaintTransform
{
    float originX, originY, scaleX, scaleY;
};

// Paint is the LLMenuBarCachedPaint returned at the original draw call. Pages
// are copied from that same combined glyph geometry while its atlas is leased.
template<class Paint>
std::optional<MenuPacket> makeMenuPacket(const Paint& paint, MenuFrameKey key, PixelRect clip,
    MenuPaintTransform transform, std::shared_ptr<const firedodo_d3d12_debug_text::AtlasPages> pages) noexcept
{
    using namespace firedodo_d3d12_debug_text;
    if (!pages || !key.owner || !key.frame || !key.width || !key.height ||
        key.width > 32768u || key.height > 32768u || clip.empty() ||
        clip.left < 0 || clip.top < 0 || static_cast<std::uint32_t>(clip.right) > key.width ||
        static_cast<std::uint32_t>(clip.bottom) > key.height || paint.runs.empty() || paint.runs[0].batchCount ||
        !(paint.runs[0].rect == paint.bounds) || paint.runs[0].color.mV[3] != 1.f ||
        paint.glyphs.vertices.size() > kMaxFullOverlayVertices) return {};

    const auto x = [&](float v) { return (v + transform.originX) * transform.scaleX; };
    const auto y = [&](float v) { return (v + transform.originY) * transform.scaleY; };
    const float left = x(static_cast<float>(paint.bounds.mLeft));
    const float right = x(static_cast<float>(paint.bounds.mRight));
    const float bottom = y(static_cast<float>(paint.bounds.mBottom));
    const float top = y(static_cast<float>(paint.bounds.mTop));
    // The projected bar may extend past the framebuffer. Keep its geometry and
    // require the effective scissor to fit within its opaque pixel coverage.
    if (!(left >= -.5f && right > left && right <= 32768.f &&
          bottom >= -.5f && top > bottom && top <= 32768.f)) return {};
    const auto edge = [](float v) { return static_cast<std::int32_t>(std::ceil(v - .5f)); };
    const auto height = static_cast<std::int32_t>(key.height);
    if (clip.left < edge(left) || clip.right > edge(right) || clip.top < height - edge(top) ||
        clip.bottom > height - edge(bottom)) return {};

    try
    {
        MenuPacket packet{key, clip, std::move(pages), {}, {}};
        using AtlasPointer = decltype(paint.glyphs.batches.front().atlas);
        std::array<AtlasPointer, kMaxAtlasPages> atlas{};
        std::size_t batchIndex = 0u, glyphIndex = 0u, pageCount = 0u;
        for (const auto& run : paint.runs)
        {
            if (!run.batchCount)
            {
                const auto& r = run.rect;
                if (r.mLeft < paint.bounds.mLeft || r.mRight > paint.bounds.mRight || r.mBottom < paint.bounds.mBottom ||
                    r.mTop > paint.bounds.mTop || r.mLeft >= r.mRight || r.mBottom >= r.mTop ||
                    packet.vertices.size() > kMaxFullOverlayVertices - 6u || packet.runs.size() == kMaxFullOverlayRuns ||
                    std::any_of(std::begin(run.color.mV), std::end(run.color.mV), [](float c) { return !std::isfinite(c); })) return {};
                appendFullBackdrop(packet.vertices, packet.runs, x(static_cast<float>(r.mLeft)), y(static_cast<float>(r.mTop)),
                    x(static_cast<float>(r.mRight)), y(static_cast<float>(r.mBottom)),
                    {run.color.mV[0], run.color.mV[1], run.color.mV[2], run.color.mV[3]});
                continue;
            }
            if (run.firstBatch != batchIndex || run.batchCount > paint.glyphs.batches.size() - batchIndex) return {};
            const auto batchEnd = batchIndex + run.batchCount;
            for (; batchIndex < batchEnd; ++batchIndex)
            {
                const auto& batch = paint.glyphs.batches[batchIndex];
                if (!batch.atlas || batch.firstVertex != glyphIndex || !batch.vertexCount ||
                    batch.vertexCount > paint.glyphs.vertices.size() - glyphIndex ||
                    batch.vertexCount > kMaxFullOverlayVertices - packet.vertices.size() ||
                    packet.runs.size() == kMaxFullOverlayRuns) return {};
                const auto end = atlas.begin() + pageCount;
                const auto found = std::find(atlas.begin(), end, batch.atlas);
                const auto page = static_cast<std::uint32_t>(found - atlas.begin());
                if (found == end)
                {
                    if (pageCount == atlas.size()) return {};
                    atlas[pageCount++] = batch.atlas;
                }
                packet.runs.push_back({static_cast<std::uint32_t>(packet.vertices.size()),
                    static_cast<std::uint32_t>(batch.vertexCount), page});
                const auto glyphEnd = glyphIndex + batch.vertexCount;
                for (; glyphIndex < glyphEnd; ++glyphIndex)
                {
                    const auto& glyph = paint.glyphs.vertices[glyphIndex];
                    const auto gx = glyph.position.mV[0], gy = glyph.position.mV[1];
                    if (!(gx >= left && gx <= right && gy >= bottom && gy <= top)) return {};
                    packet.vertices.push_back({{gx, gy}, {glyph.uv.mV[0], glyph.uv.mV[1]},
                        {glyph.color.mV[0], glyph.color.mV[1], glyph.color.mV[2], glyph.color.mV[3]}});
                }
            }
        }
        if (pageCount != packet.pages->size() || batchIndex != paint.glyphs.batches.size() ||
            glyphIndex != paint.glyphs.vertices.size() || !validFullOverlay(*packet.pages, packet.vertices, packet.runs)) return {};
        for (std::size_t page = 0u; page < packet.pages->size(); ++page)
            if ((*packet.pages)[page].resource != page + 1u || (*packet.pages)[page].revision != (*packet.pages)[0].revision) return {};
        return packet;
    }
    catch (const std::bad_alloc&)
    {
        return {};
    }
}

}
