// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>
#include <cstdint>

namespace firedodo_hud_eep_uniforms
{
    struct Proof
    {
        bool forceLegacy = false;
        std::uint32_t ordinaryBinds = 0;
        std::uint32_t bypassedBinds = 0;
        std::uint32_t compatibilityBinds = 0;
        std::uint32_t listApplications = 0;
        std::size_t entriesApplied = 0;
    };

    inline thread_local Proof* proof = nullptr;
    inline thread_local Proof* classicProof = nullptr;
    inline thread_local bool ordinary = false;
    inline thread_local Proof* fullbrightOpaqueProof = nullptr;
    inline thread_local Proof* fullbrightShinyProof = nullptr;
    inline thread_local bool ordinaryFullbrightOpaque = false;

    class FullbrightOpaqueScope
    {
    public:
        explicit FullbrightOpaqueScope(bool selected) noexcept
            : mPrevious(ordinaryFullbrightOpaque) { ordinaryFullbrightOpaque = selected; }
        ~FullbrightOpaqueScope() { ordinaryFullbrightOpaque = mPrevious; }
        FullbrightOpaqueScope(const FullbrightOpaqueScope&) = delete;
        FullbrightOpaqueScope& operator=(const FullbrightOpaqueScope&) = delete;

    private:
        bool mPrevious;
    };

    inline thread_local Proof* fullbrightMaskedProof = nullptr;
    inline thread_local bool ordinaryFullbrightMasked = false;

    class FullbrightMaskedScope
    {
    public:
        explicit FullbrightMaskedScope(bool selected) noexcept
            : mPrevious(ordinaryFullbrightMasked) { ordinaryFullbrightMasked = selected; }
        ~FullbrightMaskedScope() { ordinaryFullbrightMasked = mPrevious; }
        FullbrightMaskedScope(const FullbrightMaskedScope&) = delete;
        FullbrightMaskedScope& operator=(const FullbrightMaskedScope&) = delete;

    private:
        bool mPrevious;
    };

    class Scope
    {
    public:
        explicit Scope(bool selected) noexcept : mPrevious(ordinary) { ordinary = selected; }
        ~Scope() { ordinary = mPrevious; }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        bool mPrevious;
    };
}
