// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace firedodo_native
{
// Owned scalar source admission only. Actual viewer roots, physical draw
// ownership and the real mask shader establish these inputs; this tape never
// infers a family, cutoff or missing face from rendered pixels.
class ImpostorWorldMaskSourceTape
{
public:
    bool configure(std::size_t roots,const std::array<std::size_t,2>& faces) noexcept
    {
        if(m_attempted || m_failed) return reject("world-mask-source-duplicate-configure");
        m_attempted=true;
        if(!roots || roots>m_rootFaces.size()) return reject("world-mask-source-invalid-root-count");
        for(std::size_t at=0;at<faces.size();++at)
            if(at<roots?(!faces[at] || faces[at]>8):faces[at]!=0)
                return reject("world-mask-source-invalid-root-face-census");
        m_rootCount=roots;m_rootFaces=faces;
        for(std::size_t at=0;at<roots;++at)m_rootAlphaMask[at]=true;
        return true;
    }

    // Explicit caller-scoped ownership for two homogeneous root families,
    // exactly one SIMPLE and one MASK. Viewer eligibility remains separate;
    // existing configure() remains the original all-mask contract.
    bool configureMixed(const std::array<std::size_t,2>& faces,const std::array<bool,2>& alphaMask) noexcept
    {
        if(!configure(2,faces)) return false;
        if(alphaMask[0]==alphaMask[1]) return reject("world-mixed-source-requires-both-families");
        m_mixed=true;m_rootAlphaMask=alphaMask;
        return true;
    }

    bool record(std::size_t root,std::uint32_t faceMask,float cutoff,bool alphaMask=true) noexcept
    {
        if(m_failed) return false;
        if(!m_attempted || !m_rootCount) return reject("world-mask-source-not-configured");
        if(!m_mixed && !alphaMask) return reject("world-mask-source-family-changed");
        if(root>=m_rootCount) return reject("world-mask-source-unowned-root");
        if(alphaMask!=m_rootAlphaMask[root]) return reject("world-mixed-source-root-family-changed");
        if(!std::isfinite(cutoff) || cutoff<0.f || cutoff>1.f)
            return reject("world-mask-source-invalid-cutoff");
        if(!alphaMask && (cutoff!=0.f || std::signbit(cutoff))) return reject("world-mixed-source-simple-cutoff-not-positive-zero");
        if(m_mixed && !alphaMask && m_maskDrawCount) return reject("world-mixed-source-simple-after-mask");
        const auto expected=(1u<<static_cast<unsigned>(m_rootFaces[root]))-1u;
        if(!faceMask || (faceMask&~expected)) return reject("world-mask-source-unowned-face-mask");
        if(m_seenFaces[root]&faceMask) return reject("world-mask-source-duplicate-face");
        if(m_drawCount>=m_drawCutoffs.size()) return reject("world-mask-source-draw-bound-exceeded");
        if(alphaMask) {m_drawAlphaMaskBits|=1u<<static_cast<unsigned>(m_drawCount);++m_maskDrawCount;}
        m_drawCutoffs[m_drawCount++]=cutoff;++m_rootDraws[root];
        m_seenFaces[root]|=faceMask;
        for(std::size_t face=0;face<m_rootFaces[root];++face)
            if(faceMask&(1u<<static_cast<unsigned>(face))) m_faceCutoffs[root][face]=cutoff;
        return true;
    }

    bool complete() const noexcept
    {
        if(m_failed || !m_attempted || !m_rootCount || !m_drawCount || m_drawCount>m_drawCutoffs.size()) return false;
        for(std::size_t at=0;at<m_rootFaces.size();++at) {
            const auto expected=at<m_rootCount?(1u<<static_cast<unsigned>(m_rootFaces[at]))-1u:0u;
            if(m_seenFaces[at]!=expected || (at<m_rootCount?!m_rootDraws[at]:m_rootDraws[at]!=0)) return false;
        }
        if(m_mixed && (!m_maskDrawCount || m_maskDrawCount>=m_drawCount ||
            m_drawAlphaMaskBits!=(((1u<<static_cast<unsigned>(m_drawCount))-1u)^(
                (1u<<static_cast<unsigned>(m_drawCount-m_maskDrawCount))-1u)))) return false;
        return true;
    }

    std::size_t drawCount() const noexcept { return m_drawCount; }
    const std::array<std::size_t,2>& rootDraws() const noexcept { return m_rootDraws; }
    const std::array<float,8>& drawCutoffs() const noexcept { return m_drawCutoffs; }
    std::uint32_t drawAlphaMaskBits() const noexcept { return m_drawAlphaMaskBits; }
    std::size_t maskDrawCount() const noexcept { return m_maskDrawCount; }
    const char* diagnostic() const noexcept { return m_diagnostic; }

    bool matchesDrawCutoffs(const std::array<float,8>& cutoffs,std::size_t count) const noexcept
    {
        return complete() && count==m_drawCount &&
            std::memcmp(cutoffs.data(),m_drawCutoffs.data(),sizeof(float)*m_drawCutoffs.size())==0;
    }

    bool sameFaceOwnership(const ImpostorWorldMaskSourceTape& other) const noexcept
    {
        if(!complete() || !other.complete() || m_rootCount!=other.m_rootCount || m_mixed!=other.m_mixed ||
            m_rootAlphaMask!=other.m_rootAlphaMask ||
            m_rootFaces!=other.m_rootFaces || m_rootDraws!=other.m_rootDraws || m_seenFaces!=other.m_seenFaces) return false;
        for(std::size_t at=0;at<m_faceCutoffs.size();++at)
            if(std::memcmp(m_faceCutoffs[at].data(),other.m_faceCutoffs[at].data(),
                sizeof(float)*m_faceCutoffs[at].size())!=0) return false;
        return true;
    }

private:
    bool reject(const char* diagnostic) noexcept
    {
        if(!m_failed) m_diagnostic=diagnostic;
        m_failed=true;return false;
    }
    bool m_attempted=false,m_failed=false,m_mixed=false;
    std::size_t m_rootCount=0,m_drawCount=0,m_maskDrawCount=0;
    std::uint32_t m_drawAlphaMaskBits=0;
    std::array<bool,2> m_rootAlphaMask{};
    std::array<std::size_t,2> m_rootFaces{},m_rootDraws{};
    std::array<std::uint32_t,2> m_seenFaces{};
    std::array<float,8> m_drawCutoffs{};
    std::array<std::array<float,8>,2> m_faceCutoffs{};
    const char* m_diagnostic="";
};
}
