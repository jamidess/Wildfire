// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
// Scalar association between actual physical source draws and the immutable
// source materials. Root indices refer to a separately certified canonical
// root set; face bits are exact TE ownership, never image or sampler names.
// Main draws can execute in another order and still resolve only their own
// source ordinal. The existing physical main census owns repeated draw checks.
class ImpostorAttachmentMaterialMap
{
public:
    static constexpr std::size_t maxDraws=8;
    struct Record
    {
        std::size_t root=0;
        std::uint32_t faceMask=0;
        bool alphaMask=false;
        std::size_t sourceOrdinal=0;
        std::uint64_t materialId=0;
    };

    bool configure(std::size_t roots,const std::array<std::size_t,2>& faces,
        const std::array<bool,2>& families) noexcept
    {
        if(m_attempted || m_failed) return reject("attachment-material-map-duplicate-configure");
        m_attempted=true;
        if(!roots || roots>m_faces.size()) return reject("attachment-material-map-root-count");
        for(std::size_t at=0;at<faces.size();++at)
            if(at<roots?(!faces[at] || faces[at]>8):(faces[at]!=0 || families[at]))
                return reject("attachment-material-map-root-face-census");
        m_roots=roots; m_faces=faces; m_families=families;
        return true;
    }

    bool record(std::size_t root,std::uint32_t faceMask,bool alphaMask,
        std::size_t sourceOrdinal,std::uint64_t materialId) noexcept
    {
        if(m_failed) return false;
        if(!m_attempted || !m_roots) return reject("attachment-material-map-not-configured");
        if(m_bound) return reject("attachment-material-map-record-after-bind");
        if(m_count>=maxDraws || sourceOrdinal!=m_count)
            return reject("attachment-material-map-source-order-or-count");
        if(root>=m_roots || alphaMask!=m_families[root])
            return reject("attachment-material-map-root-or-family");
        const auto expected=(std::uint32_t(1)<<static_cast<unsigned>(m_faces[root]))-1u;
        if(!faceMask || (faceMask&~expected) || (m_seen[root]&faceMask))
            return reject("attachment-material-map-unowned-or-repeated-face");
        if(!materialId || (m_count && materialId<=m_records[m_count-1].materialId))
            return reject("attachment-material-map-physical-material-id");
        if(!alphaMask && m_maskBits) return reject("attachment-material-map-simple-after-mask");
        m_records[m_count]={root,faceMask,alphaMask,sourceOrdinal,materialId};
        if(alphaMask) m_maskBits|=std::uint32_t(1)<<static_cast<unsigned>(m_count);
        m_seen[root]|=faceMask; ++m_count;
        return true;
    }

    bool complete() const noexcept
    {
        if(m_failed || !m_attempted || !m_roots || !m_count || m_count>maxDraws) return false;
        for(std::size_t root=0;root<m_faces.size();++root) {
            const auto expected=root<m_roots?(std::uint32_t(1)<<static_cast<unsigned>(m_faces[root]))-1u:0u;
            if(m_seen[root]!=expected) return false;
        }
        return true;
    }

    // Bind only after the actual collector's complete packet is available.
    // A later retired lease must reproduce every exact per-draw material ID
    // and family at the same ordinal, including neutral unused array slots.
    bool bindSourceMaterials(const std::array<std::uint64_t,maxDraws>& ids,
        std::size_t count,std::uint32_t alphaMaskBits) noexcept
    {
        if(m_failed) return false;
        if(m_bound) return reject("attachment-material-map-duplicate-bind");
        if(!matchesMaterials(ids,count,alphaMaskBits))
            return reject("attachment-material-map-source-material-binding");
        m_bound=true; return true;
    }

    bool matchesSourceMaterials(const std::array<std::uint64_t,maxDraws>& ids,
        std::size_t count,std::uint32_t alphaMaskBits) const noexcept
    {
        return m_bound && matchesMaterials(ids,count,alphaMaskBits);
    }

    bool resolve(std::size_t root,std::uint32_t faceMask,bool alphaMask,Record& output) const noexcept
    {
        output={};
        if(!m_bound || !complete() || root>=m_roots || !faceMask || alphaMask!=m_families[root]) return false;
        const Record* selected=nullptr;
        for(std::size_t at=0;at<m_count;++at) {
            const auto& candidate=m_records[at];
            if(candidate.root==root && candidate.faceMask==faceMask && candidate.alphaMask==alphaMask) {
                if(selected) return false;
                selected=&candidate;
            }
        }
        if(!selected) return false;
        output=*selected; return true;
    }

    std::size_t drawCount() const noexcept { return m_count; }
    const std::array<Record,maxDraws>& records() const noexcept { return m_records; }
    bool bound() const noexcept { return m_bound && complete(); }
    const char* diagnostic() const noexcept { return m_diagnostic; }

private:
    bool matchesMaterials(const std::array<std::uint64_t,maxDraws>& ids,
        std::size_t count,std::uint32_t alphaMaskBits) const noexcept
    {
        if(!complete() || count!=m_count || alphaMaskBits!=m_maskBits) return false;
        for(std::size_t at=0;at<ids.size();++at)
            if(ids[at]!=(at<m_count?m_records[at].materialId:0u)) return false;
        return true;
    }
    bool reject(const char* diagnostic) noexcept
    {
        if(!m_failed) m_diagnostic=diagnostic;
        m_failed=true; return false;
    }
    bool m_attempted=false,m_failed=false,m_bound=false;
    std::size_t m_roots=0,m_count=0;
    std::array<std::size_t,2> m_faces{};
    std::array<bool,2> m_families{};
    std::array<std::uint32_t,2> m_seen{};
    std::array<Record,maxDraws> m_records{};
    std::uint32_t m_maskBits=0;
    const char* m_diagnostic="";
};
}
