// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Opt-in CPU evidence at TE publication and draw registration; no GPU/pixel proof.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifdef FIREDODO_LEGACY_CAPTURE_CONTRACT
#include "linden_common.h"
#else
#include "llviewerprecompiledheaders.h"
#include "llviewerobject.h"
#include "llviewerregion.h"
#include "lldrawable.h"
#include "llface.h"
#include "llspatialpartition.h"
#include "llframetimer.h"
#include "llthread.h"
#endif
#include "llmaterial.h"
#include <windows.h>
#include <bcrypt.h>
#include <boost/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <map>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace firedodo_legacy_capture
{
namespace fs = std::filesystem;
namespace json = boost::json;
constexpr auto environmentName = "FIREDODO_LEGACY_MATERIAL_CAPTURE_DIR";
constexpr auto definitionSchema = "firedodo.effective_legacy_material.v1";
constexpr std::size_t reserveBytes = 1024;

void require(bool condition, const char* code)
{
    if (!condition) throw std::runtime_error(code);
}

std::string configuredDirectory()
{
    const char* value = std::getenv(environmentName);
    return value ? std::string(value) : std::string(); // No filesystem access when disabled.
}

// Process environment is sampled once. Disabled calls then do only an atomic
// load; initialization may occur on a worker but never reads a viewer object.
class ProcessConfiguration
{
    enum State : U8 { unknown, disabled, enabled };
    std::atomic<State> mState{unknown};
    std::once_flag mOnce;
    std::string mDirectory;
public:
    const std::string* directory() noexcept
    {
        auto state = mState.load(std::memory_order_acquire);
        if (state == unknown)
        {
            try
            {
                std::call_once(mOnce, [this]() noexcept {
                    try
                    {
                        mDirectory = configuredDirectory();
                        mState.store(mDirectory.empty() ? disabled : enabled, std::memory_order_release);
                    }
                    catch (...) { mState.store(disabled, std::memory_order_release); }
                });
            }
            catch (...) { return nullptr; } // Fail closed if once machinery cannot initialize.
            state = mState.load(std::memory_order_acquire);
        }
        return state == enabled ? &mDirectory : nullptr;
    }
};

std::string bits(F32 value)
{
    constexpr char hex[] = "0123456789abcdef";
    const auto raw = std::bit_cast<std::uint32_t>(value);
    std::string result(8, '0');
    for (unsigned index = 0; index < 8; ++index) result[index] = hex[(raw >> (28 - 4 * index)) & 15];
    return result;
}

std::string bytes(const json::object& value)
{
    return json::serialize(value) + '\n'; // Fixed insertion order, integer/hex fields, UTF-8, no BOM.
}

std::string sha256(std::string_view input)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    struct Release
    {
        BCRYPT_ALG_HANDLE& algorithm; BCRYPT_HASH_HANDLE& hash;
        ~Release() { if (hash) BCryptDestroyHash(hash); if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0); }
    } release{algorithm, hash};
    require(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0, "sha-open");
    ULONG size = 0, returned = 0;
    require(BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&size), sizeof(size), &returned, 0) >= 0 &&
            size > 0 && returned == sizeof(size), "sha-properties");
    std::vector<U8> storage(size);
    require(BCryptCreateHash(algorithm, &hash, storage.data(), size, nullptr, 0, 0) >= 0, "sha-create");
    require(input.size() <= (std::numeric_limits<ULONG>::max)() && BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
            static_cast<ULONG>(input.size()), 0) >= 0, "sha-update");
    std::array<U8, 32> digest{};
    require(BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0, "sha-finish");
    constexpr char hex[] = "0123456789abcdef";
    std::string result(64, '0');
    for (unsigned index = 0; index < digest.size(); ++index)
    {
        result[index * 2] = hex[digest[index] >> 4];
        result[index * 2 + 1] = hex[digest[index] & 15];
    }
    return result;
}

struct Definition
{
    std::string data, sha;
    std::string filename() const { return "material_" + sha + ".json"; }
};

