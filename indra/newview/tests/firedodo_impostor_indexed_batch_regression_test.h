// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_impostor_indexed_attachment_witness.h"

namespace indexed_batch_test
{
namespace face     = face_textures_test;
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
constexpr Id             backend    = 2803;
constexpr std::uintptr_t rootCookie = 289101, avatarCookie = 289001;
static unsigned          checks = 0;
static void              check(bool value, const char* label)
{
    ++checks;
    require(value, label);
}

struct Case
{
    bool                                       masked = false;
    unsigned                                   mode   = 1;
    std::vector<GrassVertex>                   vertices;
    std::vector<std::uint32_t>                 indices{ 0, 1, 2, 3, 4, 5, 5, 4, 6, 7, 8, 9 };
    std::vector<std::uint32_t>                 selectors{ 0, 0, 0, 1, 1, 1, 1, 0, 0, 0 };
    std::vector<ImpostorIndexedAttachmentFace> faces{ { 0, 3, 0, 3, 0 }, { 3, 4, 3, 6, 1 }, { 7, 3, 9, 3, 0 } };
    std::array<SkyTextureSnapshot, 2>          palette;
    GrassDrawMatrices                          pose;
    AvatarDrawState                            state;
    std::array<float, 16>                      textureMatrix{ { .73f, .11f, 0, .2137f, -.09f, .81f, 0, .1731f, 0, 0, 1, 0, 0, 0, 0, 1 } };
    std::vector<base::Fixture>                 avatar;
    bool                                       wrongSampler = false;
    std::array<std::uint32_t, 4>               primitiveIds{ { 1, 2, 3, 4 } };
    ImpostorIndexedAttachmentBatchInput        input() const
    {
        ImpostorIndexedAttachmentBatchInput result;
        result.resource      = 289111;
        result.revision      = 1;
        result.vertices      = vertices.data();
        result.vertexCount   = vertices.size();
        result.indices       = indices.data();
        result.indexCount    = indices.size();
        result.selectors     = selectors.data();
        result.faces         = faces.data();
        result.faceCount     = faces.size();
        result.palette       = { { &palette[0], &palette[1] } };
        result.textureMatrix = textureMatrix;
        result.alphaMask     = masked;
        result.alphaCutoff   = masked ? .375f : 0.f;
        return result;
    }
};

static Case authored(bool masked, unsigned mode)
{
    Case result;
    result.masked                   = masked;
    result.mode                     = mode;
    const auto original             = mask::authored(3, mode);
    result.avatar                   = original.avatar;
    result.pose.modelView           = source::identity();
    result.pose.modelViewProjection = source::projection();
    result.pose.normalTransform     = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 } };
    result.state.scope              = AvatarDrawScope::ImpostorGeneration;
    result.state.minimumAlpha       = masked ? .375f : 0.f;
    result.state.cullEnabled        = true;
    result.state.cullFace           = GL_BACK;
    result.state.frontFace          = GL_CCW;
    const std::array<std::array<float, 2>, 7> points{ { { { -.85f, -.75f } },
                                                        { { -.15f, -.75f } },
                                                        { { -.5f, .65f } },
                                                        { { -.05f, -.75f } },
                                                        { { .85f, -.75f } },
                                                        { { -.05f, .65f } },
                                                        { { .85f, .65f } } } };
    for (const auto& point : points)
    {
        const float x = point[0], y = point[1], distance = 1.6f + .2f * x + .1f * y;
        GrassVertex item;
        item.position = { { x * distance, y * distance, -distance } };
        item.normal   = { { .28f, .36f, .88994384f } };
        item.uv       = { { (x + 1) * 1.5f + .137f, (y + 1) * 1.4f + .173f } };
        item.color    = { { 255, 255, 255, static_cast<std::uint8_t>(masked ? 255 : 0) } };
        result.vertices.push_back(item);
    }
    // The last A triangle is bit-identical to the first B triangle except for
    // its separate flat selector stream: this is an exact LEQUAL order test.
    for (unsigned at : { 3u, 4u, 5u })
        result.vertices.push_back(result.vertices[at]);
    const std::array<float, 4> alpha{ { 0, .25f, .5f, 1 } };
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        auto& texture    = result.palette[slot];
        texture.resource = 289121 + slot;
        texture.role     = SkyTextureRole::Environment;
        texture.format   = SkyTextureFormat::LinearRGBA32F;
        texture.filter   = SkyTextureFilter::Point;
        texture.lastMip  = 0;
        texture.u        = slot ? SkyTextureWrap::Clamp : SkyTextureWrap::Repeat;
        texture.v        = slot ? SkyTextureWrap::Repeat : SkyTextureWrap::Mirror;
        SkyTextureMip mip;
        mip.width = mip.height = 4;
        std::vector<base::Pixel> pixels;
        for (unsigned y = 0; y < 4; ++y)
            for (unsigned x = 0; x < 4; ++x)
            {
                const float fx = static_cast<float>(x), fy = static_cast<float>(y);
                pixels.push_back(
                    slot ? base::Pixel{ { .1f + .01f * fy, .6f + .04f * fx + .02f * fy, .14f + .01f * fx, alpha[(3 * x + y + 1) % 4] } }
                         : base::Pixel{ { .65f + .03f * fx + .01f * fy, .1f + .01f * fy, .17f + .02f * fx, alpha[(x + 2 * y) % 4] } });
            }
        mip.bytes.resize(pixels.size() * sizeof(base::Pixel));
        std::memcpy(mip.bytes.data(), pixels.data(), mip.bytes.size());
        texture.mips.push_back(std::move(mip));
        texture.revision = skyTextureContentRevision(texture);
    }
    return result;
}

