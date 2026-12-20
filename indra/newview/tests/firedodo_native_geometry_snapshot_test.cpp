// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_geometry_snapshot.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

namespace
{
bool failNextAllocation = false;
std::size_t allocations = 0;
unsigned checks = 0, failures = 0;
void require(bool value, const char* message)
{
    ++checks;
    if (!value) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message); }
}
}
void* operator new(std::size_t size)
{
    if (failNextAllocation) { failNextAllocation = false; throw std::bad_alloc(); }
    if (void* data = std::malloc(size ? size : 1)) { ++allocations; return data; }
    throw std::bad_alloc();
}
void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

using namespace firedodo_native;
static_assert(std::is_same<decltype(std::declval<const GeometrySnapshot&>().vertexData()),
    const std::uint8_t*>::value, "vertices cannot be modified through a snapshot");
static_assert(std::is_same<decltype(std::declval<const GeometrySnapshot&>().indexData()),
    const std::uint32_t*>::value, "indices cannot be modified through a snapshot");

int main()
{
    struct Vertex { float position[3], color[4]; };
    static_assert(sizeof(Vertex) == 28, "headless geometry pilot layout");
    std::array<Vertex, 3> vertices{{{{-1, -1, 0}, {1, 0, 0, 1}},
        {{0, 1, 0}, {0, 1, 0, 1}}, {{1, -1, 0}, {0, 0, 1, 1}}}};
    std::array<std::uint32_t, 3> indices{{0, 1, 2}};
    const auto originalVertices = vertices;
    const auto originalIndices = indices;
    GeometrySnapshotSource source{101, 1, reinterpret_cast<const std::uint8_t*>(vertices.data()),
        sizeof(vertices), sizeof(Vertex), indices.data(), indices.size()};
    GeometrySnapshot snapshot;
    require(!snapshot.ready() && snapshot.validate() == GeometrySnapshotCheck::Missing, "empty snapshot is not ready");
    require(!snapshot.vertexData() && !snapshot.indexData() && snapshot.totalBytes() == 0 &&
        !snapshot.resource() && !snapshot.revision() && !snapshot.vertexCount() && !snapshot.indexCount(),
        "empty snapshot never exposes payload or identity");
    require(GeometrySnapshot::capture(source, snapshot) == GeometrySnapshotCheck::Ready, "capture owned valid vertex/index pair");
    require(snapshot.ready() && snapshot.validate() == GeometrySnapshotCheck::Ready, "captured immutable payload validates");
    require(snapshot.resource() == 101 && snapshot.revision() == 1 && snapshot.vertexCount() == 3 &&
        snapshot.indexCount() == 3 && snapshot.vertexStride() == sizeof(Vertex), "exact identity and count metadata");
    require(snapshot.vertexBytes() == sizeof(vertices) && snapshot.indexBytes() == sizeof(indices) &&
        snapshot.totalBytes() == sizeof(vertices) + sizeof(indices), "packet budget counts both byte ranges");
    require(snapshot.vertexData() != source.vertices && snapshot.indexData() != source.indices, "source pointers are never borrowed after capture");
    vertices[0].position[0] = 99; indices[0] = 2;
    require(std::memcmp(snapshot.vertexData(), originalVertices.data(), sizeof(originalVertices)) == 0 &&
        std::memcmp(snapshot.indexData(), originalIndices.data(), sizeof(originalIndices)) == 0,
        "source mutation cannot alter captured vertex or index bytes");
    const GeometrySnapshot old = snapshot;
    source.revision = 2;
    require(GeometrySnapshot::capture(source, snapshot) == GeometrySnapshotCheck::Ready, "publish new independent CPU revision");
    require(snapshot.revision() == 2 && old.revision() == 1 && old.vertexData() != snapshot.vertexData() &&
        std::memcmp(old.vertexData(), originalVertices.data(), sizeof(originalVertices)) == 0,
        "N survives independent N+1 capture");
    GeometrySnapshot shared = old;
    require(shared.vertexData() == old.vertexData() && shared.indexData() == old.indexData(), "snapshot copies share only immutable storage");
    shared = {};
    require(old.ready() && old.indexData()[2] == 2, "dropping one CPU owner cannot invalidate another");

    const auto retained = snapshot.vertexData();
    const auto reject = [&](GeometrySnapshotSource bad, GeometrySnapshotCheck expected, const char* label,
        const GeometrySnapshotLimits& limits = GeometrySnapshotLimits{}) {
        require(GeometrySnapshot::capture(bad, snapshot, limits) == expected, label);
        require(snapshot.revision() == 2 && snapshot.vertexData() == retained && snapshot.validate() == GeometrySnapshotCheck::Ready,
            "failed capture leaves prior revision and ownership unchanged");
    };
    const auto noReadReject = [&](GeometrySnapshotSource bad, GeometrySnapshotCheck expected, const char* label,
        const GeometrySnapshotLimits& limits = GeometrySnapshotLimits{}) {
        const auto before = allocations;
        reject(bad, expected, label, limits);
        require(allocations == before, "invalid sizes and budgets are rejected before allocation/read");
    };
    auto bad = source; bad.resource = 0;
    noReadReject(bad, GeometrySnapshotCheck::InvalidIdentity, "zero resource rejected");
    bad = source; bad.resource = (std::numeric_limits<std::uint64_t>::max)();
    noReadReject(bad, GeometrySnapshotCheck::InvalidIdentity, "reserved resource rejected");
    bad = source; bad.revision = 0;
    noReadReject(bad, GeometrySnapshotCheck::InvalidIdentity, "zero revision rejected");
    bad = source; bad.revision = (std::numeric_limits<std::uint64_t>::max)();
    noReadReject(bad, GeometrySnapshotCheck::InvalidIdentity, "reserved revision rejected");
    for (const std::uint32_t stride : {0u, 1u, 3u, 5u, 260u})
    {
        bad = source; bad.vertexStride = stride;
        noReadReject(bad, GeometrySnapshotCheck::InvalidStride, "unsupported stride rejected");
    }
    bad = source; --bad.vertexBytes;
    noReadReject(bad, GeometrySnapshotCheck::InvalidVertexBytes, "partial vertex rejected");
    bad = source; bad.vertices = nullptr;
    noReadReject(bad, GeometrySnapshotCheck::Missing, "missing vertex range rejected");
    bad = source; bad.indices = nullptr;
    noReadReject(bad, GeometrySnapshotCheck::Missing, "missing index range rejected");
    bad = source; bad.vertexBytes = 0;
    noReadReject(bad, GeometrySnapshotCheck::Missing, "empty vertex range rejected");
    bad = source; bad.indexCount = 0;
    noReadReject(bad, GeometrySnapshotCheck::Missing, "empty index range rejected");
    bad = source; bad.indexCount = (std::numeric_limits<std::uint64_t>::max)();
    noReadReject(bad, GeometrySnapshotCheck::Overflow, "index byte multiplication overflow rejected");
    bad = source; bad.vertexBytes = (std::numeric_limits<std::uint64_t>::max)() - 3;
    noReadReject(bad, GeometrySnapshotCheck::Overflow, "combined vertex/index byte overflow rejected");
    bad = source; bad.vertexStride = 4;
    bad.vertexBytes = (std::uint64_t((std::numeric_limits<std::uint32_t>::max)()) + 1) * 4;
    noReadReject(bad, GeometrySnapshotCheck::Overflow, "vertex count cannot truncate to 32 bits");
    bad = source; bad.indexCount = std::uint64_t((std::numeric_limits<std::uint32_t>::max)()) + 1;
    noReadReject(bad, GeometrySnapshotCheck::InvalidIndexCount, "index count cannot truncate to 32 bits");
    indices[0] = 3;
    reject(source, GeometrySnapshotCheck::IndexOutOfRange, "first index past vertex count rejected");
    indices[0] = 0; indices[2] = (std::numeric_limits<std::uint32_t>::max)();
    reject(source, GeometrySnapshotCheck::IndexOutOfRange, "last R32 index cannot escape vertex range");
    indices = originalIndices;

    GeometrySnapshotLimits limits;
    limits.maxVertexBytes = sizeof(vertices) - 1;
    noReadReject(source, GeometrySnapshotCheck::Limit, "vertex byte cap enforced", limits);
    limits = {}; limits.maxIndexBytes = sizeof(indices) - 1;
    noReadReject(source, GeometrySnapshotCheck::Limit, "index byte cap enforced", limits);
    limits = {}; limits.maxPacketBytes = sizeof(vertices) + sizeof(indices) - 1;
    noReadReject(source, GeometrySnapshotCheck::Limit, "combined packet cap enforced", limits);
    limits = {}; limits.maxVertexStride = 24;
    noReadReject(source, GeometrySnapshotCheck::Limit, "caller stride cap enforced", limits);
    limits = {}; limits.maxPacketBytes = sizeof(vertices) + sizeof(indices);
    GeometrySnapshot exact;
    require(GeometrySnapshot::capture(source, exact, limits) == GeometrySnapshotCheck::Ready, "exact combined packet limit accepted");
    --limits.maxPacketBytes;
    require(exact.validate(limits) == GeometrySnapshotCheck::Limit && exact.ready(), "new admission limit does not mutate immutable prior payload");
    limits = {}; limits.maxPacketBytes = 0;
    noReadReject(source, GeometrySnapshotCheck::InvalidLimits, "zero packet limit rejected", limits);
    limits = {}; limits.maxVertexBytes = GeometrySnapshotLimits::hardMaxPacketBytes + 1;
    noReadReject(source, GeometrySnapshotCheck::InvalidLimits, "hard CPU allocation cap cannot be enlarged", limits);
    limits = {}; limits.maxVertexStride = 3;
    noReadReject(source, GeometrySnapshotCheck::InvalidLimits, "malformed stride limit rejected", limits);

    const auto beforeFailure = snapshot.vertexData();
    failNextAllocation = true;
    require(GeometrySnapshot::capture(source, snapshot) == GeometrySnapshotCheck::AllocationFailure,
        "allocation failure is explicit without termination");
    require(!failNextAllocation && snapshot.vertexData() == beforeFailure && snapshot.revision() == 2,
        "allocation failure preserves old revision with no partial output");

    std::array<std::uint8_t, 512> wide{};
    const std::array<std::uint32_t, 1> one{{1}};
    GeometrySnapshotSource wideSource{202, 1, wide.data(), wide.size(), 256, one.data(), one.size()};
    GeometrySnapshot wideSnapshot;
    require(GeometrySnapshot::capture(wideSource, wideSnapshot) == GeometrySnapshotCheck::Ready &&
        wideSnapshot.vertexCount() == 2 && wideSnapshot.vertexStride() == 256,
        "maximum stride accepted without claiming topology or attributes");
    GeometrySnapshot ownedAfterScope;
    {
        std::vector<std::uint8_t> temporaryVertices(12, 37);
        const std::array<std::uint32_t, 1> temporaryIndex{{0}};
        GeometrySnapshotSource temporary{303, 1, temporaryVertices.data(), temporaryVertices.size(),
            12, temporaryIndex.data(), temporaryIndex.size()};
        require(GeometrySnapshot::capture(temporary, ownedAfterScope) == GeometrySnapshotCheck::Ready,
            "capture short lived producer ranges");
    }
    require(ownedAfterScope.validate() == GeometrySnapshotCheck::Ready && ownedAfterScope.vertexData()[11] == 37 &&
        ownedAfterScope.indexData()[0] == 0, "all source allocations may die before consumer");
    const auto* aliasVertices = ownedAfterScope.vertexData();
    GeometrySnapshotSource alias{303, 2, aliasVertices, ownedAfterScope.vertexBytes(),
        ownedAfterScope.vertexStride(), ownedAfterScope.indexData(), ownedAfterScope.indexCount()};
    require(GeometrySnapshot::capture(alias, ownedAfterScope) == GeometrySnapshotCheck::Ready &&
        ownedAfterScope.revision() == 2 && ownedAfterScope.vertexData()[11] == 37,
        "self replacement copies before prior storage can retire");
    require(std::strcmp(geometrySnapshotCheckName(GeometrySnapshotCheck::Overflow), "Overflow") == 0,
        "typed failure diagnostics remain explicit");
    std::printf("Geometry snapshot CPU: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
