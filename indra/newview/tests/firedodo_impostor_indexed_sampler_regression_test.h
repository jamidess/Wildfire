// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace indexed_sampler_test
{
namespace original = indexed_batch_test;
namespace json = boost::json;
namespace vertex = vertex_replay;
namespace raster = raster_replay;
namespace material = material_replay;
namespace common = orientation_test;
using namespace firedodo_native;
using mask_attachment_test::require;
inline constexpr std::array<unsigned, 3> units{{7, 3, 13}};
inline constexpr std::array<GLenum, 8> packNames{{GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS,
                                                  GL_PACK_SKIP_PIXELS, GL_PACK_SWAP_BYTES, GL_PACK_LSB_FIRST,
                                                  GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES}};
inline constexpr std::array<GLenum, 8> unpackNames{{GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS,
                                                    GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SWAP_BYTES, GL_UNPACK_LSB_FIRST,
                                                    GL_UNPACK_IMAGE_HEIGHT, GL_UNPACK_SKIP_IMAGES}};
template <class Values> json::array array(const Values &values)
{
    json::array result;
    for (auto value : values)
        result.push_back(value);
    return result;
}
struct Api
{
    inline static PFNGLGETTEXTUREIMAGEPROC imageEntry = nullptr;
    inline static unsigned imageReads = 0;
    static void APIENTRY readImage(GLuint image, GLint level, GLenum format, GLenum type, GLsizei size, void *data)
    {
        ++imageReads;
        imageEntry(image, level, format, type, size, data);
    }
    PFNGLGETTEXTUREIMAGEPROC glGetTextureImage = &readImage;
    PFNGLGETTEXTUREPARAMETERIVPROC glGetTextureParameteriv =
        vertex::entry<PFNGLGETTEXTUREPARAMETERIVPROC>("glGetTextureParameteriv");
    PFNGLGETTEXTUREPARAMETERFVPROC glGetTextureParameterfv =
        vertex::entry<PFNGLGETTEXTUREPARAMETERFVPROC>("glGetTextureParameterfv");
    PFNGLGETTEXTURELEVELPARAMETERIVPROC glGetTextureLevelParameteriv =
        vertex::entry<PFNGLGETTEXTURELEVELPARAMETERIVPROC>("glGetTextureLevelParameteriv");
    PFNGLGETSAMPLERPARAMETERIVPROC glGetSamplerParameteriv =
        vertex::entry<PFNGLGETSAMPLERPARAMETERIVPROC>("glGetSamplerParameteriv");
    PFNGLGETSAMPLERPARAMETERFVPROC glGetSamplerParameterfv =
        vertex::entry<PFNGLGETSAMPLERPARAMETERFVPROC>("glGetSamplerParameterfv");
    PFNGLBINDBUFFERPROC glBindBuffer = vertex::entry<PFNGLBINDBUFFERPROC>("glBindBuffer");
    decltype(&::glGetError) glGetError = &::glGetError;
    Api()
    {
        imageEntry = vertex::entry<PFNGLGETTEXTUREIMAGEPROC>("glGetTextureImage");
    }
};
inline auto activeTexture()
{
    return vertex::entry<PFNGLACTIVETEXTUREPROC>("glActiveTexture");
}
inline auto bindSampler()
{
    return vertex::entry<PFNGLBINDSAMPLERPROC>("glBindSampler");
}
struct State
{
    GLint active = 0, packBuffer = 0, unpackBuffer = 0;
    std::array<GLint, 8> pack{}, unpack{};
    std::array<GLint, 3> textures{}, samplers{};
    static State observe()
    {
        State value;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &value.active);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &value.packBuffer);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &value.unpackBuffer);
        for (unsigned at = 0; at < 8; ++at)
        {
            glGetIntegerv(packNames[at], &value.pack[at]);
            glGetIntegerv(unpackNames[at], &value.unpack[at]);
        }
        for (unsigned at = 0; at < 3; ++at)
        {
            activeTexture()(GL_TEXTURE0 + units[at]);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &value.textures[at]);
            glGetIntegerv(GL_SAMPLER_BINDING, &value.samplers[at]);
        }
        activeTexture()(static_cast<GLenum>(value.active));
        return value;
    }
    void restore() const
    {
        const auto bind = vertex::entry<PFNGLBINDBUFFERPROC>("glBindBuffer");
        bind(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(packBuffer));
        bind(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(unpackBuffer));
        for (unsigned at = 0; at < 8; ++at)
        {
            glPixelStorei(packNames[at], pack[at]);
            glPixelStorei(unpackNames[at], unpack[at]);
        }
        for (unsigned at = 0; at < 3; ++at)
        {
            activeTexture()(GL_TEXTURE0 + units[at]);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textures[at]));
            bindSampler()(units[at], static_cast<GLuint>(samplers[at]));
        }
        activeTexture()(static_cast<GLenum>(active));
    }
    bool operator==(const State &other) const
    {
        return active == other.active && packBuffer == other.packBuffer && unpackBuffer == other.unpackBuffer &&
               pack == other.pack && unpack == other.unpack && textures == other.textures && samplers == other.samplers;
    }
    json::object report() const
    {
        return {{"activeTexture", active},     {"packBuffer", packBuffer},   {"unpackBuffer", unpackBuffer},
                {"pack", array(pack)},         {"unpack", array(unpack)},    {"units", array(units)},
                {"textures", array(textures)}, {"samplers", array(samplers)}};
    }
};
inline bool textureEqual(const SkyTextureSnapshot &left, const SkyTextureSnapshot &right)
{
    if (left.resource != right.resource || left.revision != right.revision || left.role != right.role ||
        left.format != right.format || left.u != right.u || left.v != right.v || left.filter != right.filter ||
        left.lastMip != right.lastMip || left.mips.size() != right.mips.size())
        return false;
    for (std::size_t at = 0; at < left.mips.size(); ++at)
        if (left.mips[at].width != right.mips[at].width || left.mips[at].height != right.mips[at].height ||
            left.mips[at].bytes != right.mips[at].bytes)
            return false;
    return true;
}
inline json::object snapshot(raster::Files &files, const std::string &stem, const SkyTextureSnapshot &value)
{
    json::array mips;
    for (std::size_t at = 0; at < value.mips.size(); ++at)
    {
        const auto &mip = value.mips[at];
        mips.push_back(json::object{{"width", mip.width},
                                    {"height", mip.height},
                                    {"pixels", common::raw(files, stem + "-mip" + std::to_string(at) + ".bin",
                                                           mip.bytes.data(), mip.bytes.size())}});
    }
    return {{"resource", value.resource},
            {"revision", value.revision},
            {"role", static_cast<unsigned>(value.role)},
            {"format", static_cast<unsigned>(value.format)},
            {"u", static_cast<unsigned>(value.u)},
            {"v", static_cast<unsigned>(value.v)},
            {"filter", static_cast<unsigned>(value.filter)},
            {"lastMipPresent", value.lastMip.has_value()},
            {"lastMip", value.lastMip.value_or(0u)},
            {"mips", mips}};
}
inline json::object sampling(const ImpostorIndexedTextureSampling &value)
{
    json::array mips;
    for (const auto &mip : value.mips)
        mips.push_back(
            json::object{{"level", mip.level}, {"width", mip.width}, {"height", mip.height}, {"bytes", mip.bytes}});
    return {{"minFilter", value.minFilter},
            {"magFilter", value.magFilter},
            {"baseLevel", value.baseLevel},
            {"lastLevel", value.lastLevel},
            {"format", static_cast<unsigned>(value.format)},
            {"u", static_cast<unsigned>(value.u)},
            {"v", static_cast<unsigned>(value.v)},
            {"filter", static_cast<unsigned>(value.filter)},
            {"swizzle", array(value.swizzle)},
            {"lastMip", value.lastMip},
            {"totalBytes", value.totalBytes},
            {"mips", mips}};
}
inline json::object samplerState(Api &api, GLuint name)
{
    const auto integer = [&](GLenum field) {
        GLint value = 0;
        api.glGetSamplerParameteriv(name, field, &value);
        return value;
    };
    const auto real = [&](GLenum field) {
        GLfloat value = 0;
        api.glGetSamplerParameterfv(name, field, &value);
        return value;
    };
    return {{"minFilter", integer(GL_TEXTURE_MIN_FILTER)},
            {"magFilter", integer(GL_TEXTURE_MAG_FILTER)},
            {"wrapU", integer(GL_TEXTURE_WRAP_S)},
            {"wrapV", integer(GL_TEXTURE_WRAP_T)},
            {"compareMode", integer(GL_TEXTURE_COMPARE_MODE)},
            {"lodBias", real(GL_TEXTURE_LOD_BIAS)},
            {"minLod", real(GL_TEXTURE_MIN_LOD)},
            {"maxLod", real(GL_TEXTURE_MAX_LOD)},
            {"anisotropy", real(0x84FE)}};
}
inline json::object textureState(Api &api, GLuint name)
{
    const auto integer = [&](GLenum field) {
        GLint value = 0;
        api.glGetTextureParameteriv(name, field, &value);
        return value;
    };
    return {{"minFilter", integer(GL_TEXTURE_MIN_FILTER)}, {"magFilter", integer(GL_TEXTURE_MAG_FILTER)},
            {"wrapU", integer(GL_TEXTURE_WRAP_S)},         {"wrapV", integer(GL_TEXTURE_WRAP_T)},
            {"baseLevel", integer(GL_TEXTURE_BASE_LEVEL)}, {"lastLevel", integer(GL_TEXTURE_MAX_LEVEL)}};
}
inline void samplerDefaults(GLuint name, const SkyTextureSnapshot &image)
{
    const auto set = vertex::entry<PFNGLSAMPLERPARAMETERIPROC>("glSamplerParameteri");
    const auto real = vertex::entry<PFNGLSAMPLERPARAMETERFPROC>("glSamplerParameterf");
    const auto wrap = [](SkyTextureWrap value) {
        return value == SkyTextureWrap::Repeat   ? GL_REPEAT
               : value == SkyTextureWrap::Mirror ? GL_MIRRORED_REPEAT
                                                 : GL_CLAMP_TO_EDGE;
    };
    set(name, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    set(name, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    set(name, GL_TEXTURE_WRAP_S, wrap(image.u));
    set(name, GL_TEXTURE_WRAP_T, wrap(image.v));
    set(name, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    real(name, GL_TEXTURE_LOD_BIAS, 0);
    real(name, GL_TEXTURE_MIN_LOD, -1000);
    real(name, GL_TEXTURE_MAX_LOD, 1000);
    real(name, 0x84FE, 1);
}
struct Objects
{
    State outer = State::observe();
    std::array<GLuint, 3> textures{}, samplers{};
    GLuint pack = 0;
    bool restored = false;
    ~Objects()
    {
        restore();
    }
    void restore()
    {
        if (restored)
            return;
        outer.restore();
        if (pack)
            vertex::entry<PFNGLDELETEBUFFERSPROC>("glDeleteBuffers")(1, &pack);
        glDeleteTextures(3, textures.data());
        vertex::entry<PFNGLDELETESAMPLERSPROC>("glDeleteSamplers")(3, samplers.data());
        restored = true;
    }
};
inline bool anisotropyAvailable()
{
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    const auto getString = vertex::entry<PFNGLGETSTRINGIPROC>("glGetStringi");
    for (GLint at = 0; at < count; ++at)
    {
        const auto *value = reinterpret_cast<const char *>(getString(GL_EXTENSIONS, static_cast<GLuint>(at)));
        if (value && (std::strcmp(value, "GL_EXT_texture_filter_anisotropic") == 0 ||
                      std::strcmp(value, "GL_ARB_texture_filter_anisotropic") == 0))
            return true;
    }
    return false;
}
inline json::object capture(raster::Files &files, bool masked, unsigned mode, std::array<SkyTextureSnapshot, 2> &output,
                            const std::array<SkyTextureSnapshot, 2> *authoredPalette = nullptr,bool ordinaryDiffuse=false)
{
    auto authored = original::authored(masked, mode);
    if (authoredPalette)
        authored.palette = *authoredPalette;
    require(anisotropyAvailable(), "bounded sampler GPU matrix requires real anisotropy support for negative control");
    GLfloat maximum = 0;
    glGetFloatv(0x84FF, &maximum);
    require(maximum >= 2, "anisotropy2 is a legal actual sampler state");
    Api api;
    const auto reader=[&](GLuint image,GLuint sampler,std::uint64_t identity,SkyTextureSnapshot& selected,
                          std::string* diagnostic,std::array<GLint,4>* swizzle=nullptr,
                          std::uint64_t budget=SkyTextureSnapshot::maxBytes) {
        return ordinaryDiffuse?captureImpostorDiffuseAttachmentTexture2D(api,image,sampler,true,SkyTextureRole::Environment,
                    identity,selected,diagnostic,swizzle,budget):
            captureImpostorIndexedTexture2D(api,image,sampler,true,SkyTextureRole::Environment,
                    identity,selected,diagnostic,swizzle,budget);
    };
    Objects objects;
    glGenTextures(3, objects.textures.data());
    vertex::entry<PFNGLGENSAMPLERSPROC>("glGenSamplers")(3, objects.samplers.data());
    api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    for (unsigned at = 0; at < 8; ++at)
        glPixelStorei(unpackNames[at], at == 0 ? 1 : 0);
    for (unsigned at = 0; at < 3; ++at)
    {
        activeTexture()(GL_TEXTURE0 + units[at]);
        glBindTexture(GL_TEXTURE_2D, objects.textures[at]);
        const auto &image = authored.palette[at < 2 ? at : 0];
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 4, 4, 0, GL_RGBA, GL_FLOAT, image.mips[0].bytes.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        samplerDefaults(objects.samplers[at], image);
        bindSampler()(units[at], objects.samplers[at]);
    }
    api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(objects.outer.unpackBuffer));
    for (unsigned at = 0; at < 8; ++at)
        glPixelStorei(unpackNames[at], objects.outer.unpack[at]);
    vertex::entry<PFNGLGENBUFFERSPROC>("glGenBuffers")(1, &objects.pack);
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER, objects.pack);
    vertex::entry<PFNGLBUFFERDATAPROC>("glBufferData")(GL_PIXEL_PACK_BUFFER, 512, nullptr, GL_STATIC_DRAW);
    const std::array<GLint, 8> hostilePack{{8, 19, 3, 2, 1, 1, 7, 5}};
    for (unsigned at = 0; at < 8; ++at)
        glPixelStorei(packNames[at], hostilePack[at]);
    activeTexture()(GL_TEXTURE0 + units[2]);
    require(glGetError() == GL_NO_ERROR, "valid real texture/sampler/PBO setup has no driver errors");
    json::array records;
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        const auto textureName = objects.textures[slot], samplerName = objects.samplers[slot];
        const auto before = State::observe();
        std::string diagnostic;
        std::array<GLint, 4> swizzle{};
        ImpostorIndexedTextureSampling metadata;
        require(queryImpostorIndexedTextureSampling(api, textureName, samplerName, true, metadata, &diagnostic),
                "actual effective sampler metadata accepted");
        Api::imageReads = 0;
        const auto result =
            reader(textureName, samplerName,authored.palette[slot].resource, output[slot], &diagnostic, &swizzle, 256);
        const auto positiveReads = Api::imageReads;
        const auto after = State::observe();
        require(result == SkyTextureCheck::Ready && positiveReads == 1 && before == after &&
                    textureEqual(output[slot], authored.palette[slot]) &&
                    swizzle == std::array<GLint, 4>{{GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA}} &&
                    impostorIndexedTextureSamplingMatches(api, textureName, samplerName, true, output[slot]),
                "actual reader owns exact original image and effective sampler while restoring every observed "
                "binding/pack word");
        const auto originalTextureState = textureState(api, textureName),
                   originalSamplerState = samplerState(api, samplerName);
        SkyTextureSnapshot generic = output[slot];
        Api::imageReads = 0;
        const auto genericBefore = State::observe();
        const auto genericResult = captureSkyTexture2D(api, textureName, samplerName, true, SkyTextureRole::Environment,
                                                       authored.palette[slot].resource, generic);
        const auto genericAfter = State::observe();
        require(genericResult == SkyTextureCheck::Unsupported && generic.mips.empty() && !generic.resource &&
                    Api::imageReads == 0 && genericBefore == genericAfter,
                "generic reader still refuses every nonzero sampler before pixels");
        const auto set = vertex::entry<PFNGLSAMPLERPARAMETERIPROC>("glSamplerParameteri");
        const auto real = vertex::entry<PFNGLSAMPLERPARAMETERFPROC>("glSamplerParameterf");
        set(samplerName, GL_TEXTURE_WRAP_S, output[slot].u == SkyTextureWrap::Clamp ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        const auto mutationBefore = State::observe();
        SkyTextureSnapshot changed;
        const bool changedMatches =
            impostorIndexedTextureSamplingMatches(api, textureName, samplerName, true, output[slot]);
        Api::imageReads = 0;
        const auto mutationResult =
            reader(textureName, samplerName,authored.palette[slot].resource, changed, &diagnostic);
        const auto mutationReads = Api::imageReads;
        const auto mutationAfter = State::observe();
        require(!changedMatches && mutationResult == SkyTextureCheck::Ready && mutationReads == 1 &&
                    mutationBefore == mutationAfter && changed.resource == output[slot].resource &&
                    changed.revision != output[slot].revision && changed.mips[0].bytes == output[slot].mips[0].bytes,
                "same-name supported sampler change invalidates frozen metadata and changes content revision without "
                "changing pixels");
        const auto mutationSamplerState = samplerState(api, samplerName);
        samplerDefaults(samplerName, output[slot]);
        require(impostorIndexedTextureSamplingMatches(api, textureName, samplerName, true, output[slot]),
                "restoring same object sampler state restores metadata match");
        json::array controls;
        const std::array<const char *, 8> names{{"comparison", "border-wrap", "mixed-filter", "lod-bias", "minimum-lod",
                                                 "maximum-lod", "anisotropy", "readback-budget"}};
        for (unsigned control = 0; control < names.size(); ++control)
        {
            samplerDefaults(samplerName, output[slot]);
            if (control == 0)
                set(samplerName, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            else if (control == 1)
                set(samplerName, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
            else if (control == 2)
                set(samplerName, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            else if (control == 3)
                real(samplerName, GL_TEXTURE_LOD_BIAS, .25f);
            else if (control == 4)
                real(samplerName, GL_TEXTURE_MIN_LOD, .25f);
            else if (control == 5)
                real(samplerName, GL_TEXTURE_MAX_LOD, 12.f);
            else if (control == 6)
                real(samplerName, 0x84FE, 2.f);
            const auto controlBefore = State::observe();
            const auto observedSampler = samplerState(api, samplerName);
            ImpostorIndexedTextureSampling refusedMetadata;
            const bool query =
                queryImpostorIndexedTextureSampling(api, textureName, samplerName, true, refusedMetadata);
            const bool matches =
                impostorIndexedTextureSamplingMatches(api, textureName, samplerName, true, output[slot]);
            SkyTextureSnapshot refused = output[slot];
            Api::imageReads = 0;
            const auto rejected = reader(
                textureName, samplerName, authored.palette[slot].resource,
                refused, &diagnostic, nullptr, control == 7 ? 255u : 256u);
            const auto reads = Api::imageReads;
            const auto controlAfter = State::observe();
            require(rejected == (control == 7 ? SkyTextureCheck::Limit : SkyTextureCheck::Unsupported) &&
                        query == (control == 7) && matches == (control == 7) && refused.mips.empty() &&
                        !refused.resource && !reads && controlBefore == controlAfter && glGetError() == GL_NO_ERROR,
                    "valid unsupported sampling or insufficient budget fails closed before pixels without any GL-state "
                    "mutation/error");
            controls.push_back(json::object{{"name", names[control]},
                                            {"queryAccepted", query},
                                            {"metadataMatches", matches},
                                            {"result", static_cast<unsigned>(rejected)},
                                            {"pixelReads", reads},
                                            {"outputEmpty", refused.mips.empty() && !refused.resource},
                                            {"samplerState", observedSampler},
                                            {"beforeState", controlBefore.report()},
                                            {"afterState", controlAfter.report()}});
        }
        samplerDefaults(samplerName, output[slot]);
        records.push_back(json::object{
            {"slot", slot},
            {"unit", units[slot]},
            {"textureObject", textureName},
            {"samplerObject", samplerName},
            {"textureState", originalTextureState},
            {"samplerState", originalSamplerState},
            {"sampling", sampling(metadata)},
            {"result", static_cast<unsigned>(result)},
            {"pixelReads", positiveReads},
            {"swizzle", array(swizzle)},
            {"captured", snapshot(files, "slot" + std::to_string(slot) + "-captured", output[slot])},
            {"beforeState", before.report()},
            {"afterState", after.report()},
            {"genericResult", static_cast<unsigned>(genericResult)},
            {"genericPixelReads", 0},
            {"genericOutputEmpty", true},
            {"genericBeforeState", genericBefore.report()},
            {"genericAfterState", genericAfter.report()},
            {"sameNameMutation",
             json::object{{"metadataMatches", changedMatches},
                          {"result", static_cast<unsigned>(mutationResult)},
                          {"pixelReads", mutationReads},
                          {"samplerState", mutationSamplerState},
                          {"beforeState", mutationBefore.report()},
                          {"afterState", mutationAfter.report()},
                          {"captured", snapshot(files, "slot" + std::to_string(slot) + "-mutated", changed)},
                          {"restoredMatches", true}}},
            {"controls", controls}});
        if(ordinaryDiffuse) {
            const auto originalState=State::observe();
            const GLuint alternateSampler=objects.samplers[2];
            require(alternateSampler!=samplerName,"same image control uses a different actual sampler object");
            samplerDefaults(alternateSampler,output[slot]);
            set(alternateSampler,GL_TEXTURE_WRAP_S,output[slot].u==SkyTextureWrap::Clamp?GL_REPEAT:GL_CLAMP_TO_EDGE);
            bindSampler()(units[slot],alternateSampler);
            const auto alternateState=State::observe();
            const auto effectiveState=samplerState(api,alternateSampler);
            const bool originalMatches=impostorIndexedTextureSamplingMatches(api,textureName,samplerName,true,output[slot]);
            const bool alternateMatches=impostorIndexedTextureSamplingMatches(api,textureName,alternateSampler,true,output[slot]);
            SkyTextureSnapshot alternate;
            Api::imageReads=0;
            const auto alternateResult=reader(textureName,alternateSampler,authored.palette[slot].resource+1000000u,
                alternate,&diagnostic);
            const auto alternateReads=Api::imageReads;
            const auto afterAlternate=State::observe();
            bindSampler()(units[slot],samplerName);
            samplerDefaults(alternateSampler,authored.palette[0]);
            const auto restoredState=State::observe();
            require(originalMatches && !alternateMatches && alternateResult==SkyTextureCheck::Ready && alternateReads==1 &&
                alternateState==afterAlternate && originalState==restoredState && alternate.resource!=output[slot].resource &&
                alternate.revision!=output[slot].revision && alternate.mips[0].bytes==output[slot].mips[0].bytes &&
                glGetError()==GL_NO_ERROR,"same actual image owns independent sampler interpretations and material identities");
            records.back().as_object()["sameImageDifferentSampler"]=json::object{
                {"textureObject",textureName},{"originalSamplerObject",samplerName},{"alternateSamplerObject",alternateSampler},
                {"unit",units[slot]},{"originalMetadataMatches",originalMatches},{"alternateMetadataMatches",alternateMatches},
                {"result",static_cast<unsigned>(alternateResult)},{"pixelReads",alternateReads},
                {"samplerState",effectiveState},{"originalState",originalState.report()},{"beforeState",alternateState.report()},
                {"afterState",afterAlternate.report()},{"restoredState",restoredState.report()},
                {"captured",snapshot(files,"slot"+std::to_string(slot)+"-sharedSampler",alternate)}};
        }
    }
    const auto outerBefore = objects.outer;
    objects.restore();
    const auto outerAfter = State::observe();
    require(outerBefore == outerAfter && glGetError() == GL_NO_ERROR,
            "complete capture fixture restores outer GL state before original rendering");
    return {{"schema", "firedodo-indexed-sampler-capture-case-v1"},
            {"family", masked ? "MASK" : "SIMPLE"},
            {"rasterMode", mode},
            {"technicalStatus", "pass"},
            {"hasAnisotropy", true},
            {"maximumAnisotropy", maximum},
            {"slots", records},
            {"outerBeforeState", outerBefore.report()},
            {"outerAfterState", outerAfter.report()},
            {"liveViewerParityMeasured", false},
            {"GLImageImports", 0}};
}
inline json::object sourceClosure(raster::Files &files,
                                  const char *primary = "indra/newview/tests/firedodo_native_impostor_indexed_sampler_test.cpp",
                                  const char *wrapper = "scripts/test_native_impostor_indexed_sampler.ps1")
{
    json::object result;
    std::function<void(std::filesystem::path)> retain;
    retain = [&](std::filesystem::path path) {
        path = std::filesystem::absolute(path).lexically_normal();
        const auto relative = std::filesystem::relative(path, std::filesystem::current_path());
        require(relative.native().find(L"..") != 0, "sampler fixture source closure stays repository-local");
        const auto key = relative.generic_u8string();
        if (result.find(key) != result.end())
            return;
        const auto bytes = vertex::read(path, 4u * 1024u * 1024u);
        result[key] =
            common::raw(files, "source" + std::to_string(result.size() + 1) + "-" + path.filename().u8string(),
                        bytes.data(), bytes.size());
        std::istringstream lines(std::string(bytes.begin(), bytes.end()));
        std::string line;
        while (std::getline(lines, line))
        {
            const auto start = line.find("#include");
            if (start == std::string::npos)
                continue;
            const auto first = line.find('"', start + 8);
            if (first == std::string::npos)
                continue;
            const auto last = line.find('"', first + 1);
            if (last == std::string::npos)
                continue;
            const auto included =
                path.parent_path() / std::filesystem::u8path(line.substr(first + 1, last - first - 1));
            if (std::filesystem::exists(included))
                retain(included);
        }
    };
    retain(primary);
    retain(wrapper);
    return result;
}
inline void cpu()
{
    unsigned checks = 0;
    for (bool masked : {false, true})
        for (unsigned mode : {1u, 3u})
        {
            const auto authored = original::authored(masked, mode);
            for (unsigned slot = 0; slot < 2; ++slot)
            {
                require(textureEqual(authored.palette[slot], authored.palette[slot]),
                        "exact reader palette equality accepts original");
                ++checks;
                auto changed = authored.palette[slot];
                changed.revision ^= 1;
                require(!textureEqual(authored.palette[slot], changed),
                        "palette revision is owned material interpretation");
                ++checks;
                changed = authored.palette[slot];
                changed.filter = SkyTextureFilter::Linear;
                require(!textureEqual(authored.palette[slot], changed),
                        "effective sampler filter cannot alias same pixels");
                ++checks;
            }
        }
    std::cout << "PASS indexed sampler harness CPU " << checks << " checks devices=0 GLContexts=0\n";
}
inline void gpu(const std::filesystem::path &output)
{
    const auto captureRoot = output.parent_path() / (output.filename().u8string() + "-sampler-capture");
    raster::Files captures(captureRoot);
    captures.complete = true;
    const auto sources = sourceClosure(captures);
    json::array cases;
    original::gpu(output, [&](bool masked, unsigned mode, std::array<SkyTextureSnapshot, 2> &palette) {
        const auto name = std::string(masked ? "mask" : "simple") + "-one-indexed-batch-mode" + std::to_string(mode);
        raster::Files files(captureRoot / name);
        files.complete = true;
        const auto record = capture(files, masked, mode, palette);
        const auto text = json::serialize(record);
        files.write("report.json", text.data(), text.size());
        cases.push_back(json::object{
            {"name", name},
            {"report", material::proof(name + "/report.json",
                                       vertex::read(captureRoot / name / "report.json", 2u * 1024u * 1024u))}});
        return true;
    });
    const json::object report{
        {"schema", "firedodo-indexed-sampler-capture-gpu-v1"},
        {"technicalStatus", "pass"},
        {"caseCount", 4},
        {"cases", cases},
        {"primaryReport", material::proof("report.json", vertex::read(output / "report.json", 2u * 1024u * 1024u))},
        {"sourceArtifacts", sources},
        {"actualReaderPaletteInjection", true},
        {"originalImageCasesAndBoundsUnchanged", true},
        {"liveViewerParityMeasured", false},
        {"fullSceneParityStatus", "not-measured"},
        {"GLImageImports", 0}};
    const auto text = json::serialize(report);
    captures.write("report.json", text.data(), text.size());
}
} // namespace indexed_sampler_test