Definition serializeMaterial(const LLMaterial& material)
{
    json::object value;
    value["schema"] = definitionSchema;
    value["floatEncoding"] = "ieee754_binary32_hex_bits";
    value["normalId"] = material.getNormalID().asString();
    value["normalTransformBits"] = json::array{bits(material.getNormalOffsetX()), bits(material.getNormalOffsetY()),
        bits(material.getNormalRepeatX()), bits(material.getNormalRepeatY()), bits(material.getNormalRotation())};
    value["specularId"] = material.getSpecularID().asString();
    value["specularTransformBits"] = json::array{bits(material.getSpecularOffsetX()), bits(material.getSpecularOffsetY()),
        bits(material.getSpecularRepeatX()), bits(material.getSpecularRepeatY()), bits(material.getSpecularRotation())};
    const auto color = material.getSpecularLightColor();
    value["specularColorRgba8"] = json::array{color.mV[0], color.mV[1], color.mV[2], color.mV[3]};
    value["specularExponentU8"] = material.getSpecularLightExponent();
    value["environmentIntensityU8"] = material.getEnvironmentIntensity();
    value["diffuseAlphaModeU8"] = material.getDiffuseAlphaMode();
    value["alphaMaskCutoffU8"] = material.getAlphaMaskCutoff();
    Definition result{bytes(value), {}};
    require(result.data.size() <= 4096, "definition-too-large");
    result.sha = sha256(result.data);
    return result;
}

class Handle
{
    HANDLE mValue = INVALID_HANDLE_VALUE;
public:
    explicit Handle(HANDLE value = INVALID_HANDLE_VALUE) : mValue(value) {}
    ~Handle() { if (mValue != INVALID_HANDLE_VALUE) CloseHandle(mValue); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& value) noexcept : mValue(value.mValue) { value.mValue = INVALID_HANDLE_VALUE; }
    HANDLE get() const { return mValue; }
};

std::wstring trimmed(std::wstring path)
{
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
    return path;
}

