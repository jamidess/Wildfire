// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace face_textures_test
{
namespace mask     = mask_attachment_test;
namespace base     = impostor_test;
namespace common   = orientation_test;
namespace source   = impostor_simple_attachment_test;
namespace mesh     = impostor_mesh_attachment_test;
namespace two      = impostor_two_attachment_test;
namespace post     = impostor_post_test;
namespace material = material_replay;
namespace vertex   = vertex_replay;
namespace raster   = raster_replay;
namespace helpers  = impostor_raster_gpu_test;
namespace json     = boost::json;
using namespace firedodo_native;
using mask::require;
constexpr std::uintptr_t rootCookie = 908101, avatarCookie = 908001;
constexpr Id             backend = 2703;
static unsigned          checks  = 0;
static void              check(bool value, const char* label)
{
    ++checks;
    require(value, label);
}
static mask::Case authored(bool masked, unsigned mode)
{
    auto result = mask::authored(3, mode);
    result.draws.push_back(result.draws[0]);
    for (unsigned at = 0; at < 2; ++at)
    {
        auto& draw         = result.draws[at];
        draw.masked        = masked;
        draw.mesh.cookie   = rootCookie;
        draw.mesh.resource = 908111 + at;
        for (auto& v : draw.mesh.vertices)
        {
            v.position[0] = v.position[0] * .6f + (at ? .5f : -.5f);
            v.position[1] *= .8f;
            v.color = { { 255, 255, 255, static_cast<std::uint8_t>(masked ? 255 : 0) } };
        }
        // Both disconnected indexed submeshes are legal surfaces of one root.
        // Original authored UVs and normals remain independent vertex data.
        mask::image(draw, at, 3);
        draw.mesh.image.resource     = 908121 + at;
        draw.mesh.image.revision     = skyTextureContentRevision(draw.mesh.image);
        draw.cutoff                  = masked ? (at ? .75f : .375f) : 0.f;
        draw.mesh.state.minimumAlpha = draw.cutoff;
    }
    return result;
}
static ImpostorGenerationSource collect(const mask::Case& selected,bool meshRoot=true)
{
    require(selected.draws.size() == 2 && selected.draws[0].mesh.cookie == rootCookie && selected.draws[1].mesh.cookie == rootCookie &&
                selected.draws[0].masked == selected.draws[1].masked,
            "exact one homogeneous root owns two separately textured physical draws");
    ImpostorGenerationCaptureFlags flags;
    flags.approvedSimpleAttachmentCookies[0]        = rootCookie;
    flags.approvedSimpleAttachmentMeshRoots[0]      = meshRoot;
    flags.approvedSimpleAttachmentAlphaMaskRoots[0] = selected.draws[0].masked;
    flags.attachmentDraws                           = 1;
    ImpostorGenerationCapture collector;
    const ImpostorIdentity    identity{ 2701, 2702, 1, backend };
    const ImpostorCacheStamp  stamp{ 1, 1, 1 };
    const auto                camera = source::camera(801);
    require(collector.arm(801, backend) && collector.begin(identity, avatarCookie, stamp, { base::side, base::side }, flags, &camera),
            "actual source collector admits one root before physical material draws");
    ImpostorGenerationCensus census;
    census.complete   = true;
    Id         serial = 0;
    const bool masked = selected.draws[0].masked;
    const auto family = masked ? ImpostorGenerationCapturePass::DeferredAlphaMask : ImpostorGenerationCapturePass::DeferredSimple;
    require(collector.beginPass(family), "one homogeneous source family begins");
    for (const auto& draw : selected.draws)
    {
        const auto physical = draw.source();
        require(collector.simpleAttachmentDraw(avatarCookie, ++serial, rootCookie, physical, draw.mesh.pose, draw.mesh.state),
                "same root cookie owns a distinct texture and physical indexed stream per draw");
        ++census.simpleAttachmentDraws;
        census.alphaMaskAttachmentDraws += masked;
        if(meshRoot) {
            ++census.simpleAttachmentMeshDraws;
            census.simpleAttachmentMeshVertices += draw.mesh.vertices.size();
            census.simpleAttachmentMeshIndices += draw.mesh.indices.size();
        }
    }
    census.simpleAttachmentMeshRoots = meshRoot?1u:0u;
    require(collector.endPass(2), "source family census counts physical draws independently from root count");
    for (const auto pass : { ImpostorGenerationCapturePass::DeferredRigid, ImpostorGenerationCapturePass::DeferredBody })
    {
        require(collector.beginPass(pass), "original rigid/body boundaries remain complete");
        std::size_t count = 0;
        for (const auto& draw : selected.avatar)
            if (draw.pose.body == (pass == ImpostorGenerationCapturePass::DeferredBody))
            {
                const auto physical = draw.draw(908301 + serial);
                require(collector.deferredDraw(avatarCookie, ++serial, physical, draw.pose),
                        "actual collector deep-owns the original avatar source behind these material surfaces");
                ++count;
                census.opaqueBodyDraws += draw.pose.body;
                census.rigidEyeDraws += !draw.pose.body;
            }
        require(collector.endPass(count), "exact rigid/body source census");
    }
    require(collector.beginPass(ImpostorGenerationCapturePass::DeferredNoop) && collector.endPass(0), "source noop witnessed");
    for (const auto pass : { ImpostorGenerationCapturePass::Post0, ImpostorGenerationCapturePass::Post1 })
        require(collector.beginPass(pass, nullptr, true) && collector.endPass(0), "both post invocations explicitly empty");
    require(collector.finish(identity, avatarCookie, census), "one-root multi-texture census finishes atomically");
    ImpostorGenerationSource packet;
    require(collector.take(packet) && packet.valid(), "complete collector packet retains one root and all physical textures");
    require(packet.census.simpleAttachmentMeshRoots == (meshRoot?1u:0u) && packet.census.simpleAttachmentMeshDraws == (meshRoot?2u:0u) &&
                packet.census.simpleAttachmentMeshVertices == (meshRoot?12u:0u) && packet.census.simpleAttachmentMeshIndices == (meshRoot?48u:0u) &&
                packet.simpleAttachmentMeshDrawMask == (meshRoot?3u:0u) && packet.simpleAttachment.textures().size() == 2 &&
                packet.simpleAttachment.draws()[0].textureIndex != packet.simpleAttachment.draws()[1].textureIndex &&
                packet.simpleAttachmentAlphaMaskDrawMask == (masked ? 3u : 0u) &&
                static_cast<unsigned>(selectImpostorAvatarSourceRaster(packet.avatar, packet.view).mode) == selected.mode,
            "owned physical texture selection, root grouping and selected source raster mode exact");
    return packet;
}
static ImpostorBillboardFrame frame(const std::vector<ImpostorBillboardDraw>& draws)
{
    auto result    = base::frame(draws);
    result.backend = backend;
    return result;
}
static void cpu()
{
    for (bool masked : { false, true })
        for (unsigned mode : { 1u, 3u })
        {
            auto       selected = authored(masked, mode);
            auto       packet   = face_textures_test::collect(selected);
            const auto first    = packet.simpleAttachment.textures()[0].mips[0].bytes,
                       second   = packet.simpleAttachment.textures()[1].mips[0].bytes;
            selected            = {};
            check(packet.valid() && first != second && packet.simpleAttachment.textures()[0].mips[0].bytes == first &&
                      packet.simpleAttachment.textures()[1].mips[0].bytes == second,
                  "all source textures survive caller destruction as distinct owned bytes");
            check(packet.simpleAttachment.draws().size() == 2 && packet.census.simpleAttachmentMeshRoots == 1,
                  "physical draw count is not relabeled as root count");
            check(packet.simpleAttachment.vertices()[0].color[3] == (masked ? 255 : 0) &&
                      packet.simpleAttachmentStates[0].minimumAlpha == (masked ? .375f : 0.f) &&
                      packet.simpleAttachmentStates[1].minimumAlpha == (masked ? .75f : 0.f),
                  "new SIMPLE alpha0 is explicit specular semantics and MASK cutoffs stay per draw");
            ImpostorBillboardDraw draw;
            draw.identity       = packet.identity;
            draw.depthCamera    = source::camera(901);
            const auto consumer = face_textures_test::frame({ draw });
            check(consumer.backend == backend && consumer.frame == 901 && consumer.width == base::side && consumer.height == base::side &&
                      consumer.draws.size() == 1 && sameImpostorBillboardIdentity(consumer.draws[0].identity, packet.identity) &&
                      consumer.draws[0].identity.backend == consumer.backend && packet.avatar.identity().frame == 801 &&
                      packet.avatar.identity().frame < consumer.frame &&
                      packet.depthCamera.validFor(packet.avatar.identity().frame, { base::side, base::side }) &&
                      consumer.draws[0].depthCamera.validFor(consumer.frame, { consumer.width, consumer.height }),
                  "local consumer retains actual backend identity and later main/depth frame alignment without a GPU lease");
        }
    std::cout << "PASS: one-root face textures CPU=" << checks << " cases=4 devices=0 GLContexts=0\n";
}
static json::array attachmentInputs(raster::Files& files, const mask::Case& selected,bool effectiveSampling=false)
{
    json::array result;
    for (unsigned at = 0; at < selected.draws.size(); ++at)
    {
        const auto&           draw = selected.draws[at];
        const auto            stem = "attachment" + std::to_string(at);
        std::array<float, 44> matrices{};
        std::copy(draw.mesh.pose.modelViewProjection.begin(), draw.mesh.pose.modelViewProjection.end(), matrices.begin());
        std::copy(draw.mesh.pose.modelView.begin(), draw.mesh.pose.modelView.end(), matrices.begin() + 16);
        std::copy(draw.mesh.pose.normalTransform.begin(), draw.mesh.pose.normalTransform.end(), matrices.begin() + 32);
        result.push_back(
            json::object{ { "physicalDraw", at },
                          { "rootIndex", 0 },
                          { "rootCookie", rootCookie },
                          { "drawResource", draw.mesh.resource },
                          { "textureResource", draw.mesh.image.resource },
                          { "identityScope", "authored texture resources; not a live viewer TE proof" },
                          { "masked", draw.masked },
                          { "cutoff", draw.cutoff },
                          { "frontFace", draw.mesh.state.frontFace },
                          { "vertices", common::raw(files, stem + "-vertices.bin", draw.mesh.vertices.data(), sizeof(draw.mesh.vertices)) },
                          { "indices", common::raw(files, stem + "-indices.bin", draw.mesh.indices.data(), sizeof(draw.mesh.indices)) },
                          { "matrices", common::raw(files, stem + "-matrices.f32", matrices.data(), sizeof(matrices)) },
                          { "uvMatrix", common::raw(files, stem + "-uv.f32", draw.mesh.animation.data(), sizeof(draw.mesh.animation)) },
                          { "texture", common::raw(files, stem + "-texture.f32", draw.mesh.image.mips[0].bytes.data(),
                                                   draw.mesh.image.mips[0].bytes.size()) },
                          { "textureWidth", effectiveSampling?draw.mesh.image.mips[0].width:4 },
                          { "textureHeight", effectiveSampling?draw.mesh.image.mips[0].height:4 },
                          { "textureFormat", effectiveSampling&&draw.mesh.image.format==SkyTextureFormat::SRGBA8?"srgba8":"linear-rgba32f" },
                          { "textureU", "repeat" },
                          { "textureV", "mirror" },
                          { "textureFilter", !effectiveSampling||draw.mesh.image.filter==SkyTextureFilter::Point?"point":
                              draw.mesh.image.filter==SkyTextureFilter::Linear?"linear":
                              draw.mesh.image.filter==SkyTextureFilter::Trilinear?"trilinear":"nearest-mip-linear" },
                          { "textureLastMip", effectiveSampling?draw.mesh.image.lastMip.value_or(0u):0 },
                          { "indexCount", 24 },
                          { "vertexCount", 6 },
                          { "primitiveBase", 1 + at * 8 } });
    }
    return result;
}
static json::object geometryComparison(const std::array<base::Pixel, base::side * base::side>& actual,
                                       const mask::MaskGeometryOracle&                         oracle)
{
    std::array<std::uint64_t, 2> coverage{}, gradient{};
    std::uint64_t                mismatches = 0;
    float                        maximum    = 0;
    for (unsigned at = 0; at < base::side * base::side; ++at)
    {
        const auto& a      = actual[at];
        const auto& b      = oracle.owners[at];
        bool        failed = a[2] != b[2] || a[3] != b[3];
        for (unsigned lane = 0; lane < 4; ++lane)
            failed |= !std::isfinite(a[lane]) || !std::isfinite(b[lane]);
        if (b[3] == 0)
            failed |= a != base::Pixel{} || b != base::Pixel{};
        else if (b[3] == 1 && b[2] >= 1 && b[2] <= 16 && b[2] == std::floor(b[2]))
        {
            const auto draw = static_cast<unsigned>(b[2] - 1) / 8;
            ++coverage[draw];
            gradient[draw] += std::abs(b[0]) >= .00002f || std::abs(b[1]) >= .00002f;
        }
        else
            failed = true;
        for (unsigned lane = 0; lane < 2; ++lane)
        {
            const auto error = std::abs(a[lane] - b[lane]);
            maximum          = std::max(maximum, error);
            failed |= error >= .00002f;
        }
        mismatches += failed;
    }
    return { { "pixels", base::side * base::side },
             { "mismatchPixels", mismatches },
             { "gradientBound", .00002f },
             { "gradientMaxError", maximum },
             { "rootCoverage", json::array{ coverage[0], coverage[1] } },
             { "rootNonzeroGradient", json::array{ gradient[0], gradient[1] } },
             { "primitiveOwner", "physical-draw" },
             { "drawCoverage", json::array{ coverage[0], coverage[1] } },
             { "drawNonzeroGradient", json::array{ gradient[0], gradient[1] } } };
}
static std::uint64_t terminalDifferent(const base::Image& a, const base::Image& b)
{
    std::uint64_t result = 0;
    for (unsigned at = 0; at < base::side * base::side; ++at)
    {
        bool changed = !std::isfinite(a.depth[at]) || !std::isfinite(b.depth[at]) || std::abs(a.depth[at] - b.depth[at]) >= .00002f;
        for (unsigned plane = 0; plane < 4; ++plane)
            for (unsigned lane = 0; lane < 4; ++lane)
                changed |= !std::isfinite(a.planes[plane][at][lane]) || !std::isfinite(b.planes[plane][at][lane]) ||
                           std::abs(a.planes[plane][at][lane] - b.planes[plane][at][lane]) >= (plane == 2   ? .00006f
                                                                                               : plane == 3 ? .002f
                                                                                                            : .0041f);
        result += changed;
    }
    return result;
}
using CapturedMaterialFactory=std::function<bool(bool,unsigned,std::array<SkyTextureSnapshot,2>&)>;
using MaterialOwnershipObserver=std::function<void(bool,unsigned,const char*,const std::array<SkyTextureSnapshot,2>&)>;
using SourceOwnershipObserver=std::function<void(const ImpostorGenerationSource&)>;
using SuccessfulSourceRequestObserver=std::function<void(const ImpostorGenerationSource&,HRESULT)>;
using RetiredLeaseObserver=std::function<void(const NativeImpostorAtlasImage&,HRESULT,HRESULT,std::size_t,std::size_t)>;
using ActualPlanarConsumerObserver=std::function<void(const ImpostorBillboardDraw&)>;
static json::object run(raster::Files& files, base::Oracle& stock, mask::StockPrograms& programs, post::PostOracle& forward,
                        material::GLMaterial& observer, raster::NativeRaster& native, bool masked, unsigned mode,
                        const CapturedMaterialFactory& captureMaterials={},const MaterialOwnershipObserver& observeMaterials={},
                        const mask::Case* suppliedCase=nullptr,bool meshRoot=true,const SourceOwnershipObserver& observeSource={},
                        const SuccessfulSourceRequestObserver& observeSuccessfulRequest={},const RetiredLeaseObserver& observeRetiredLease={},
                        const ActualPlanarConsumerObserver& observePlanarConsumer={})
{
    auto selected    = suppliedCase?*suppliedCase:authored(masked, mode);
    if(captureMaterials) {
        std::array<SkyTextureSnapshot,2> materials;
        require(captureMaterials(masked,mode,materials),"optional actual-reader material factory succeeds before source collection");
        for(unsigned at=0;at<2;++at) selected.draws[at].mesh.image=std::move(materials[at]);
    }
    auto       caller      = selected;
    auto       packet      = face_textures_test::collect(caller,meshRoot);
    caller                 = {};
    if(observeSource) observeSource(packet);
    if(observeMaterials) {
        std::array<SkyTextureSnapshot,2> materials;
        for(unsigned at=0;at<2;++at)
            materials[at]=packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[at].textureIndex];
        observeMaterials(masked,mode,"source",materials);
    }
    const auto      inputs = common::sourceInputs(files, packet);
    const auto      faces  = attachmentInputs(files, selected,suppliedCase!=nullptr);
    base::GlTargets atlas(stock, true), indexedTarget(stock, true);
    const auto      original = mask::render(stock, programs, forward, atlas, selected, false);
    const auto      glImage  = mask::reference(observer, atlas, original);
    const auto indexed   = mask::reference(observer, indexedTarget, mask::render(stock, programs, forward, indexedTarget, selected, true));
    const auto selectors = material::compare(glImage, indexed);
    auto       cache     = std::make_unique<NativeImpostorCache>();
    ImpostorCacheBudget budget;
    budget.maxEntries = budget.maxPending = 1;
    require(cache->create(native.device.Get(), native.queue.Get(), backend, budget) == S_OK,
            "actual one-entry native cache owns single-root physical texture generation");
    const auto               identity = packet.identity;
    const ImpostorCacheStamp stamp{ 1, 1, 1 };
    two::QueueGate           gate(native.device.Get(), native.queue.Get());
    const auto               submitted = cache->request(packet, stamp);
    if (FAILED(submitted))
        ExitProcess(2);
    if(observeSuccessfulRequest) {
        require(submitted==S_OK,"successful-request observer cannot infer success from a later retirement");
        observeSuccessfulRequest(packet,submitted);
    }
    NativeImpostorAtlasImage image;
    const bool               pending =
        cache->poll() == E_PENDING && cache->acquire(identity.avatar, identity.resource, stamp, image) == S_FALSE && !image.valid();
    packet = {};
    if (FAILED(gate.fence->Signal(1)))
        ExitProcess(2);
    gate.released = true;
    CloudCommandContext drain;
    if (FAILED(drain.create(native.device.Get(), native.queue.Get())) || FAILED(drain.begin()) || FAILED(drain.submit()) ||
        FAILED(drain.wait(30000)))
        ExitProcess(2);
    std::size_t published = 0, discarded = 0;
    HRESULT retiredPoll=E_PENDING,retiredAcquire=S_FALSE;
    require(submitted == S_OK && pending && (retiredPoll=cache->poll(&published, &discarded)) == S_OK && published == 1 && !discarded &&
                (retiredAcquire=cache->acquire(identity.avatar, identity.resource, stamp, image)) == S_OK && image.valid() && image.geometry() &&
                image.simpleAttachmentMeshRootCount() == (meshRoot?1u:0u) && image.simpleAttachmentMeshDrawCount() == (meshRoot?2u:0u) &&
                image.simpleAttachmentMeshVertexCount() == (meshRoot?12u:0u) && image.simpleAttachmentMeshIndexCount() == (meshRoot?48u:0u),
            "retired actual cache lease has one root, two complete physical meshes and all authored topology");
    if(observeRetiredLease) observeRetiredLease(image,retiredPoll,retiredAcquire,published,discarded);
    if(observeMaterials) {
        require(!image.simpleAttachmentMaterial(2) &&
                    !image.simpleAttachmentMaterial((std::numeric_limits<std::size_t>::max)()),
                "retired material accessor rejects first absent physical draw and maximal size index");
        std::array<SkyTextureSnapshot,2> materials;
        for(unsigned at=0;at<2;++at) {
            const auto* material=image.simpleAttachmentMaterial(at);
            require(material!=nullptr,"retired physical draw exposes only its immutable owned material");
            materials[at]=*material;
        }
        observeMaterials(masked,mode,"retired",materials);
    }
    std::array<float, 8> cutoffs{};
    if (masked)
    {
        cutoffs[0] = .375f;
        cutoffs[1] = .75f;
    }
    const auto actualCutoffs    = image.alphaMaskAttachmentCutoffs();
    const bool expectedMirrored = masked || mode == 3;
    // Auto uses the established quad-row policy for this even-height,
    // unmirrored SIMPLE source. Mirrored source rasters are canonical.
    const auto expectedSampling =
        !masked && mode == 1 ? ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1 : ImpostorSourceSamplingPolicy::CanonicalReference;
    const bool metadataMatches = image.alphaMaskAttachmentDrawMask() == (masked ? 3u : 0u) &&
                                 image.alphaMaskAttachmentDrawCount() == (masked ? 2u : 0u) &&
                                 std::memcmp(cutoffs.data(), actualCutoffs.data(), sizeof(cutoffs)) == 0 &&
                                 image.sourceYMirrored() == expectedMirrored && image.sourceSamplingPolicy() == expectedSampling;
    if (!metadataMatches)
    {
        json::array actualCutoffValues, expectedCutoffValues, actualCutoffBits, expectedCutoffBits;
        for (unsigned at = 0; at < cutoffs.size(); ++at)
        {
            std::uint32_t actualBits = 0, expectedBits = 0;
            std::memcpy(&actualBits, &actualCutoffs[at], sizeof(actualBits));
            std::memcpy(&expectedBits, &cutoffs[at], sizeof(expectedBits));
            actualCutoffValues.push_back(actualCutoffs[at]);
            expectedCutoffValues.push_back(cutoffs[at]);
            actualCutoffBits.push_back(actualBits);
            expectedCutoffBits.push_back(expectedBits);
        }
        const json::object diagnostic{ { "schema", "firedodo-impostor-face-textures-lease-metadata-failure-v1" },
                                       { "family", masked ? "MASK" : "SIMPLE" },
                                       { "rasterMode", mode },
                                       { "width", image.extent().width },
                                       { "height", image.extent().height },
                                       { "sourceFrame", image.sourceFrame() },
                                       { "actualDrawMask", image.alphaMaskAttachmentDrawMask() },
                                       { "expectedDrawMask", masked ? 3 : 0 },
                                       { "actualMaskDraws", image.alphaMaskAttachmentDrawCount() },
                                       { "expectedMaskDraws", masked ? 2 : 0 },
                                       { "actualCutoffs", actualCutoffValues },
                                       { "expectedCutoffs", expectedCutoffValues },
                                       { "actualCutoffBits", actualCutoffBits },
                                       { "expectedCutoffBits", expectedCutoffBits },
                                       { "actualSourceYMirrored", image.sourceYMirrored() },
                                       { "expectedSourceYMirrored", expectedMirrored },
                                       { "actualSourceSamplingPolicy", impostorSourceSamplingPolicyName(image.sourceSamplingPolicy()) },
                                       { "expectedSourceSamplingPolicy", impostorSourceSamplingPolicyName(expectedSampling) },
                                       { "samplingRequest", "auto" },
                                       { "meshRoots", image.simpleAttachmentMeshRootCount() },
                                       { "meshDraws", image.simpleAttachmentMeshDrawCount() },
                                       { "meshVertices", image.simpleAttachmentMeshVertexCount() },
                                       { "meshIndices", image.simpleAttachmentMeshIndexCount() } };
        const auto         diagnosticText = json::serialize(diagnostic);
        files.write("lease-metadata-failure.json", diagnosticText.data(), diagnosticText.size());
        std::cerr << "OBSERVE lease metadata " << diagnosticText << '\n';
    }
    require(metadataMatches, "actual lease keeps physical MASK bits/cutoffs or canonical SIMPLE zeros independent from root grouping");
    const auto               actual     = common::image(two::readSource(native.device.Get(), native.queue.Get(), image));
    const auto               comparison = material::compare(glImage, actual);
    mask::MaskGeometryOracle geometry(programs, atlas, selected.draws);
    const auto               nativeGeometry = mesh::readGeometry(native.device.Get(), native.queue.Get(), image);
    const auto               metadata       = geometryComparison(nativeGeometry, geometry);
    auto                     planar         = base::billboard(image);
    planar.state.cullEnabled                = false;
    base::GlTargets target(stock, false);
    target.bind();
    stock.terminalDraw(planar, atlas);
    const auto planarGL       = target.read();
    const auto planarNative   = base::consume(native.device.Get(), native.queue.Get(), face_textures_test::frame({ planar }));
    if(observePlanarConsumer) observePlanarConsumer(planar);
    auto       depth          = planar;
    depth.depthCamera         = source::camera(901);
    depth.modelViewProjection = source::multiply(depth.depthCamera.projection, depth.depthCamera.view);
    source::DepthOracle depthOracle(stock, geometry.texture);
    target.bind();
    depthOracle.draw(depth, atlas, source::camera(801));
    const auto  depthGL = target.read();
    json::array controls;
    bool        controlsPass = true;
    for (unsigned which = 0; which < 4; ++which)
    {
        auto        wrong = selected;
        const char* name  = which == 0 ? "textureSwap" : which == 1 ? "repeatTexture0" : which == 2 ? "omit0" : "omit1";
        if (which == 0)
            std::swap(wrong.draws[0].mesh.image, wrong.draws[1].mesh.image);
        else if (which == 1)
            wrong.draws[1].mesh.image = wrong.draws[0].mesh.image;
        else
            wrong.draws.erase(wrong.draws.begin() + (which - 2));
        base::GlTargets alteredAtlas(stock, true), alteredTarget(stock, false);
        const auto altered = mask::reference(observer, alteredAtlas, mask::render(stock, programs, forward, alteredAtlas, wrong, true));
        mask::MaskGeometryOracle alteredGeometry(programs, alteredAtlas, wrong.draws);
        alteredTarget.bind();
        stock.terminalDraw(planar, alteredAtlas);
        const auto          alteredPlanar = alteredTarget.read();
        source::DepthOracle alteredDepthOracle(stock, alteredGeometry.texture);
        alteredTarget.bind();
        alteredDepthOracle.draw(depth, alteredAtlas, source::camera(801));
        const auto alteredDepth     = alteredTarget.read();
        const auto sourceDifference = mask::different(glImage, altered), planarDifference = terminalDifferent(planarGL, alteredPlanar),
                   depthDifference = terminalDifferent(depthGL, alteredDepth);
        controlsPass &= sourceDifference > 0 && planarDifference > 0 && depthDifference > 0;
        controls.push_back(json::object{
            { "name", name },
            { "GL", material::save(files, std::string("control-") + name, altered) },
            { "differencePixels", sourceDifference },
            { "GLGeometry", common::raw(files, std::string("control-") + name + "-geometry.f32", alteredGeometry.owners.data(),
                                        sizeof(alteredGeometry.owners)) },
            { "planar",
              json::object{ { "GL", material::save(files, std::string("control-") + name + "-planar", common::image(alteredPlanar)) },
                            { "GLEmissive", common::raw(files, std::string("control-") + name + "-planar-emissive.f32",
                                                        alteredPlanar.planes[3].data(), sizeof(alteredPlanar.planes[3])) },
                            { "differencePixels", planarDifference } } },
            { "depthConsumer",
              json::object{ { "GL", material::save(files, std::string("control-") + name + "-depth", common::image(alteredDepth)) },
                            { "GLEmissive", common::raw(files, std::string("control-") + name + "-depth-emissive.f32",
                                                        alteredDepth.planes[3].data(), sizeof(alteredDepth.planes[3])) },
                            { "differencePixels", depthDifference } } } });
    }
    json::array cutoffValues;
    for (float value : actualCutoffs)
        cutoffValues.push_back(value);
    const auto& coverage   = metadata.at("drawCoverage").as_array();
    const auto& gradient   = metadata.at("drawNonzeroGradient").as_array();
    const bool  sourcePass = depth_only_test::passed(comparison) && depth_only_test::passed(selectors) &&
                            raster::integer(metadata.at("mismatchPixels")) == 0 && raster::integer(coverage[0]) &&
                            raster::integer(coverage[1]) && raster::integer(gradient[0]) && raster::integer(gradient[1]) && controlsPass;
    json::object measured{ { "schema", "firedodo-impostor-face-textures-case-v1" },
                           { "family", masked ? "MASK" : "SIMPLE" },
                           { "rasterMode", mode },
                           { "width", base::side },
                           { "height", base::side },
                           { "technicalStatus", sourcePass ? "pass" : "fail" },
                           { "rootCount", 1 },
                           { "rootCookie", rootCookie },
                           { "physicalDrawCount", 2 },
                           { "capturedTextureCount", 2 },
                           { "meshRoots", meshRoot?1:0 },
                           { "meshDraws", meshRoot?2:0 },
                           { "meshVertices", meshRoot?12:0 },
                           { "meshIndices", meshRoot?48:0 },
                           { "indexedBatchSupport", false },
                           { "physicalTextureSelector", 0 },
                           { "simpleVertexAlphaSemantics", "new fixture explicitly chooses zero specular/environment alpha" },
                           { "sourceInputs", inputs },
                           { "attachmentInputs", faces },
                           { "sourceAlphaMaskDrawMask", masked ? 3 : 0 },
                           { "sourceAlphaMaskDraws", masked ? 2 : 0 },
                           { "sourceYMirrored", image.sourceYMirrored() },
                           { "sourceSamplingPolicy", impostorSourceSamplingPolicyName(image.sourceSamplingPolicy()) },
                           { "retiredAttachmentMask",
                             json::object{ { "drawMask", image.alphaMaskAttachmentDrawMask() }, { "cutoffs", cutoffValues } } },
                           { "GLNonIndexed", material::save(files, "gl-nonindexed", glImage) },
                           { "GLIndexed", material::save(files, "gl-indexed", indexed) },
                           { "native", material::save(files, "native", actual) },
                           { "comparison", comparison },
                           { "selectorComparison", selectors },
                           { "GLGeometry", common::raw(files, "gl-geometry.f32", geometry.owners.data(), sizeof(geometry.owners)) },
                           { "nativeGeometry", common::raw(files, "native-geometry.f32", nativeGeometry.data(), sizeof(nativeGeometry)) },
                           { "geometryComparison", metadata },
                           { "primitiveOwner", "physical-draw" },
                           { "controls", controls },
                           { "pendingBlocked", pending },
                           { "callerSourceExpiredBeforeRetirement", true },
                           { "sourceFixtureCallerDestroyedBeforeRequest", true },
                           { "cacheClosedBeforeFinalConsumer", false },
                           { "retiredMeshRoots", image.simpleAttachmentMeshRootCount() },
                           { "retiredMeshDraws", image.simpleAttachmentMeshDrawCount() },
                           { "retiredMeshVertices", image.simpleAttachmentMeshVertexCount() },
                           { "retiredMeshIndices", image.simpleAttachmentMeshIndexCount() } };
    const auto   stage = json::serialize(measured);
    files.write("source-stage.json", stage.data(), stage.size());
    measured["sourceStage"] =
        material::proof("source-stage.json", vertex::read(files.directory / L"source-stage.json", 2u * 1024u * 1024u));
    auto finalFrame = face_textures_test::frame({ depth });
    image           = {};
    planar.image    = {};
    depth.image     = {};
    require(cache->close() == S_OK, "cache closes with sole final depth consumer lease outstanding");
    cache.reset();
    const auto depthNative                     = base::consume(native.device.Get(), native.queue.Get(), std::move(finalFrame), true);
    measured["cacheClosedBeforeFinalConsumer"] = true;
    measured["planar"]                         = mask::terminal(files, "planar", planarGL, planarNative);
    measured["depthConsumer"]                  = mask::terminal(files, "depth", depthGL, depthNative);
    const auto consumers                       = json::serialize(measured);
    files.write("consumers-stage.json", consumers.data(), consumers.size());
    measured["consumersStage"] =
        material::proof("consumers-stage.json", vertex::read(files.directory / L"consumers-stage.json", 2u * 1024u * 1024u));
    bool terminalPass = true;
    for (const char* field : { "planar", "depthConsumer" })
    {
        auto& consumer     = measured[field].as_object();
        consumer["status"] = consumer["comparison"].as_object()["status"];
        terminalPass &= consumer["status"].as_string() == "pass";
    }
    measured["technicalStatus"] = sourcePass && terminalPass ? "pass" : "fail";
    return measured;
}
static json::object sourceClosure(raster::Files& files)
{
    json::object                               result;
    std::set<std::filesystem::path>            seen;
    std::function<void(std::filesystem::path)> retain;
    retain = [&](std::filesystem::path path)
    {
        path = std::filesystem::absolute(path).lexically_normal();
        if (!seen.insert(path).second)
            return;
        const auto relative = std::filesystem::relative(path, std::filesystem::current_path());
        require(relative.native().find(L"..") != 0, "complete source closure remains repository-local");
        const auto data = vertex::read(path, 4u * 1024u * 1024u);
        result[relative.generic_u8string()] =
            common::raw(files, "source" + std::to_string(seen.size()) + "-" + path.filename().u8string(), data.data(), data.size());
        std::istringstream stream(std::string(data.begin(), data.end()));
        std::string        line;
        while (std::getline(stream, line))
        {
            const auto at = line.find("#include");
            if (at == std::string::npos)
                continue;
            const auto first = line.find('"', at + 8);
            if (first == std::string::npos)
                continue;
            const auto last = line.find('"', first + 1);
            if (last == std::string::npos)
                continue;
            const auto local = path.parent_path() / std::filesystem::u8path(line.substr(first + 1, last - first - 1));
            if (std::filesystem::is_regular_file(local))
                retain(local);
        }
    };
    retain("indra/newview/tests/firedodo_native_impostor_face_textures_test.cpp");
    retain("scripts/test_native_impostor_face_textures.ps1");
    for (const char* path : { "class1/objects/nonindexedTextureV.glsl",
                              "class1/objects/indexedTextureV.glsl",
                              "class1/deferred/diffuseV.glsl",
                              "class1/deferred/diffuseF.glsl",
                              "class1/deferred/diffuseAlphaMaskF.glsl",
                              "class1/deferred/diffuseAlphaMaskIndexedF.glsl",
                              "class1/deferred/globalF.glsl",
                              "class1/deferred/deferredUtil.glsl",
                              "class1/avatar/avatarSkinV.glsl",
                              "class1/deferred/avatarV.glsl",
                              "class1/deferred/avatarF.glsl",
                              "class1/deferred/diffuseNoColorV.glsl",
                              "class1/deferred/diffuseAlphaMaskNoColorF.glsl",
                              "class1/interface/debugV.glsl",
                              "class1/interface/debugF.glsl",
                              "class1/deferred/impostorV.glsl",
                              "class1/deferred/impostorF.glsl",
                              "class1/deferred/alphaV.glsl",
                              "class1/environment/srgbF.glsl",
                              "class1/windlight/atmosphericsVarsF.glsl",
                              "class1/windlight/atmosphericsHelpersF.glsl",
                              "class1/windlight/gammaF.glsl",
                              "class1/windlight/atmosphericsFuncs.glsl",
                              "class1/windlight/atmosphericsF.glsl",
                              "class1/environment/waterFogF.glsl",
                              "class3/deferred/screenSpaceReflUtil.glsl",
                              "class3/deferred/reflectionProbeF.glsl",
                              "class2/deferred/alphaF.glsl" })
        retain(std::filesystem::path("indra/newview/app_settings/shaders") / path);
    return result;
}
static void gpu(const std::filesystem::path& output,const CapturedMaterialFactory& captureMaterials={},
                const MaterialOwnershipObserver& observeMaterials={},bool separateSamplerObjects=false,
                const std::function<void(const mask::StockPrograms::SamplerObjectObservation&)>& samplerObserver={})
{
    raster::Files files(output);
    files.complete              = true;
    const auto        artifacts = sourceClosure(files);
    vertex::GLContext context;
    vertex::GLReplay  identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL, nullptr);
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle         stock;
    mask::StockPrograms  programs(stock);
    programs.separateSamplerObjects=separateSamplerObjects;
    programs.samplerObjectObserver=samplerObserver;
    post::PostOracle     forward;
    material::GLMaterial observer(stock);
    raster::NativeRaster native(identity.luid);
    helpers::retainedDebug = native.info;
    material::status(native.info->SetMessageCountLimit(100000), "retain every unfiltered native diagnostic");
    legacy_ssr_test::info = alpha_ssr_test::info = pbr_spatial_test::info = mesh_spatial_test::info = native.info.Get();
    mesh_spatial_test::diagnosticDevice                                                             = native.device.Get();
    mesh_spatial_test::diagnosticQueue                                                              = native.queue.Get();
    json::array cases;
    unsigned    failures = 0;
    for (bool masked : { false, true })
        for (unsigned mode : { 1u, 3u })
        {
            const auto    name = std::string(masked ? "mask" : "simple") + "-one-root-two-textures-mode" + std::to_string(mode);
            raster::Files caseFiles(output / name);
            caseFiles.complete  = true;
            const auto measured = run(caseFiles, stock, programs, forward, observer, native, masked, mode,captureMaterials,observeMaterials);
            failures += measured.at("technicalStatus").as_string() != "pass";
            const auto text = json::serialize(measured);
            caseFiles.write("report.json", text.data(), text.size());
            const auto bytes = vertex::read(output / name / "report.json", 2u * 1024u * 1024u);
            cases.push_back(json::object{ { "name", name }, { "report", material::proof(name + "/report.json", bytes) } });
            std::cout << "MEASURE face textures " << name << " " << measured.at("technicalStatus").as_string() << '\n';
        }
    const auto  messages = helpers::debugMessages();
    json::array errors;
    for (unsigned at = 0; at < 64; ++at)
    {
        const auto error = glGetError();
        if (error == GL_NO_ERROR)
            break;
        errors.push_back(error);
        if (at == 63)
            helpers::glRetentionFailure = true;
    }
    const bool passed =
        !failures && messages.empty() && helpers::glCorrectnessIssues == 0 && !helpers::glRetentionFailure && errors.empty();
    const json::object report{
        { "schema", "firedodo-impostor-face-textures-gpu-v1" },
        { "technicalStatus", passed ? "pass" : "fail" },
        { "caseCount", 4 },
        { "cases", cases },
        { "numericalFailures", failures },
        { "sourceArtifacts", artifacts },
        { "indexedBatchSupport", false },
        { "physicalDrawTextureLimit", 1 },
        { "rootTextureCount", 2 },
        { "sourceParityAccepted", false },
        { "liveCapture", false },
        { "fullSceneParityStatus", "not-measured" },
        { "productionIntegration", true },
        { "GLImageImports", 0 },
        { "renderedImageInputs", 0 },
        { "allOriginalPixelsCompared", true },
        { "originalTolerancesRetained", true },
        { "croppedPixels", 0 },
        { "excludedPixels", 0 },
        { "samePhysicalAdapterByLuid", true },
        { "adapterLuidLow", identity.luid.LowPart },
        { "adapterLuidHigh", identity.luid.HighPart },
        { "GLRenderer", identity.renderer },
        { "unfilteredD3D12Messages", messages },
        { "unfilteredGLMessages", helpers::glMessages() },
        { "GLGetErrors", errors },
        { "GLCorrectnessIssues", helpers::glCorrectnessIssues },
        { "GLDriverPerformanceObservations", helpers::glDriverPerformance },
        { "GLNotifications", helpers::glOtherNotifications },
        { "GLRetentionFailure", helpers::glRetentionFailure },
        { "GLClassification",
          "error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained" }
    };
    const auto text = json::serialize(report);
    files.write("report.json", text.data(), text.size());
    helpers::retainedDebug.Reset();
    require(passed, "one-root separate physical face textures retain every original source/geometry/consumer bound and positive control");
    std::cout
        << "PASS: one-root face textures GPU cases=4 actualCacheGenerations=4 consumerPairs=8 GLImageImports=0 indexedBatchSupport=0\n";
}
} // namespace face_textures_test