static ImpostorGenerationSource collect(const Case& selected)
{
    ImpostorGenerationCaptureFlags flags;
    flags.approvedSimpleAttachmentCookies[0]        = rootCookie;
    flags.approvedSimpleAttachmentMeshRoots[0]      = true;
    flags.approvedSimpleAttachmentAlphaMaskRoots[0] = selected.masked;
    flags.attachmentDraws                           = 1;
    ImpostorGenerationCapture collector;
    const ImpostorIdentity    identity{ 2801, 2802, 1, backend };
    const ImpostorCacheStamp  stamp{ 1, 1, 1 };
    const auto                camera = source::camera(801);
    require(collector.arm(801, backend) && collector.begin(identity, avatarCookie, stamp, { base::side, base::side }, flags, &camera),
            "portable indexed source begins with one certified root and original camera");
    ImpostorGenerationCensus census;
    census.complete   = true;
    const auto family = selected.masked ? ImpostorGenerationCapturePass::DeferredAlphaMask : ImpostorGenerationCapturePass::DeferredSimple;
    require(collector.beginPass(family) &&
                collector.indexedAttachmentDraw(avatarCookie, 1, rootCookie, selected.input(), selected.pose, selected.state) &&
                collector.endPass(1),
            "ONE physical indexed callback owns all original triangles, selectors, faces and palette");
    census.simpleAttachmentDraws = census.simpleAttachmentMeshRoots = census.simpleAttachmentMeshDraws = 1;
    census.alphaMaskAttachmentDraws                                                                    = selected.masked ? 1 : 0;
    census.simpleAttachmentMeshVertices                                                                = 10;
    census.simpleAttachmentMeshIndices                                                                 = 12;
    Id serial                                                                                          = 1;
    for (const auto pass : { ImpostorGenerationCapturePass::DeferredRigid, ImpostorGenerationCapturePass::DeferredBody })
    {
        require(collector.beginPass(pass), "deferred rigid/body physical pass begins");
        std::size_t count = 0;
        for (const auto& draw : selected.avatar)
            if (draw.pose.body == (pass == ImpostorGenerationCapturePass::DeferredBody))
            {
                const auto physical = draw.draw(289301 + serial);
                require(collector.deferredDraw(avatarCookie, ++serial, physical, draw.pose),
                        "original independently owned avatar behind indexed source");
                ++count;
                census.opaqueBodyDraws += draw.pose.body;
                census.rigidEyeDraws += !draw.pose.body;
            }
        require(collector.endPass(count), "deferred rigid/body physical census exact");
    }
    require(collector.beginPass(ImpostorGenerationCapturePass::DeferredNoop) && collector.endPass(0), "source noop witnessed");
    for (const auto pass : { ImpostorGenerationCapturePass::Post0, ImpostorGenerationCapturePass::Post1 })
        require(collector.beginPass(pass, nullptr, true) && collector.endPass(0), "both source post invocations explicitly empty");
    ImpostorGenerationSource result;
    require(collector.finish(identity, avatarCookie, census) && collector.take(result) && result.valid(),
            "physical indexed transaction completes and deep-owns its original and lowered tapes");
    return result;
}

static ImpostorBillboardFrame consumerFrame(const std::vector<ImpostorBillboardDraw>& draws)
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
            auto       packet   = indexed_batch_test::collect(selected);
            const auto vertices = selected.vertices;
            const auto indices = selected.indices, selectors = selected.selectors;
            const auto palette0 = selected.palette[0].mips[0].bytes, palette1 = selected.palette[1].mips[0].bytes;
            selected = {};
            check(packet.valid() && packet.indexedAttachment.enabled() && packet.indexedAttachment.valid() &&
                      packet.census.simpleAttachmentDraws == 1 && packet.census.simpleAttachmentMeshDraws == 1 &&
                      packet.simpleAttachmentNativeRunCount() == 3 && packet.alphaMaskAttachmentNativeRunCount() == (masked ? 3u : 0u),
                  "physical1 remains distinct from three actual native contiguous texture runs");
            check(packet.indexedAttachment.indices() == indices && packet.indexedAttachment.selectors() == selectors &&
                      packet.indexedAttachment.vertices().size() == vertices.size() &&
                      std::memcmp(packet.indexedAttachment.vertices().data(), vertices.data(), vertices.size() * sizeof(GrassVertex)) ==
                          0 &&
                      packet.indexedAttachment.palette()[0].mips[0].bytes == palette0 &&
                      packet.indexedAttachment.palette()[1].mips[0].bytes == palette1,
                  "caller destruction leaves every original indexed byte and distinct texture deep-owned");
            const auto& runs = packet.indexedAttachment.runs();
            check(runs.size() == 3 && runs[0].firstIndex == 0 && runs[0].indexCount == 3 && runs[0].textureSlot == 0 &&
                      runs[1].firstIndex == 3 && runs[1].indexCount == 6 && runs[1].textureSlot == 1 && runs[2].firstIndex == 9 &&
                      runs[2].indexCount == 3 && runs[2].textureSlot == 0 && packet.simpleAttachment.draws().size() == 3 &&
                      packet.simpleAttachmentAlphaMaskDrawMask == (masked ? 7u : 0u),
                  "A/B/A preserves original primitive order and actual per-run family bits");
            ImpostorBillboardDraw draw;
            draw.identity    = packet.identity;
            draw.depthCamera = source::camera(901);
            const auto frame = consumerFrame({ draw });
            check(frame.backend == backend && frame.frame == 901 && packet.avatar.identity().frame == 801 &&
                      frame.draws[0].identity.backend == frame.backend &&
                      draw.depthCamera.validFor(frame.frame, { frame.width, frame.height }),
                  "portable source and later consumer backend/frame are explicitly aligned");
        }
    std::cout << "PASS: indexed attachment CPU=" << checks << " cases=4 devices=0 GLContexts=0\n";
}