bool equalPath(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

// LIST_DIRECTORY participates in Windows share checking; READ_ATTRIBUTES alone
// does not. Keep these handles without SHARE_WRITE/DELETE for the session.
// Child files have independent handles and remain creatable.
class Root
{
    fs::path mPath;
    std::vector<Handle> mAncestors;
public:
    explicit Root(const fs::path& supplied)
    {
        const auto raw = trimmed(supplied.native());
        require(raw.size() > 3 && raw[1] == L':' && (raw[0] == L'D' || raw[0] == L'd') && raw[2] == L'\\', "root-not-absolute-D");
        require(raw.find(L'/') == std::wstring::npos && raw.find(L'~') == std::wstring::npos && raw.find(L':', 2) == std::wstring::npos,
                "root-noncanonical-spelling");
        for (const auto& component : supplied.relative_path())
        {
            auto part = component.native();
            std::transform(part.begin(), part.end(), part.begin(), [](wchar_t value) { return static_cast<wchar_t>(std::towlower(value)); });
            require(part != L"." && part != L".." && part != L"appdata" && part != L"baselines" &&
                    part.rfind(L"handoff-final-", 0) != 0, "root-forbidden-component");
        }
        wchar_t allowedBuf[4096] = {};
        const DWORD allowedCap = static_cast<DWORD>(sizeof(allowedBuf) / sizeof(allowedBuf[0]));
        const DWORD allowedLen = GetEnvironmentVariableW(L"FIREDODO_CAPTURE_DIAG_ROOT", allowedBuf, allowedCap);
        require(allowedLen > 0 && allowedLen < allowedCap, "root-diag-env-unset");
        std::wstring allowed = trimmed(std::wstring(allowedBuf, allowedLen));
        if (!allowed.empty() && allowed.back() != L'\\')
        {
            allowed.push_back(L'\\');
        }
        require(raw.size() > allowed.size() && equalPath(raw.substr(0, allowed.size()), allowed), "root-outside-diag");
        require(equalPath(fs::path(raw).filename().native(), L"material_capture"), "root-must-name-material_capture");
        std::vector<wchar_t> full(32768), longName(32768), finalName(32768);
        const DWORD count = GetFullPathNameW(raw.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
        require(count > 0 && count < full.size() && equalPath(raw, trimmed(full.data())), "root-not-full-path");
        const DWORD longCount = GetLongPathNameW(raw.c_str(), longName.data(), static_cast<DWORD>(longName.size()));
        require(longCount > 0 && longCount < longName.size() && equalPath(raw, trimmed(longName.data())), "root-missing-or-shortname");
        mPath = raw;
        for (fs::path part = mPath; !part.empty();)
        {
            Handle directory(CreateFileW(part.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
            require(directory.get() != INVALID_HANDLE_VALUE, "root-open-ancestor");
            FILE_ATTRIBUTE_TAG_INFO attributes{};
            require(GetFileInformationByHandleEx(directory.get(), FileAttributeTagInfo, &attributes, sizeof(attributes)) &&
                    (attributes.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT),
                    "root-reparse-or-nondirectory");
            const DWORD finalCount = GetFinalPathNameByHandleW(directory.get(), finalName.data(), static_cast<DWORD>(finalName.size()), FILE_NAME_NORMALIZED);
            require(finalCount > 4 && finalCount < finalName.size(), "root-final-path-query");
            std::wstring canonical(finalName.data(), finalCount);
            if (canonical.rfind(L"\\\\?\\", 0) == 0) canonical.erase(0, 4);
            require(equalPath(trimmed(canonical), trimmed(part.native())), "root-final-path-mismatch");
            mAncestors.push_back(std::move(directory));
            const auto parent = part.parent_path();
            if (parent == part) break;
            part = parent;
        }
        require(fs::is_empty(mPath), "root-must-be-new-empty-directory");
    }
    const fs::path& path() const { return mPath; }
};

struct Writer
{
    virtual ~Writer() = default;
    virtual void create(const std::string& name, const std::string& data) = 0;
    virtual void append(const std::string& data) = 0;
};

class DiskWriter final : public Writer
{
    Root mRoot;
    Handle mEvents;
    static void write(HANDLE file, const std::string& data)
    {
        require(data.size() <= MAXDWORD, "write-size");
        DWORD written = 0;
        require(WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size() &&
                FlushFileBuffers(file), "write-or-flush");
    }
public:
    explicit DiskWriter(const fs::path& root) : mRoot(root), mEvents(CreateFileW((mRoot.path()/"material_events.jsonl").c_str(),
        GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr))
    {
        require(mEvents.get() != INVALID_HANDLE_VALUE, "session-exists-or-create-failed");
    }
    void create(const std::string& name, const std::string& data) override
    {
        require(name.size() == 78 && name.rfind("material_", 0) == 0 && name.substr(73) == ".json" &&
                name.find_first_not_of("0123456789abcdef", 9) == 73, "invalid-definition-name");
        Handle file(CreateFileW((mRoot.path()/name).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        require(file.get() != INVALID_HANDLE_VALUE, "definition-exists-or-create-failed");
        write(file.get(), data);
    }
    void append(const std::string& data) override { write(mEvents.get(), data); }
};

struct Observation
{
    std::string objectTeKey;
    bool defaultNull = false;
    json::object fields;
    std::vector<Definition> definitions;
};

struct Limits
{
    std::size_t definitions = 1024, bindings = 8192, bytes = 16 * 1024 * 1024;
};

class Ledger
{
    Writer& mWriter;
    Limits mLimits;
    std::set<std::string> mDefinitions;
    std::set<std::string> mTrackedObjectTEs;
    std::map<std::string, std::string> mLastObservation;
    std::string mSessionId;
    std::size_t mBytes = 0, mSequence = 0;
    bool mTruncated = false;
public:
    explicit Ledger(Writer& writer, Limits limits = {}) : mWriter(writer), mLimits(limits)
    {
        LLUUID sessionId; sessionId.generate(); mSessionId = sessionId.asString();
        const auto header = bytes(json::object{{"schema", "firedodo.legacy_material_capture.v1"}, {"event", "capture_started"},
            {"sessionId", mSessionId},
            {"scope", "Effective CPU TE/material observations; no GPU/pixel/historical validation"},
            {"definitionLimit", limits.definitions}, {"bindingLimit", limits.bindings}, {"byteLimit", limits.bytes}});
        require(limits.bytes >= header.size() + reserveBytes, "budget-too-small");
        mWriter.append(header); mBytes += header.size();
    }
    bool truncated() const { return mTruncated; }
    std::size_t definitionCount() const { return mDefinitions.size(); }
    std::size_t bindingCount() const { return mSequence; }
    std::size_t bytesWritten() const { return mBytes; }
    bool tracked(const std::string& key) const { return mTrackedObjectTEs.contains(key); }
    bool emit(Observation observation, U32 frame)
    {
        if (mTruncated || (observation.defaultNull && !tracked(observation.objectTeKey))) return false;
        const auto& fields = observation.fields;
        // Each phase/face/pass keeps its own last state. Interleaving publication
        // and multiple render passes must not make an unchanged state look new.
        const auto location = json::serialize(json::array{fields.at("regionUuid"), fields.at("regionHandleDecimal"),
            fields.at("objectUuid"), fields.at("teOffset"), fields.at("phase"), fields.at("faceIndex"), fields.at("pass")});
        auto semanticFields = observation.fields;
        // Audit counters remain in the next actual state record, but worker
        // drops alone must not turn an unchanged material into a new binding.
        semanticFields.erase("offMainThreadDrops");
        const auto dedup = sha256(bytes(semanticFields));
        const auto previous = mLastObservation.find(location);
        if (previous != mLastObservation.end() && previous->second == dedup) return false;
        std::map<std::string, const Definition*> added;
        for (const auto& definition : observation.definitions)
        {
            require(definition.data.size() <= 4096 && definition.sha == sha256(definition.data), "definition-content-mismatch");
            if (!mDefinitions.contains(definition.sha)) added.emplace(definition.sha, &definition);
        }
        observation.fields["schema"] = "firedodo.legacy_material_binding.v1";
        observation.fields["sessionId"] = mSessionId;
        observation.fields["sequence"] = mSequence + 1;
        observation.fields["frame"] = frame;
        const auto event = bytes(observation.fields);
        require(event.size() <= 8192, "binding-too-large");
        std::size_t nextBytes = mBytes + event.size();
        for (const auto& [key, definition] : added) nextBytes += definition->data.size();
        if (mDefinitions.size() + added.size() > mLimits.definitions || mSequence >= mLimits.bindings ||
            nextBytes > mLimits.bytes - reserveBytes)
        {
            const auto tail = bytes(json::object{{"schema", "firedodo.legacy_material_capture.v1"}, {"event", "capture_truncated"},
                {"status", "INCOMPLETE"}, {"definitions", mDefinitions.size()}, {"bindings", mSequence}, {"bytesBefore", mBytes}});
            require(tail.size() <= reserveBytes, "truncation-reserve");
            mWriter.append(tail); mBytes += tail.size(); mTruncated = true;
            return false;
        }
        for (const auto& [key, definition] : added)
        {
            mWriter.create(definition->filename(), definition->data);
            mDefinitions.insert(key); mBytes += definition->data.size();
        }
        mWriter.append(event); mBytes += event.size(); ++mSequence;
        mLastObservation[location] = dedup;
        mTrackedObjectTEs.insert(observation.objectTeKey);
        return true;
    }
};

#ifndef FIREDODO_LEGACY_CAPTURE_CONTRACT
Observation observe(const LLViewerObject& object, S32 teOffset, const LLFace* face, const LLDrawInfo* info, U32 pass)
{
    require(!object.isDead() && object.getRegion() && object.getID().notNull() && teOffset >= 0 && teOffset < object.getNumTEs(), "unbound-object-or-TE");
    const auto* te = object.getTE(teOffset);
    require(te != nullptr, "missing-TE");
    Observation result;
    result.objectTeKey = object.getID().asString() + ":" + std::to_string(teOffset);
    const auto* material = te->getMaterialParams().get();
    const bool gltf = te->getGLTFMaterial() || te->getGLTFMaterialOverride() || te->getGLTFRenderMaterial();
    result.defaultNull = !material && te->getMaterialID().isNull() && !gltf;
    auto& value = result.fields;
    value["objectUuid"] = object.getID().asString(); value["objectLocalIdDecimal"] = std::to_string(object.getLocalID());
    value["regionUuid"] = object.getRegion()->getRegionID().asString(); value["regionHandleDecimal"] = std::to_string(object.getRegion()->getHandle());
    value["teOffset"] = teOffset; value["faceIndex"] = nullptr;
    value["phase"] = pass == UINT32_MAX ? "te_publish" : "draw_register";
    value["pass"] = pass == UINT32_MAX ? json::value(nullptr) : json::value(pass);
    value["materialId"] = te->getMaterialID().asString();
    value["materialPresent"] = material != nullptr; value["runtimeMaterialHash128"] = material ? json::value(material->getHash().asString()) : json::value(nullptr);
    value["gltfBaseObserved"] = te->getGLTFMaterial() != nullptr;
    value["gltfOverrideObserved"] = te->getGLTFMaterialOverride() != nullptr;
    value["gltfRenderObserved"] = te->getGLTFRenderMaterial() != nullptr;
    value["state"] = gltf ? "gltf_observed_not_exported" : material ? "resolved" : te->getMaterialID().isNull() ? "null" : "pending";
    value["diffuseTextureId"] = te->getID().asString();
    const auto& color = te->getColor();
    value["teColorBits"] = json::array{bits(color.mV[0]), bits(color.mV[1]), bits(color.mV[2]), bits(color.mV[3])};
    value["teTransformBits"] = json::array{bits(te->getScaleS()), bits(te->getScaleT()), bits(te->getOffsetS()), bits(te->getOffsetT()), bits(te->getRotation())};
    value["fullbright"] = te->getFullbright() != 0; value["bumpShinyU8"] = te->getBumpShiny(); value["glowBits"] = bits(te->getGlow());
    const auto reference = [&](const char* key, const LLMaterial* source) {
        if (!source || gltf) { value[key] = nullptr; return; }
        auto definition = serializeMaterial(*source);
        value[key] = json::object{{"sha256", definition.sha}, {"bytes", definition.data.size()}, {"file", definition.filename()}};
        result.definitions.push_back(std::move(definition));
    };
    reference("effectiveDefinition", material);
    if (face)
    {
        bool found = false;
        for (S32 index = 0; object.mDrawable.notNull() && index < object.mDrawable->getNumFaces(); ++index)
            if (object.mDrawable->getFace(index) == face) { value["faceIndex"] = index; found = true; break; }
        require(found, "face-not-owned");
        require(face->getTEOffset() == teOffset && face->getDrawable() == object.mDrawable.get(), "face-TE-owner-mismatch");
        value["pool"] = face->getPoolType();
    }
    value["drawInfoPresent"] = info != nullptr;
    bool ownsInfo = false;
    if (face && info)
        if (const auto* group = object.mDrawable->getSpatialGroup())
            for (const auto& entry : group->mDrawMap)
                for (const auto& candidate : entry.second)
                    if (entry.first == pass && candidate.get() == info) ownsInfo = true;
    value["drawInfoOwned"] = ownsInfo;
    if (ownsInfo)
    {
        const auto indicesBegin = face->getIndicesStart();
        const auto indicesEnd = static_cast<U64>(indicesBegin) + face->getIndicesCount();
        const auto verticesEnd = static_cast<U64>(face->getGeomIndex()) + face->getGeomCount();
        require(info->mVertexBuffer.get() == face->getVertexBuffer() && indicesBegin >= 0 &&
                info->mOffset <= static_cast<U32>(indicesBegin) &&
                static_cast<U64>(info->mOffset) + info->mCount >= indicesEnd &&
                info->mStart <= face->getGeomIndex() && static_cast<U64>(info->mEnd) + 1 >= verticesEnd,
                "drawInfo-does-not-cover-face");
        value["drawInfoMaterialId"] = info->mMaterialID.asString();
        value["drawInfoRuntimeMaterialHash128"] = info->mMaterial.notNull() ? json::value(info->mMaterial->getHash().asString()) : json::value(nullptr);
        reference("drawInfoDefinition", info->mMaterial.get());
        value["drawInfoAlphaModeU8"] = info->mDiffuseAlphaMode;
        value["drawInfoAlphaCutoffBits"] = bits(info->mAlphaMaskCutoff);
    }
    return result;
}

struct Session
{
    std::string directory;
    DiskWriter writer;
    Ledger ledger;
    explicit Session(std::string root) : directory(std::move(root)),
        writer(fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(directory.data()), directory.size()))), ledger(writer) {}
};
std::unique_ptr<Session> session;
ProcessConfiguration processConfiguration;
std::atomic<U64> offMainThreadDrops{0};
bool disabledAfterFailure = false;
#endif
} // namespace firedodo_legacy_capture

#ifndef FIREDODO_LEGACY_CAPTURE_CONTRACT
void firedodoCaptureLegacyMaterial(const LLViewerObject* object, S32 teOffset, const LLFace* face,
                                  const LLDrawInfo* info, U32 pass) noexcept
{
    using namespace firedodo_legacy_capture;
    const auto* directory = processConfiguration.directory();
    if (!directory) return;
    if (!on_main_thread()) { offMainThreadDrops.fetch_add(1, std::memory_order_relaxed); return; }
    if (!object || disabledAfterFailure) return;
    if (object->isDead() || !object->getRegion() || object->getID().isNull() || object->getRegion()->getRegionID().isNull() ||
        teOffset < 0 || teOffset >= object->getNumTEs() || !object->getTE(teOffset)) return;
    try
    {
        if (!session) session = std::make_unique<Session>(*directory);
        if (session->ledger.truncated()) return;
        auto observation = observe(*object, teOffset, face, info, pass);
        observation.fields["offMainThreadDrops"] = offMainThreadDrops.load(std::memory_order_relaxed);
        session->ledger.emit(std::move(observation), LLFrameTimer::getFrameCount());
    }
    catch (...)
    {
        disabledAfterFailure = true;
        LL_WARNS("Firedodo") << "LegacyMaterialCapture disabled after guard/serialization/write failure; capture is incomplete" << LL_ENDL;
    }
}
#endif
