// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_once_status.h"
#include <cstdio>
#include <initializer_list>
#include <limits>

namespace { unsigned checks = 0, failures = 0; void check(bool value) { ++checks; if (!value) ++failures; } }
int main()
{
    using namespace firedodo_native;
    const RetainedOnceKey key{7, 81, 3, NativeOnceKind::Simple};
    const auto invalid = (std::numeric_limits<std::uint64_t>::max)();
    check(key.valid());
    for (unsigned field = 0; field < 3; ++field)
        for (auto bad : {std::uint64_t(0), invalid})
        {
            auto k = key; if (field == 0) k.requestId = bad; if (field == 1) k.ownerId = bad; if (field == 2) k.deviceEpoch = bad;
            NativeOnceClock clock; check(!k.valid()); check(clock.arm(k, 10, 20, 130) == NativeOnceCheck::InvalidRequest);
        }
    auto badKind = key; badKind.kind = static_cast<NativeOnceKind>(8); check(!badKind.valid());
    NativeOnceClock clock;
    check(clock.inspect(key, 3, 10) == NativeOnceCheck::Inactive);
    check(clock.arm(key, 10, 20, 131) == NativeOnceCheck::InvalidRequest);
    check(clock.arm(key, 10, 10, 10) == NativeOnceCheck::InvalidRequest);
    check(clock.arm(key, 10, 9, 130) == NativeOnceCheck::InvalidRequest);
    check(clock.arm(key, 10, 130, 130) == NativeOnceCheck::InvalidRequest);
    check(clock.arm(key, invalid - 20, invalid - 10, invalid) == NativeOnceCheck::InvalidRequest);
    check(clock.arm(key, 10, 20, 130) == NativeOnceCheck::Ready);
    for (unsigned field = 0; field < 4; ++field)
    {
        auto k = key; if (field == 0) ++k.requestId; if (field == 1) ++k.ownerId; if (field == 2) ++k.deviceEpoch;
        if (field == 3) k.kind = NativeOnceKind::Grass;
        check(clock.advance(k, 4, 129) == NativeOnceCheck::WrongRequest);
        check(clock.key() == key && clock.lastFrame() == 20 && clock.deadline() == 130);
    }
    check(clock.arm(key, 20, 20, 140) == NativeOnceCheck::InvalidRequest);
    check(clock.deadline() == 130 && clock.start() == 10);
    check(clock.advance(key, 4, 21) == NativeOnceCheck::StaleEpoch);
    check(clock.advance(key, 0, 21) == NativeOnceCheck::StaleEpoch);
    check(clock.advance(key, invalid, 21) == NativeOnceCheck::StaleEpoch);
    check(clock.lastFrame() == 20);
    check(clock.advance(key, 3, 19) == NativeOnceCheck::ReversedFrame);
    check(clock.advance(key, 3, invalid) == NativeOnceCheck::ReversedFrame);
    check(clock.advance(key, 3, 20) == NativeOnceCheck::Ready);
    for (std::uint64_t frame = 21; frame < 130; ++frame)
    { check(clock.advance(key, 3, frame) == NativeOnceCheck::Ready); check(clock.deadline() == 130); }
    check(clock.advance(key, 3, 130) == NativeOnceCheck::Expired);
    check(clock.advance(key, 3, 131) == NativeOnceCheck::Expired);
    check(clock.lastFrame() == 129 && clock.deadline() == 130);
    std::printf("once status: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
