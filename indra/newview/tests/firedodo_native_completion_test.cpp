// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone CPU contract regression. No viewer, graphics API or GPU fixture.
#include "../firedodo_native_completion.h"

#include <cstdio>

namespace
{
using namespace firedodo_native;
unsigned checks = 0;
unsigned failures = 0;

void check(bool condition, const char* message)
{
    ++checks;
    if (!condition)
    {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

const TimelineKey copy{7, 101, QueueKind::Copy};
const TimelineKey direct{7, 202, QueueKind::Direct};
const TimelineKey compute{7, 303, QueueKind::Compute};

void registerThree(CompletionProgress& progress)
{
    check(progress.registerTimeline(copy) == CompletionCheck::Ready, "register COPY");
    check(progress.registerTimeline(direct) == CompletionCheck::Ready, "register DIRECT");
    check(progress.registerTimeline(compute) == CompletionCheck::Ready, "register COMPUTE");
}

void independentTimelines(bool copyFirst)
{
    CompletionProgress progress(7);
    registerThree(progress);
    check(progress.recordSubmission({copy, 2}) == CompletionCheck::Ready, "submit COPY 2");
    check(progress.recordSubmission({direct, 900}) == CompletionCheck::Ready, "submit DIRECT 900");
    CompletionSet uses;
    check(uses.add({copy, 2}) == CompletionCheck::Ready, "require COPY 2");
    check(uses.add({direct, 900}) == CompletionCheck::Ready, "require DIRECT 900");
    check(progress.status(uses) == CompletionStatus::Pending, "both timelines initially pending");
    const auto first = copyFirst ? copy : direct;
    const auto second = copyFirst ? direct : copy;
    const std::uint64_t firstValue = copyFirst ? 2 : 900;
    const std::uint64_t secondValue = copyFirst ? 900 : 2;
    check(progress.observe(first, firstValue) == CompletionCheck::Ready, "observe first timeline");
    check(!progress.isComplete(uses), "first completion cannot retire independent second timeline");
    check(progress.observe(second, secondValue) == CompletionCheck::Ready, "observe second timeline");
    check(progress.isComplete(uses), "all independent requirements now complete");
}

void publicationAndRetirement()
{
    CompletionProgress progress(7);
    registerThree(progress);
    check(progress.recordSubmission({copy, 12}) == CompletionCheck::Ready, "copy submitted");
    check(progress.recordSubmission({compute, 3}) == CompletionCheck::Ready, "postprocess submitted");
    check(progress.recordSubmission({direct, 40}) == CompletionCheck::Ready, "old revision consumer submitted");
    CompletionSet upload;
    check(upload.add({copy, 12}) == CompletionCheck::Ready, "staging requires only final staging reader");
    CompletionSet publication = upload;
    check(publication.add({compute, 3}) == CompletionCheck::Ready, "publication also requires postprocess");
    CompletionSet destination = publication;
    check(destination.add({direct, 40}) == CompletionCheck::Ready, "destination also requires old consumer");
    check(progress.observe(copy, 12) == CompletionCheck::Ready, "copy completed");
    check(progress.isComplete(upload), "staging may retire after its last reader");
    check(!progress.isComplete(publication), "copy alone cannot publish pending postprocess");
    check(!progress.isComplete(destination), "copy alone cannot retire destination");
    check(progress.observe(compute, 3) == CompletionCheck::Ready, "postprocess completed");
    check(progress.isComplete(publication), "new revision may be published after all producers");
    check(!progress.isComplete(destination), "old revision consumer remains a separate hold");
    check(progress.observe(direct, 40) == CompletionCheck::Ready, "old revision consumer completed");
    check(progress.isComplete(destination), "destination retired after all consumers");
}

void rejectedEvidence()
{
    CompletionProgress progress(7);
    registerThree(progress);
    check(progress.recordSubmission({copy, 10}) == CompletionCheck::Ready, "COPY ceiling 10");
    CompletionSet required;
    check(required.add({copy, 10}) == CompletionCheck::Ready, "COPY requires 10");
    check(progress.observe(copy, 0) == CompletionCheck::Ready, "initial completion zero is allowed");
    check(progress.observe(copy, 4) == CompletionCheck::Ready, "observe monotonic partial progress");
    check(progress.observe(copy, 3) == CompletionCheck::ObservationRegression, "reversed observation rejected");
    check(progress.observe(copy, 11) == CompletionCheck::BeyondSubmitted, "unsubmitted progress rejected");
    check(progress.observe({6, 101, QueueKind::Copy}, 10) == CompletionCheck::EpochMismatch,
        "stale epoch completion rejected");
    check(progress.observe({7, 999, QueueKind::Copy}, 10) == CompletionCheck::UnknownTimeline,
        "wrong fence identity rejected");
    check(progress.observe({7, 101, QueueKind::Direct}, 10) == CompletionCheck::UnknownTimeline,
        "wrong queue kind cannot alias registered identity");
    check(!progress.isComplete(required), "invalid evidence cannot complete pending dependency");
    std::uint64_t submitted = 99, completed = 99;
    check(progress.inspect(copy, submitted, completed) == CompletionCheck::Ready &&
        submitted == 10 && completed == 4, "rejected observations preserve accepted watermarks");
    check(progress.recordSubmission({copy, 10}) == CompletionCheck::SubmissionRegression,
        "duplicate submission rejected");
    check(progress.recordSubmission({copy, 9}) == CompletionCheck::SubmissionRegression,
        "reversed submission rejected");
    check(progress.recordSubmission({copy, 0}) == CompletionCheck::InvalidArgument,
        "zero submission rejected");
    check(progress.recordSubmission({copy, completionInvalidValue}) == CompletionCheck::InvalidArgument,
        "submission overflow sentinel rejected");
    check(progress.recordSubmission({{7, 444, QueueKind::Copy}, 1}) == CompletionCheck::UnknownTimeline,
        "submission requires registered identity");
    CompletionSet stale;
    check(stale.add({{6, 101, QueueKind::Copy}, 1}) == CompletionCheck::Ready, "construct old epoch dependency");
    check(progress.status(stale) == CompletionStatus::Invalid, "old epoch dependency never completes");
    CompletionSet unknown;
    check(unknown.add({{7, 444, QueueKind::Direct}, 1}) == CompletionCheck::Ready, "construct unknown dependency");
    check(progress.status(unknown) == CompletionStatus::Invalid, "unknown dependency is invalid, not complete");
    CompletionSet beyond;
    check(beyond.add({copy, 11}) == CompletionCheck::Ready, "construct requirement beyond submitted ceiling");
    check(progress.status(beyond) == CompletionStatus::Invalid, "unsubmitted dependency cannot complete");
    check(progress.observe(copy, 10) == CompletionCheck::Ready && progress.isComplete(required),
        "valid evidence completes the dependency after rejected observations");
}

void boundedAtomicSets()
{
    CompletionSet set;
    check(set.add({copy, 5}) == CompletionCheck::Ready, "add first requirement");
    check(set.add({copy, 3}) == CompletionCheck::Ready && set.size() == 1 && set.point(0)->value == 5,
        "smaller same-timeline requirement cannot reduce watermark");
    check(set.add({copy, 8}) == CompletionCheck::Ready && set.point(0)->value == 8,
        "larger exact-timeline requirement coalesced");
    check(set.add({direct, 2}) == CompletionCheck::Ready && set.size() == 2,
        "smaller unrelated value remains a distinct requirement");
    check(set.add({{7, 101, QueueKind::Direct}, 9}) == CompletionCheck::IdentityConflict,
        "identity cannot be rebound to another queue kind");
    check(set.add({{8, 101, QueueKind::Copy}, 9}) == CompletionCheck::EpochMismatch,
        "one set cannot mix device epochs");
    check(set.add({copy, 0}) == CompletionCheck::InvalidArgument, "zero required point rejected");
    check(set.add({copy, completionInvalidValue}) == CompletionCheck::InvalidArgument,
        "invalid required point rejected");
    for (std::uint64_t i = 0; i < 6; ++i)
        check(set.add({{7, 400 + i, QueueKind::Compute}, 1}) == CompletionCheck::Ready, "fill bounded set");
    check(set.size() == CompletionSet::capacity, "set reaches exact bounded capacity");
    check(set.add({{7, 800, QueueKind::Copy}, 1}) == CompletionCheck::CapacityExceeded,
        "ninth independent timeline rejected");
    CompletionSet incoming;
    check(incoming.add({copy, 99}) == CompletionCheck::Ready, "merge would update existing point first");
    check(incoming.add({{7, 800, QueueKind::Copy}, 1}) == CompletionCheck::Ready,
        "merge would then exceed capacity");
    check(set.merge(incoming) == CompletionCheck::CapacityExceeded && set.point(0)->value == 8 &&
        set.size() == CompletionSet::capacity, "failed merge is atomic, including coalesced points");
    CompletionSet same;
    check(same.add({copy, 12}) == CompletionCheck::Ready && set.merge(same) == CompletionCheck::Ready &&
        set.point(0)->value == 12, "full set still accepts union on existing timeline");
    check(set.merge(set) == CompletionCheck::Ready && set.size() == CompletionSet::capacity,
        "self union is safe and idempotent");
    check(set.point(CompletionSet::capacity) == nullptr, "out-of-range inspection is safe");
}

void invalidKeysAndCapacity()
{
    CompletionProgress progress(7);
    check(progress.registerTimeline({}) == CompletionCheck::InvalidArgument, "zero epoch and identity rejected");
    check(progress.registerTimeline({7, 0, QueueKind::Copy}) == CompletionCheck::InvalidArgument,
        "zero identity rejected");
    check(progress.registerTimeline({completionInvalidValue, 1, QueueKind::Copy}) == CompletionCheck::InvalidArgument,
        "invalid epoch sentinel rejected");
    check(progress.registerTimeline({7, completionInvalidValue, QueueKind::Copy}) == CompletionCheck::InvalidArgument,
        "invalid identity sentinel rejected");
    check(progress.registerTimeline({7, 1, static_cast<QueueKind>(255)}) == CompletionCheck::InvalidArgument,
        "invalid queue enumeration rejected");
    check(progress.registerTimeline({8, 1, QueueKind::Copy}) == CompletionCheck::EpochMismatch,
        "future epoch rejected by immutable progress owner");
    for (std::uint64_t i = 1; i <= CompletionProgress::capacity; ++i)
        check(progress.registerTimeline({7, i, QueueKind::Copy}) == CompletionCheck::Ready,
            "fill bounded progress registry");
    check(progress.registerTimeline({7, 9, QueueKind::Copy}) == CompletionCheck::CapacityExceeded,
        "registry cannot grow beyond eight timelines");
    check(progress.registerTimeline({7, 1, QueueKind::Copy}) == CompletionCheck::Ready &&
        progress.size() == CompletionProgress::capacity, "identical registration is idempotent at capacity");
    check(progress.registerTimeline({7, 1, QueueKind::Compute}) == CompletionCheck::IdentityConflict,
        "registry identity cannot change kind");
    check(progress.recordSubmission({{7, 1, QueueKind::Copy}, completionInvalidValue - 1}) == CompletionCheck::Ready,
        "highest non-sentinel submission supported without arithmetic overflow");
    check(progress.observe({7, 1, QueueKind::Copy}, completionInvalidValue - 1) == CompletionCheck::Ready,
        "highest valid observation is distinct from device removal");
    CompletionSet top;
    check(top.add({{7, 1, QueueKind::Copy}, completionInvalidValue - 1}) == CompletionCheck::Ready &&
        progress.isComplete(top), "highest valid requirement completes exactly");
}

void terminalPoison()
{
    CompletionProgress progress(7);
    check(progress.registerTimeline(copy) == CompletionCheck::Ready, "poison case registers timeline");
    check(progress.recordSubmission({copy, 1}) == CompletionCheck::Ready, "poison case submits");
    CompletionSet set;
    check(set.add({copy, 1}) == CompletionCheck::Ready, "poison case requires point");
    check(progress.observe(copy, completionInvalidValue) == CompletionCheck::Poisoned,
        "device-removed sentinel poisons owner");
    check(progress.poisoned() && progress.status(set) == CompletionStatus::Poisoned && !progress.isComplete(set),
        "device removal cannot release resources");
    check(progress.observe(copy, 1) == CompletionCheck::Poisoned &&
        progress.recordSubmission({copy, 2}) == CompletionCheck::Poisoned &&
        progress.registerTimeline(direct) == CompletionCheck::Poisoned, "poison cannot be repaired by new evidence");
    std::uint64_t submitted = 99, completed = 99;
    check(progress.inspect(copy, submitted, completed) == CompletionCheck::Poisoned && submitted == 0 && completed == 0,
        "poisoned inspection exposes no release evidence");
    CompletionSet empty;
    check(progress.status(empty) == CompletionStatus::Poisoned, "empty requirements cannot bypass terminal poison");
    CompletionProgress invalidZero(0), invalidMax(completionInvalidValue);
    check(invalidZero.poisoned() && invalidMax.poisoned(), "invalid initial epochs fail closed");
    CompletionProgress explicitPoison(7);
    check(explicitPoison.isComplete(empty), "healthy empty set explicitly has no dependencies");
    explicitPoison.poison();
    check(!explicitPoison.isComplete(empty), "explicit uncertain submission poison is terminal too");
}
}

int main()
{
    independentTimelines(true);
    independentTimelines(false);
    publicationAndRetirement();
    rejectedEvidence();
    boundedAtomicSets();
    invalidKeysAndCapacity();
    terminalPoison();
    std::printf("%s: %u checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
