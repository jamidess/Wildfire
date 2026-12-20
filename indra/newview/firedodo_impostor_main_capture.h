// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_billboard.h"
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>

namespace firedodo_native
{
struct ImpostorMainCaptureStats
{
    std::size_t physical=0,owned=0,missing=0,unsupported=0;
    bool complete=false;
};

namespace impostor_main_capture_detail
{
// Preserve template compatibility with CPU doubles exposing only valid().
// A richer frame may supply its existing failed predicate as diagnostic text.
template<class Frame>
inline auto validFrame(const Frame& packet,std::string* validationDiagnostic,int)
    -> decltype(packet.valid(validationDiagnostic),bool{})
{ return packet.valid(validationDiagnostic); }
template<class Frame>
inline bool validFrame(const Frame& packet,std::string*,long)
{ return packet.valid(); }
}

// A frame-local consumer collector. Observe every executed main-scene
// billboard before admission, preserving physical order and an exact census.
// A copied draw owns its immutable retired native atlas lease; there is no GL
// cache-image upload, wait or mutation at this boundary. Frame is a template
// solely so CPU tests can exercise chronology with a non-GPU lease double.
template<class Frame=ImpostorBillboardFrame>
class BasicImpostorMainCapture
{
public:
    using Draw=typename std::decay_t<decltype(std::declval<Frame>().draws)>::value_type;
private:
    Frame mFrame;
    ImpostorMainCaptureStats mStats;
    std::string mDiagnostic;
    Id mPending=0;
    bool mActive=false,mFailed=false,mFinished=false,mTaken=false,mPreparingDiagnostic=false;
    void fail(const char* reason) noexcept {
        mFailed=true; mStats.complete=false;
        if(mDiagnostic.empty() || mPreparingDiagnostic) {
            try { mDiagnostic=reason?reason:"impostor-main-capture-rejected"; } catch(...) {}
        }
        mPreparingDiagnostic=false;
    }
public:
    bool arm(Id frame,Id backend,std::uint32_t width,std::uint32_t height) {
        if(mActive && !mFinished) { fail("impostor-main-arm-while-active"); return false; }
        mFrame={}; mStats={}; mDiagnostic.clear(); mPending=0;
        mActive=false; mFailed=false; mFinished=false; mTaken=false; mPreparingDiagnostic=false;
        if(!frame || !backend || !width || !height || width>4096 || height>4096) {
            fail("invalid-impostor-main-frame-or-extent"); return false;
        }
        mFrame.frame=frame; mFrame.backend=backend; mFrame.width=width; mFrame.height=height;
        mActive=true; return true;
    }
    Id frame() const { return mFrame.frame; }
    Id backend() const { return mFrame.backend; }
    std::uint32_t width() const { return mFrame.width; }
    std::uint32_t height() const { return mFrame.height; }
    bool active() const { return mActive && !mFinished; }
    const ImpostorMainCaptureStats& stats() const { return mStats; }
    const std::string& diagnostic() const { return mDiagnostic; }
    Id observe() noexcept {
        if(!active()) { fail("impostor-main-observe-outside-frame"); return 0; }
        if(mPending) { ++mStats.unsupported; fail("impostor-main-unresolved-physical-draw"); }
        ++mStats.physical; mPending=static_cast<Id>(mStats.physical);
        if(mStats.physical>Frame::maxDraws) fail("impostor-main-draw-limit");
        return mPending;
    }
    bool reject(Id serial,const char* reason,bool missing=false) noexcept {
        if(!active() || !serial || serial!=mPending) { fail("impostor-main-reject-serial"); return false; }
        mPending=0; if(missing) ++mStats.missing; else ++mStats.unsupported;
        fail(reason); return false;
    }
    // One admitted cold source may be prepared for a later complete frame.
    // This resolves its physical draw without treating following warm draws
    // as unsupported. It never supplies an image or completes this census.
    bool deferSource(Id serial) noexcept {
        if(!active() || !serial || serial!=mPending) { fail("impostor-main-defer-source-serial"); return false; }
        mPending=0; ++mStats.missing;
        if(mFailed) return false;
        if(mDiagnostic.empty()) {
            try { mDiagnostic="impostor-main-native-cache-preparing"; } catch(...) {}
            mPreparingDiagnostic=true;
        }
        return true;
    }
    bool append(Id serial,std::uintptr_t lifetimeCookie,const ImpostorIdentity& expected,const Draw& draw) {
        if(!active() || !serial || serial!=mPending) { fail("impostor-main-append-serial"); return false; }
        if(mFailed) { mPending=0; ++mStats.unsupported; return false; }
        if(!lifetimeCookie || !expected.valid() || expected.backend!=mFrame.backend ||
           !sameImpostorBillboardIdentity(expected,draw.identity) || !draw.image.valid() ||
           !sameImpostorBillboardIdentity(expected,draw.image.identity()) ||
           !draw.image.sourceFrame() || draw.image.sourceFrame()>mFrame.frame) {
            return reject(serial,"impostor-main-stale-or-foreign-native-lease",true);
        }
        try {
            Frame one; one.frame=mFrame.frame; one.backend=mFrame.backend;
            one.width=mFrame.width; one.height=mFrame.height; one.draws.push_back(draw);
            std::string validationDiagnostic;
            if(!impostor_main_capture_detail::validFrame(one,&validationDiagnostic,0))
                return reject(serial,validationDiagnostic.empty()?"invalid-impostor-main-executed-state":validationDiagnostic.c_str());
            mFrame.draws.push_back(draw); ++mStats.owned; mPending=0; return true;
        }
        catch(...) { return reject(serial,"impostor-main-ownership-allocation"); }
    }
    bool finish(std::size_t executedCount) noexcept {
        if(!active()) { fail("impostor-main-finish-outside-frame"); return false; }
        mFinished=true;
        // A preparing-only census remains explicitly incomplete, while its
        // owned later draws still provide an accurate eligibility census.
        if(mStats.missing && !mPending && executedCount==mStats.physical &&
           mStats.owned+mStats.missing==mStats.physical && !mStats.unsupported && !mFailed)
            return false;
        if(mPending || executedCount!=mStats.physical || mStats.owned!=mStats.physical ||
           mStats.missing || mStats.unsupported || mFailed) {
            fail("impostor-main-incomplete-census"); return false;
        }
        // An empty successful census is useful to the caller, which skips
        // creating a native renderer for that frame.
        if(!mFrame.draws.empty()) {
            std::string validationDiagnostic;
            if(!impostor_main_capture_detail::validFrame(mFrame,&validationDiagnostic,0)) {
                fail(validationDiagnostic.empty()?"invalid-impostor-main-complete-frame":validationDiagnostic.c_str()); return false;
            }
        }
        mStats.complete=true; return true;
    }
    bool take(Frame& output) {
        if(!mFinished || mTaken || !mStats.complete || mFailed) return false;
        output=std::move(mFrame); mTaken=true; mActive=false; return true;
    }
    void cancel(const char* reason) noexcept { fail(reason); mActive=false; mFinished=true; mPending=0; }
};
using ImpostorMainCapture=BasicImpostorMainCapture<>;
}