struct IndexedOracle
{
    base::Oracle&                  stock;
    mask::StockPrograms&           images;
    std::array<GLuint, 2>          programs{};
    json::array                    bindings;
    PFNGLVERTEXATTRIBIPOINTERPROC  integerPointer      = vertex::entry<PFNGLVERTEXATTRIBIPOINTERPROC>("glVertexAttribIPointer");
    PFNGLGENSAMPLERSPROC           genSamplers         = vertex::entry<PFNGLGENSAMPLERSPROC>("glGenSamplers");
    PFNGLDELETESAMPLERSPROC        deleteSamplers      = vertex::entry<PFNGLDELETESAMPLERSPROC>("glDeleteSamplers");
    PFNGLSAMPLERPARAMETERIPROC     samplerParameter    = vertex::entry<PFNGLSAMPLERPARAMETERIPROC>("glSamplerParameteri");
    PFNGLGETSAMPLERPARAMETERIVPROC getSamplerParameter = vertex::entry<PFNGLGETSAMPLERPARAMETERIVPROC>("glGetSamplerParameteriv");
    PFNGLBINDSAMPLERPROC           bindSampler         = vertex::entry<PFNGLBINDSAMPLERPROC>("glBindSampler");
    static std::string             lookup()
    {
        return "uniform sampler2D tex0;uniform sampler2D tex1;flat in int vary_texture_index;\n"
               "vec4 diffuseLookup(vec2 uv){if(vary_texture_index==0)return texture(tex0,uv);"
               "else if(vary_texture_index==1)return texture(tex1,uv);return vec4(1,0,1,1);}\n";
    }
    IndexedOracle(base::Oracle& owner, mask::StockPrograms& textures) : stock(owner), images(textures)
    {
        for (unsigned masked = 0; masked < 2; ++masked)
        {
            auto& program     = programs[masked];
            program           = stock.api.glCreateProgram();
            const auto prefix = stock.prefixSimple();
            stock.attach(program, GL_VERTEX_SHADER, prefix + alpha_ssr_test::sourceFile("class1/objects/indexedTextureV.glsl"));
            stock.attach(program, GL_VERTEX_SHADER, prefix + alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
            for (const char* file : { "class1/deferred/deferredUtil.glsl", "class1/deferred/globalF.glsl" })
                stock.attach(program, GL_FRAGMENT_SHADER, prefix + "#define FRAGMENT_SHADER 1\n" + alpha_ssr_test::sourceFile(file));
            stock.attach(program, GL_FRAGMENT_SHADER,
                         prefix + "#define FRAGMENT_SHADER 1\n" + lookup() +
                             alpha_ssr_test::sourceFile(masked ? "class1/deferred/diffuseAlphaMaskIndexedF.glsl"
                                                               : "class1/deferred/diffuseIndexedF.glsl"));
            stock.outputLocation(program, 0, "frag_data");
            stock.link(program, "actual stock indexed SIMPLE/MASK diffuse with two original sampler selections");
        }
    }
    ~IndexedOracle()
    {
        stock.api.glUseProgram(0);
        for (auto program : programs)
            stock.api.glDeleteProgram(program);
    }
    void draw(const Case& input, GLuint overrideProgram = 0, bool metadata = false)
    {
        auto&      api     = stock.api;
        const auto program = overrideProgram ? overrideProgram : programs[input.masked ? 1 : 0];
        stock.program      = program;
        api.glUseProgram(program);
        auto clip = input.pose.modelViewProjection;
        for (unsigned lane = 0; lane < 4; ++lane)
            clip[8 + lane] = 2 * clip[8 + lane] - input.pose.modelViewProjection[12 + lane];
        stock.matrix(api.glGetUniformLocation(program, "modelview_projection_matrix"), 1, GL_TRUE, clip.data());
        stock.matrix(api.glGetUniformLocation(program, "modelview_matrix"), 1, GL_TRUE, input.pose.modelView.data());
        stock.matrix(api.glGetUniformLocation(program, "texture_matrix0"), 1, GL_TRUE, input.textureMatrix.data());
        std::array<float, 9> normal{};
        for (unsigned row = 0; row < 3; ++row)
            for (unsigned lane = 0; lane < 3; ++lane)
                normal[row * 3 + lane] = input.pose.normalTransform[row * 4 + lane];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program, "normal_matrix"), 1, GL_TRUE, normal.data());
        if (input.masked)
            stock.f("minimum_alpha", .375f);
        if (metadata)
        {
            api.glUniform1i(api.glGetUniformLocation(program, "masked"), input.masked ? 1 : 0);
            for (unsigned at = 0; at < 4; ++at)
                api.glUniform1i(api.glGetUniformLocation(program, ("primitive" + std::to_string(at)).c_str()),
                                static_cast<GLint>(input.primitiveIds[at]));
        }
        std::array<GLuint, 2> textures{}, samplers{};
        genSamplers(2, samplers.data());
        bindings = {};
        for (unsigned slot = 0; slot < 2; ++slot)
        {
            const unsigned unit = slot ? 3 : 7;
            textures[slot]      = images.image(input.palette[slot], unit);
            // Explicit sampler objects govern the source, not texture defaults.
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            const auto wrap = [](SkyTextureWrap value)
            {
                return value == SkyTextureWrap::Repeat   ? GL_REPEAT
                       : value == SkyTextureWrap::Mirror ? GL_MIRRORED_REPEAT
                                                         : GL_CLAMP_TO_EDGE;
            };
            samplerParameter(samplers[slot], GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            samplerParameter(samplers[slot], GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            samplerParameter(samplers[slot], GL_TEXTURE_WRAP_S, input.wrongSampler ? GL_CLAMP_TO_EDGE : wrap(input.palette[slot].u));
            samplerParameter(samplers[slot], GL_TEXTURE_WRAP_T, input.wrongSampler ? GL_CLAMP_TO_EDGE : wrap(input.palette[slot].v));
            bindSampler(unit, samplers[slot]);
            const auto location = api.glGetUniformLocation(program, ("tex" + std::to_string(slot)).c_str());
            require(location >= 0, "both original linked texture selectors remain active");
            api.glUniform1i(location, static_cast<GLint>(unit));
            GLint actualUnit = -1, texture = 0, sampler = 0, min = 0, mag = 0, u = 0, v = 0;
            vertex::entry<PFNGLGETUNIFORMIVPROC>("glGetUniformiv")(program, location, &actualUnit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
            glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
            getSamplerParameter(samplers[slot], GL_TEXTURE_MIN_FILTER, &min);
            getSamplerParameter(samplers[slot], GL_TEXTURE_MAG_FILTER, &mag);
            getSamplerParameter(samplers[slot], GL_TEXTURE_WRAP_S, &u);
            getSamplerParameter(samplers[slot], GL_TEXTURE_WRAP_T, &v);
            require(actualUnit == static_cast<GLint>(unit) && texture == static_cast<GLint>(textures[slot]) &&
                        sampler == static_cast<GLint>(samplers[slot]),
                    "actual linked texN resolves to shuffled GL unit and separately bound original texture/sampler object");
            bindings.push_back(json::object{ { "slot", slot },
                                             { "unit", actualUnit },
                                             { "textureObject", texture },
                                             { "samplerObject", sampler },
                                             { "minFilter", min },
                                             { "magFilter", mag },
                                             { "wrapU", u },
                                             { "wrapV", v } });
        }
        std::array<GLuint, 3> buffers{};
        api.glGenBuffers(3, buffers.data());
        api.glBindVertexArray(stock.vao);
        api.glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
        api.glBufferData(GL_ARRAY_BUFFER, input.vertices.size() * sizeof(GrassVertex), input.vertices.data(), GL_STATIC_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffers[1]);
        api.glBufferData(GL_ELEMENT_ARRAY_BUFFER, input.indices.size() * sizeof(std::uint32_t), input.indices.data(), GL_STATIC_DRAW);
        std::vector<GLuint> enabled;
        const auto          field = [&](const char* name, unsigned count, GLenum type, bool normalized, std::size_t offset)
        {
            const auto at = stock.attribute(program, name);
            require(at >= 0, "real stock indexed attribute remains active");
            stock.enable(at);
            stock.pointer(at, count, type, normalized ? GL_TRUE : GL_FALSE, sizeof(GrassVertex), reinterpret_cast<const void*>(offset));
            enabled.push_back(at);
        };
        field("position", 3, GL_FLOAT, false, offsetof(GrassVertex, position));
        field("normal", 3, GL_FLOAT, false, offsetof(GrassVertex, normal));
        field("texcoord0", 2, GL_FLOAT, false, offsetof(GrassVertex, uv));
        field("diffuse_color", 4, GL_UNSIGNED_BYTE, true, offsetof(GrassVertex, color));
        const auto selector = stock.attribute(program, "texture_index");
        require(selector >= 0, "original varying integer texture selector remains active");
        api.glBindBuffer(GL_ARRAY_BUFFER, buffers[2]);
        api.glBufferData(GL_ARRAY_BUFFER, input.selectors.size() * sizeof(std::uint32_t), input.selectors.data(), GL_STATIC_DRAW);
        stock.enable(selector);
        integerPointer(selector, 1, GL_UNSIGNED_INT, sizeof(std::uint32_t), nullptr);
        enabled.push_back(selector);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(metadata ? GL_EQUAL : GL_LEQUAL);
        glDepthMask(metadata ? GL_FALSE : GL_TRUE);
        glDisable(GL_BLEND);
        if (input.state.cullEnabled)
            glEnable(GL_CULL_FACE);
        else
            glDisable(GL_CULL_FACE);
        glCullFace(input.state.cullFace);
        glFrontFace(input.state.frontFace);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(input.indices.size()), GL_UNSIGNED_INT, nullptr);
        for (auto at : enabled)
            stock.disable(at);
        api.glDeleteBuffers(3, buffers.data());
        bindSampler(7, 0);
        bindSampler(3, 0);
        deleteSamplers(2, samplers.data());
        glDeleteTextures(2, textures.data());
        glDepthMask(GL_TRUE);
        require(glGetError() == GL_NO_ERROR, "ONE actual indexed GL draw observes original tape without native-image imports");
    }
};

struct GeometryOracle
{
    base::Oracle&                                    stock;
    GLuint                                           texture = 0, fbo = 0, program = 0;
    std::array<base::Pixel, base::side * base::side> owners{};
    GeometryOracle(IndexedOracle& indexed, const base::GlTargets& atlas, const Case& selected) : stock(indexed.stock)
    {
        auto& api    = stock.api;
        auto  prefix = stock.prefixSimple();
        prefix.replace(0, prefix.find('\n'), "#version 450 core");
        program = api.glCreateProgram();
        stock.attach(program, GL_VERTEX_SHADER, prefix + alpha_ssr_test::sourceFile("class1/objects/indexedTextureV.glsl"));
        stock.attach(program, GL_VERTEX_SHADER, prefix + alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
        stock.attach(program, GL_FRAGMENT_SHADER,
                     prefix + "#define FRAGMENT_SHADER 1\n" + alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program, GL_FRAGMENT_SHADER, prefix + "#define FRAGMENT_SHADER 1\n" + IndexedOracle::lookup() + R"(
uniform sampler2D sourceNormalMap,sourceDiffuse;uniform int masked,primitive0,primitive1,primitive2,primitive3;uniform float minimum_alpha;
in vec3 vary_normal;in vec4 vertex_color;in vec2 vary_texcoord0;out vec4 frag_color;
vec4 encodeNormal(vec3 n,float env,float flag);
void main(){vec2 depthGradient=vec2(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z));
vec4 col=diffuseLookup(vary_texcoord0)*vertex_color;if(masked!=0&&col.a<minimum_alpha)discard;
ivec2 pixel=ivec2(gl_FragCoord.xy);vec4 actual=texelFetch(sourceDiffuse,pixel,0);
vec3 n=encodeNormal(normalize(vary_normal),masked!=0?0:vertex_color.a,GBUFFER_FLAG_HAS_ATMOS).xyz;
if(actual.a<.01||any(greaterThanEqual(abs(actual.rgb-max(col.rgb,vec3(0))),vec3(.0041)))||
any(greaterThanEqual(abs(texelFetch(sourceNormalMap,pixel,0).xyz-n),vec3(.00006))))discard;
int ids[4]=int[4](primitive0,primitive1,primitive2,primitive3);
frag_color=vec4(depthGradient,float(ids[gl_PrimitiveID]),1);}
)");
        stock.outputLocation(program, 0, "frag_color");
        stock.link(program, "independent original physical indexed triangle provenance");
        glGenTextures(1, &texture);
        api.glActiveTexture(GL_TEXTURE0 + 14);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, base::side, base::side, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        api.glGenFramebuffers(1, &fbo);
        api.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, atlas.depth, 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE,
                "indexed provenance shares independently produced GL D24 only");
        glViewport(0, 0, base::side, base::side);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        api.glUseProgram(program);
        stock.program = program;
        for (unsigned role = 0; role < 2; ++role)
        {
            api.glActiveTexture(GL_TEXTURE0 + 10 + role);
            glBindTexture(GL_TEXTURE_2D, atlas.colors[role ? 0 : 2]);
            api.glUniform1i(api.glGetUniformLocation(program, role ? "sourceDiffuse" : "sourceNormalMap"), 10 + role);
        }
        indexed.draw(selected, program, true);
        std::array<float, base::side * base::side * 4> bottom{};
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(0, 0, base::side, base::side, GL_RGBA, GL_FLOAT, bottom.data());
        for (unsigned y = 0; y < base::side; ++y)
            for (unsigned x = 0; x < base::side; ++x)
                for (unsigned lane = 0; lane < 4; ++lane)
                    owners[y * base::side + x][lane] = bottom[((base::side - 1 - y) * base::side + x) * 4 + lane];
        api.glBindFramebuffer(GL_FRAMEBUFFER, atlas.fbo);
        require(glGetError() == GL_NO_ERROR, "full original indexed provenance readback exact");
    }
    ~GeometryOracle()
    {
        stock.api.glBindFramebuffer(GL_FRAMEBUFFER, stock.fbo);
        stock.api.glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &texture);
        stock.api.glDeleteProgram(program);
    }
};
static base::Image render(base::Oracle& stock, IndexedOracle& indexed, base::GlTargets& target, const Case& selected)
{
    target.bind();
    indexed.draw(selected);
    for (const auto& draw : selected.avatar)
        stock.draw(draw);
    post::mask(stock);
    return target.read();
}
static json::object tape(raster::Files& files, const std::string& stem, const std::vector<GrassVertex>& vertices,
                         const std::vector<std::uint32_t>& indices, const std::vector<std::uint32_t>& selectors,
                         const std::vector<ImpostorIndexedAttachmentFace>& faces, const std::array<SkyTextureSnapshot, 2>& palette,
                         const GrassDrawMatrices& pose, const std::array<float, 16>& uv, bool masked)
{
    std::array<float, 44> matrices{};
    std::copy(pose.modelViewProjection.begin(), pose.modelViewProjection.end(), matrices.begin());
    std::copy(pose.modelView.begin(), pose.modelView.end(), matrices.begin() + 16);
    std::copy(pose.normalTransform.begin(), pose.normalTransform.end(), matrices.begin() + 32);
    json::array faceRecords, paletteRecords;
    for (const auto& item : faces)
        faceRecords.push_back(json::object{ { "firstVertex", item.firstVertex },
                                            { "vertexCount", item.vertexCount },
                                            { "firstIndex", item.firstIndex },
                                            { "indexCount", item.indexCount },
                                            { "textureSlot", item.textureSlot } });
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        const auto& image = palette[slot];
        paletteRecords.push_back(json::object{ { "slot", slot },
                                               { "resource", image.resource },
                                               { "textureWidth", 4 },
                                               { "textureHeight", 4 },
                                               { "textureFormat", "linear-rgba32f" },
                                               { "textureFilter", "point" },
                                               { "textureU", slot ? "clamp" : "repeat" },
                                               { "textureV", slot ? "repeat" : "mirror" },
                                               { "textureLastMip", 0 },
                                               { "texture", common::raw(files, stem + "-texture" + std::to_string(slot) + ".f32",
                                                                        image.mips[0].bytes.data(), image.mips[0].bytes.size()) } });
    }
    return { { "resource", 289111 },
             { "revision", 1 },
             { "rootCookie", rootCookie },
             { "physicalSerial", 1 },
             { "rootCount", 1 },
             { "vertexCount", vertices.size() },
             { "indexCount", indices.size() },
             { "faceCount", faces.size() },
             { "textureCount", 2 },
             { "alphaMask", masked },
             { "alphaCutoff", masked ? .375f : 0.f },
             { "frontFace", GL_CCW },
             { "depthFunction", GL_LEQUAL },
             { "identityScope", "authored portable indexed transaction; not live viewer TE or GL binding capture" },
             { "vertices", common::raw(files, stem + "-vertices.bin", vertices.data(), vertices.size() * sizeof(GrassVertex)) },
             { "indices", common::raw(files, stem + "-indices.bin", indices.data(), indices.size() * sizeof(std::uint32_t)) },
             { "selectors", common::raw(files, stem + "-selectors.bin", selectors.data(), selectors.size() * sizeof(std::uint32_t)) },
             { "matrices", common::raw(files, stem + "-matrices.f32", matrices.data(), sizeof(matrices)) },
             { "uvMatrix", common::raw(files, stem + "-uv.f32", uv.data(), sizeof(uv)) },
             { "faces", faceRecords },
             { "palette", paletteRecords } };
}
static json::object geometryComparison(const std::array<base::Pixel, base::side * base::side>& actual, const GeometryOracle& oracle)
{
    std::array<std::uint64_t, 4> coverage{};
    std::array<std::uint64_t, 2> slotCoverage{}, gradient{};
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
        else if (b[3] == 1 && b[2] >= 1 && b[2] <= 4 && b[2] == std::floor(b[2]))
        {
            const auto primitive = static_cast<unsigned>(b[2] - 1), slot = primitive == 1 || primitive == 2 ? 1u : 0u;
            ++coverage[primitive];
            ++slotCoverage[slot];
            gradient[slot] += std::abs(b[0]) >= .00002f || std::abs(b[1]) >= .00002f;
        }
        else
            failed = true;
        for (unsigned lane = 0; lane < 2; ++lane)
        {
            const float error = std::abs(a[lane] - b[lane]);
            maximum           = std::max(maximum, error);
            failed |= error >= .00002f;
        }
        mismatches += failed;
    }
    return { { "pixels", base::side * base::side },
             { "mismatchPixels", mismatches },
             { "gradientBound", .00002f },
             { "gradientMaxError", maximum },
             { "primitiveCoverage", json::array{ coverage[0], coverage[1], coverage[2], coverage[3] } },
             { "slotCoverage", json::array{ slotCoverage[0], slotCoverage[1] } },
             { "slotNonzeroGradient", json::array{ gradient[0], gradient[1] } },
             { "coplanarLastTrianglePixels", coverage[3] },
             { "primitiveOwner", "original-physical-index-triangle" } };
}
static json::object nativeRuns(raster::Files& files, const ImpostorGenerationSource& packet)
{
    json::array records;
    const auto& geometry = packet.simpleAttachment;
    const auto& runs     = packet.indexedAttachment.runs();
    for (unsigned at = 0; at < runs.size(); ++at)
    {
        const auto& original = runs[at];
        const auto& draw     = geometry.draws()[at];
        records.push_back(json::object{ { "run", at },
                                        { "originalFirstIndex", original.firstIndex },
                                        { "originalIndexCount", original.indexCount },
                                        { "originalTextureSlot", original.textureSlot },
                                        { "resource", draw.resource },
                                        { "revision", draw.revision },
                                        { "firstVertex", draw.firstVertex },
                                        { "vertexCount", draw.vertexCount },
                                        { "firstIndex", draw.firstIndex },
                                        { "indexCount", draw.indexCount },
                                        { "textureIndex", draw.textureIndex },
                                        { "textureResource", geometry.textures()[draw.textureIndex].resource },
                                        { "primitiveBase", draw.firstIndex / 3 + 1 },
                                        { "cutoff", packet.simpleAttachmentStates[at].minimumAlpha } });
    }
    return { { "runs", records },
             { "vertices", common::raw(files, "native-run-vertices.bin", geometry.vertices().data(),
                                       geometry.vertices().size() * sizeof(GrassVertex)) },
             { "indices", common::raw(files, "native-run-indices.bin", geometry.indices().data(),
                                      geometry.indices().size() * sizeof(std::uint32_t)) } };
}
static Case altered(Case result, unsigned which)
{
    if (which == 0)
        std::swap(result.palette[0], result.palette[1]);
    else if (which == 1 || which == 2)
        std::fill(result.selectors.begin(), result.selectors.end(), which - 1);
    else if (which == 3)
    {
        result.indices      = { 0, 1, 2, 7, 8, 9, 3, 4, 5, 5, 4, 6 };
        result.primitiveIds = { { 1, 4, 2, 3 } };
    }
    else if (which == 4)
    {
        result.indices      = { 0, 1, 2, 7, 8, 9 };
        result.primitiveIds = { { 1, 4, 0, 0 } };
    }
    else
        result.wrongSampler = true;
    return result;
}
static json::object run(raster::Files& files, base::Oracle& stock, IndexedOracle& indexed, material::GLMaterial& observer,
                        raster::NativeRaster& native, bool masked, unsigned mode,const std::filesystem::path& witnessDirectory,
                        const std::array<SkyTextureSnapshot,2>* capturedPalette=nullptr)
{
    auto       selected           = authored(masked, mode);
    if(capturedPalette) selected.palette=*capturedPalette;
    auto       caller             = selected;
    auto       packet             = indexed_batch_test::collect(caller);
    caller                        = {};
    std::string witnessDiagnostic;
    require(writeImpostorIndexedAttachmentWitness(witnessDirectory,"source",packet,&witnessDiagnostic),
            "save actual original and lowered source packet: "+witnessDiagnostic);
    const auto          inputs    = common::sourceInputs(files, packet);
    const auto          originals = tape(files, "original", packet.indexedAttachment.vertices(), packet.indexedAttachment.indices(),
                                         packet.indexedAttachment.selectors(), packet.indexedAttachment.faces(), packet.indexedAttachment.palette(),
                                         packet.indexedAttachment.pose(), packet.indexedAttachment.textureMatrix(), masked);
    const auto          lowered   = nativeRuns(files, packet);
    base::GlTargets     atlas(stock, true);
    const auto          original = render(stock, indexed, atlas, selected);
    const auto          bindings = indexed.bindings;
    const auto          glImage  = mask::reference(observer, atlas, original);
    auto                cache    = std::make_unique<NativeImpostorCache>();
    ImpostorCacheBudget budget;
    budget.maxEntries = budget.maxPending = 1;
    require(cache->create(native.device.Get(), native.queue.Get(), backend, budget) == S_OK,
            "actual cache owns portable indexed transaction");
    const auto               identity = packet.identity;
    const ImpostorCacheStamp stamp{ 1, 1, 1 };
    two::QueueGate           gate(native.device.Get(), native.queue.Get());
    const auto               submitted = cache->request(packet, stamp);
    if (FAILED(submitted))
        ExitProcess(2);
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
    require(submitted == S_OK && pending && cache->poll(&published, &discarded) == S_OK && published == 1 && !discarded &&
                cache->acquire(identity.avatar, identity.resource, stamp, image) == S_OK && image.valid() && image.geometry(),
            "one complete actual indexed cache generation is acquired only after retirement");
    require(image.indexedSourcePacket()!=nullptr &&
                writeImpostorIndexedAttachmentWitness(witnessDirectory,"retired",*image.indexedSourcePacket(),&witnessDiagnostic),
            "save actual immutable retired packet: "+witnessDiagnostic);
    std::array<float, 8> expectedCutoffs{};
    if (masked)
        std::fill_n(expectedCutoffs.begin(), 3, .375f);
    const auto actualCutoffs = image.alphaMaskAttachmentCutoffs();
    const auto expectedPolicy =
        !masked && mode == 1 ? ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1 : ImpostorSourceSamplingPolicy::CanonicalReference;
    const bool leaseMatches = image.simpleAttachmentDrawCount() == 1 && image.simpleAttachmentMeshRootCount() == 1 &&
                              image.simpleAttachmentMeshDrawCount() == 1 && image.simpleAttachmentMeshVertexCount() == 10 &&
                              image.simpleAttachmentMeshIndexCount() == 12 && image.simpleAttachmentNativeRunCount() == 3 &&
                              image.alphaMaskAttachmentDrawCount() == (masked ? 1u : 0u) &&
                              image.alphaMaskAttachmentNativeRunCount() == (masked ? 3u : 0u) &&
                              image.alphaMaskAttachmentDrawMask() == (masked ? 7u : 0u) &&
                              std::memcmp(expectedCutoffs.data(), actualCutoffs.data(), sizeof(expectedCutoffs)) == 0 &&
                              image.sourceYMirrored() == (masked || mode == 3) && image.sourceSamplingPolicy() == expectedPolicy &&
                              image.indexedAttachment().enabled() && image.indexedAttachment().valid();
    if (!leaseMatches)
    {
        json::array cutoffs;
        for (float value : actualCutoffs)
            cutoffs.push_back(value);
        const json::object diagnostic{ { "physicalAttachmentDraws", image.simpleAttachmentDrawCount() },
                                       { "nativeAttachmentRuns", image.simpleAttachmentNativeRunCount() },
                                       { "maskPhysicalDraws", image.alphaMaskAttachmentDrawCount() },
                                       { "maskNativeRuns", image.alphaMaskAttachmentNativeRunCount() },
                                       { "maskBits", image.alphaMaskAttachmentDrawMask() },
                                       { "cutoffs", cutoffs },
                                       { "meshRoots", image.simpleAttachmentMeshRootCount() },
                                       { "meshDraws", image.simpleAttachmentMeshDrawCount() },
                                       { "meshVertices", image.simpleAttachmentMeshVertexCount() },
                                       { "meshIndices", image.simpleAttachmentMeshIndexCount() },
                                       { "sourceYMirrored", image.sourceYMirrored() },
                                       { "sourceSamplingPolicy", impostorSourceSamplingPolicyName(image.sourceSamplingPolicy()) } };
        const auto         text = json::serialize(diagnostic);
        files.write("lease-metadata-failure.json", text.data(), text.size());
        std::cerr << text << '\n';
    }
    require(leaseMatches, "actual retired physical1/native3 identity, masks, topology and source sampling exact");
    const auto&    retired    = image.indexedAttachment();
    const auto     retained   = tape(files, "retired", retired.vertices(), retired.indices(), retired.selectors(), retired.faces(),
                                     retired.palette(), retired.pose(), retired.textureMatrix(), masked);
    const auto     actual     = common::image(two::readSource(native.device.Get(), native.queue.Get(), image));
    const auto     comparison = material::compare(glImage, actual);
    GeometryOracle geometry(indexed, atlas, selected);
    const auto     nativeGeometry = mesh::readGeometry(native.device.Get(), native.queue.Get(), image);
    const auto     metadata       = geometryComparison(nativeGeometry, geometry);
    auto           planar         = base::billboard(image);
    planar.state.cullEnabled      = false;
    base::GlTargets target(stock, false);
    target.bind();
    stock.terminalDraw(planar, atlas);
    const auto planarGL       = target.read();
    const auto planarNative   = base::consume(native.device.Get(), native.queue.Get(), consumerFrame({ planar }));
    auto       depth          = planar;
    depth.depthCamera         = source::camera(901);
    depth.modelViewProjection = source::multiply(depth.depthCamera.projection, depth.depthCamera.view);
    source::DepthOracle depthOracle(stock, geometry.texture);
    target.bind();
    depthOracle.draw(depth, atlas, source::camera(801));
    const auto                       depthGL = target.read();
    json::array                      controls;
    bool                             controlsPass = true;
    const std::array<const char*, 6> names{ { "paletteSwap", "allSelector0", "allSelector1", "stableGroupAAB", "dropMiddleRun",
                                              "wrongSampler" } };
    for (unsigned which = 0; which < names.size(); ++which)
    {
        const auto        wrong = altered(selected, which);
        const std::string name  = names[which];
        base::GlTargets   changedAtlas(stock, true), changedTarget(stock, false);
        const auto        changed         = mask::reference(observer, changedAtlas, render(stock, indexed, changedAtlas, wrong));
        const auto        changedBindings = indexed.bindings;
        GeometryOracle    changedGeometry(indexed, changedAtlas, wrong);
        changedTarget.bind();
        stock.terminalDraw(planar, changedAtlas);
        const auto          changedPlanar = changedTarget.read();
        source::DepthOracle changedDepthOracle(stock, changedGeometry.texture);
        changedTarget.bind();
        changedDepthOracle.draw(depth, changedAtlas, source::camera(801));
        const auto changedDepth     = changedTarget.read();
        const auto sourceDifference = mask::different(glImage, changed),
                   planarDifference = face::terminalDifferent(planarGL, changedPlanar),
                   depthDifference  = face::terminalDifferent(depthGL, changedDepth);
        controlsPass &= sourceDifference > 0 && planarDifference > 0 && depthDifference > 0;
        controls.push_back(json::object{
            { "name", name },
            { "GL", material::save(files, "control-" + name, changed) },
            { "differencePixels", sourceDifference },
            { "GLBindings", changedBindings },
            { "GLGeometry",
              common::raw(files, "control-" + name + "-geometry.f32", changedGeometry.owners.data(), sizeof(changedGeometry.owners)) },
            { "planar", json::object{ { "GL", material::save(files, "control-" + name + "-planar", common::image(changedPlanar)) },
                                      { "GLEmissive", common::raw(files, "control-" + name + "-planar-emissive.f32",
                                                                  changedPlanar.planes[3].data(), sizeof(changedPlanar.planes[3])) },
                                      { "differencePixels", planarDifference } } },
            { "depthConsumer", json::object{ { "GL", material::save(files, "control-" + name + "-depth", common::image(changedDepth)) },
                                             { "GLEmissive", common::raw(files, "control-" + name + "-depth-emissive.f32",
                                                                         changedDepth.planes[3].data(), sizeof(changedDepth.planes[3])) },
                                             { "differencePixels", depthDifference } } } });
    }
    const auto& coverage   = metadata.at("slotCoverage").as_array();
    const auto& gradient   = metadata.at("slotNonzeroGradient").as_array();
    const bool  sourcePass = depth_only_test::passed(comparison) && raster::integer(metadata.at("mismatchPixels")) == 0 &&
                            raster::integer(coverage[0]) && raster::integer(coverage[1]) && raster::integer(gradient[0]) &&
                            raster::integer(gradient[1]) && raster::integer(metadata.at("coplanarLastTrianglePixels")) && controlsPass;
    json::array cutoffValues;
    for (float value : actualCutoffs)
        cutoffValues.push_back(value);
    json::object measured{ { "schema", "firedodo-impostor-indexed-batch-case-v1" },
                           { "family", masked ? "MASK" : "SIMPLE" },
                           { "rasterMode", mode },
                           { "width", base::side },
                           { "height", base::side },
                           { "technicalStatus", sourcePass ? "pass" : "fail" },
                           { "backend", backend },
                           { "sourceFrame", 801 },
                           { "consumerFrame", 901 },
                           { "rootCount", 1 },
                           { "rootCookie", rootCookie },
                           { "physicalGLAttachmentDraws", 1 },
                           { "physicalAttachmentDraws", image.simpleAttachmentDrawCount() },
                           { "nativeAttachmentRuns", image.simpleAttachmentNativeRunCount() },
                           { "maskPhysicalDraws", image.alphaMaskAttachmentDrawCount() },
                           { "maskNativeRuns", image.alphaMaskAttachmentNativeRunCount() },
                           { "meshRoots", image.simpleAttachmentMeshRootCount() },
                           { "meshDraws", image.simpleAttachmentMeshDrawCount() },
                           { "meshVertices", image.simpleAttachmentMeshVertexCount() },
                           { "meshIndices", image.simpleAttachmentMeshIndexCount() },
                           { "sourceInputs", inputs },
                           { "batchInputs", originals },
                           { "retiredBatchInputs", retained },
                           { "nativeRunInputs", lowered },
                           { "GLBindings", bindings },
                           { "sourceYMirrored", image.sourceYMirrored() },
                           { "sourceSamplingPolicy", impostorSourceSamplingPolicyName(image.sourceSamplingPolicy()) },
                           { "retiredAttachmentMask",
                             json::object{ { "drawMask", image.alphaMaskAttachmentDrawMask() }, { "cutoffs", cutoffValues } } },
                           { "GLIndexed", material::save(files, "gl-indexed", glImage) },
                           { "native", material::save(files, "native", actual) },
                           { "comparison", comparison },
                           { "GLGeometry", common::raw(files, "gl-geometry.f32", geometry.owners.data(), sizeof(geometry.owners)) },
                           { "nativeGeometry", common::raw(files, "native-geometry.f32", nativeGeometry.data(), sizeof(nativeGeometry)) },
                           { "geometryComparison", metadata },
                           { "controls", controls },
                           { "pendingBlocked", pending },
                           { "callerSourceExpiredBeforeRetirement", true },
                           { "sourceFixtureCallerDestroyedBeforeRequest", true },
                           { "cacheClosedBeforeFinalConsumer", false },
                           { "liveViewerIndexedAdmission", false },
                           { "portableTransactionOnly", true } };
    auto         text = json::serialize(measured);
    files.write("source-stage.json", text.data(), text.size());
    measured["sourceStage"] =
        material::proof("source-stage.json", vertex::read(files.directory / L"source-stage.json", 2u * 1024u * 1024u));
    auto finalFrame = consumerFrame({ depth });
    image           = {};
    planar.image    = {};
    depth.image     = {};
    require(cache->close() == S_OK, "indexed cache closes while final consumer retains sole immutable lease");
    cache.reset();
    const auto depthNative                     = base::consume(native.device.Get(), native.queue.Get(), std::move(finalFrame), true);
    measured["cacheClosedBeforeFinalConsumer"] = true;
    measured["planar"]                         = mask::terminal(files, "planar", planarGL, planarNative);
    measured["depthConsumer"]                  = mask::terminal(files, "depth", depthGL, depthNative);
    text                                       = json::serialize(measured);
    files.write("consumers-stage.json", text.data(), text.size());
    measured["consumersStage"] =
        material::proof("consumers-stage.json", vertex::read(files.directory / L"consumers-stage.json", 2u * 1024u * 1024u));
    bool terminalPass = true;
    for (const char* field : { "planar", "depthConsumer" })
    {
        auto& terminal     = measured[field].as_object();
        terminal["status"] = terminal["comparison"].as_object()["status"];
        terminalPass &= terminal["status"].as_string() == "pass";
    }
    measured["technicalStatus"] = sourcePass && terminalPass ? "pass" : "fail";
    return measured;
}
static json::object sourceClosure(raster::Files& files)
{
    auto                                       result = face::sourceClosure(files);
    std::function<void(std::filesystem::path)> retain;
    retain = [&](std::filesystem::path path)
    {
        path                = std::filesystem::absolute(path).lexically_normal();
        const auto relative = std::filesystem::relative(path, std::filesystem::current_path());
        require(relative.native().find(L"..") != 0, "new indexed source closure remains repository-local");
        const auto key = relative.generic_u8string();
        if (result.find(key) != result.end())
            return;
        const auto data = vertex::read(path, 4u * 1024u * 1024u);
        result[key] =
            common::raw(files, "source" + std::to_string(result.size() + 1) + "-" + path.filename().u8string(), data.data(), data.size());
        std::istringstream stream(std::string(data.begin(), data.end()));
        std::string        line;
        while (std::getline(stream, line))
        {
            const auto include = line.find("#include");
            if (include == std::string::npos)
                continue;
            const auto first = line.find('"', include + 8);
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
    retain("indra/newview/tests/firedodo_native_impostor_indexed_batch_test.cpp");
    retain("scripts/test_native_impostor_indexed_batch.ps1");
    retain("indra/newview/app_settings/shaders/class1/deferred/diffuseIndexedF.glsl");
    return result;
}
using CapturedPaletteFactory=std::function<bool(bool,unsigned,std::array<SkyTextureSnapshot,2>&)>;
static void gpu(const std::filesystem::path& output,const CapturedPaletteFactory& capturePalette={})
{
    raster::Files files(output);
    files.complete              = true;
    const auto witnessRoot=output.parent_path()/(output.filename().u8string()+"-indexed-witness");
    require(std::filesystem::create_directory(witnessRoot),"separate paired witness output is create-only");
    const auto        artifacts = sourceClosure(files);
    vertex::GLContext context;
    vertex::GLReplay  identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL, nullptr);
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle         stock;
    mask::StockPrograms  images(stock);
    IndexedOracle        indexed(stock, images);
    material::GLMaterial observer(stock);
    raster::NativeRaster native(identity.luid);
    helpers::retainedDebug = native.info;
    material::status(native.info->SetMessageCountLimit(100000), "retain complete unfiltered indexed native diagnostics");
    legacy_ssr_test::info = alpha_ssr_test::info = pbr_spatial_test::info = mesh_spatial_test::info = native.info.Get();
    mesh_spatial_test::diagnosticDevice                                                             = native.device.Get();
    mesh_spatial_test::diagnosticQueue                                                              = native.queue.Get();
    json::array cases;
    unsigned    failures = 0;
    for (bool masked : { false, true })
        for (unsigned mode : { 1u, 3u })
        {
            const auto    name = std::string(masked ? "mask" : "simple") + "-one-indexed-batch-mode" + std::to_string(mode);
            raster::Files caseFiles(output / name);
            caseFiles.complete  = true;
            const auto witnessDirectory=witnessRoot/name;
            require(std::filesystem::create_directory(witnessDirectory),"new witness case directory never overwrites evidence");
            std::array<SkyTextureSnapshot,2> capturedPalette;
            if(capturePalette) require(capturePalette(masked,mode,capturedPalette),"optional actual-reader palette capture succeeds atomically");
            const auto measured = run(caseFiles, stock, indexed, observer, native, masked, mode,witnessDirectory,
                                      capturePalette?&capturedPalette:nullptr);
            failures += measured.at("technicalStatus").as_string() != "pass";
            const auto text = json::serialize(measured);
            caseFiles.write("report.json", text.data(), text.size());
            cases.push_back(json::object{
                { "name", name },
                { "report", material::proof(name + "/report.json", vertex::read(output / name / "report.json", 2u * 1024u * 1024u)) } });
            std::cout << "MEASURE indexed batch " << name << ' ' << measured.at("technicalStatus").as_string() << '\n';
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
        { "schema", "firedodo-impostor-indexed-batch-gpu-v1" },
        { "technicalStatus", passed ? "pass" : "fail" },
        { "caseCount", 4 },
        { "cases", cases },
        { "numericalFailures", failures },
        { "sourceArtifacts", artifacts },
        { "portableIndexedTransaction", true },
        { "liveViewerIndexedAdmission", false },
        { "liveCapture", false },
        { "sourceParityAccepted", false },
        { "fullSceneParityStatus", "not-measured" },
        { "productionIntegration", true },
        { "physicalDrawTextureLimit", 2 },
        { "physicalAttachmentDrawsPerCase", 1 },
        { "nativeAttachmentRunsPerCase", 3 },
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
    require(passed, "portable indexed source preserves all original numerical bounds and decisive order/selection/sampler controls");
    std::cout << "PASS: portable indexed attachment GPU cases=4 actualCacheGenerations=4 consumerPairs=8 physicalGLDraws=4 nativeRuns=12\n";
}
} // namespace indexed_batch_test
