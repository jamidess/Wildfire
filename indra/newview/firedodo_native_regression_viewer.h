// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_regression.h"
#include "firedodo_native_regression_artifacts.h"
#include "firedodo_native_regression_compare.h"
#include "firedodo_native_regression_report.h"
#include "firedodo_native_regression_retry.h"
#include <cstring>

// Viewer-owned test bookkeeping only. No GPU/renderer lease, persistent setting,
// GL image rendering input, avatar modification or automatic login is owned here.
struct FiredodoNativeRegressionRuntime
{
    firedodo_native::NativeRegressionSuite suite;
    firedodo_native::NativeRegressionToken token;
    firedodo_native::NativeRegressionSnapshot refusal;
    bool refused=false,notified=false,cleaning=false,stopped=false,reportFailed=false;
    LLUUID avatar;
    const void* lifetime=nullptr;
    FiredodoImpostorSimpleAttachmentRoots roots;
    LLSD sky,water;
    std::array<float,10> camera{};
    std::string label,directory;
    unsigned attempt=1;
    U64 initialFrame=0,initialTime=0,retryAfterFrame=0;
    std::string groupLabel,firstDirectory,previousLabel,previousDirectory,nextLabel,nextDirectory;
    bool retryAnnounced=false;
    std::array<firedodo_native::NativeRegressionCaseArtifacts,2> artifacts;
    firedodo_native::ImpostorObservationPixels glSource;
    firedodo_native::ImpostorIdentity glIdentity;

    firedodo_native::NativeRegressionSnapshot snapshot() const {
        auto s=refused?refusal:suite.snapshot();
        if(reportFailed) {
            s.result=firedodo_native::NativeRegressionResult::Failed;
            const char* reason="regression-report-write-failed";
            s.diagnostic.fill(0); std::copy_n(reason,std::strlen(reason),s.diagnostic.data());
        }
        return s;
    }
    bool activeCase() const {
        const auto s=snapshot();
        return !cleaning && !reportFailed && suite.active() && token.valid() && s.cases[s.activeCase].token==token &&
            s.cases[s.activeCase].result==firedodo_native::NativeRegressionResult::Pending;
    }
    bool matches(const LLUUID& id,const void* object) const { return activeCase() && id==avatar && object==lifetime; }
    std::size_t index() const { return token.valid()?std::size_t(token.caseNumber-1):0; }
    bool retryEligible() const {
        const auto& source=artifacts[0];
        return !refused && firedodo_native::nativeRegressionRetryEligible(snapshot(),
            source.sourceCompared && source.comparison.valid && source.comparison.passed,
            reportFailed,attempt,initialFrame,initialTime,LLFrameTimer::getFrameCount(),GetTickCount64());
    }
    bool attemptBudgetAvailable() const {
        return firedodo_native::nativeRegressionRetryWithinBudget(initialFrame,initialTime,
            LLFrameTimer::getFrameCount(),GetTickCount64());
    }
    void publish(bool notify=true) {
        std::string reason;
        if(!firedodo_native::writeNativeRegressionReport(std::filesystem::path(directory),label,snapshot(),artifacts,&reason)) {
            reportFailed=true; suite.fail(token,"regression-report-write-failed");
            LL_WARNS("Firedodo") << "NativeRegression REPORT_FAIL run=" << label << " reason=" << reason << LL_ENDL;
        }
        const auto s=snapshot();
        if(!reportFailed) {
            boost::json::object attempts{{"schema","firedodo-native-regression-attempt-v1"},
                {"group",groupLabel},{"attempt",attempt},{"maxAttempts",firedodo_native::nativeRegressionRetryMaxAttempts},
                {"runLabel",label},{"initialFrame",initialFrame},{"initialMilliseconds",initialTime},
                {"maxTotalFrames",firedodo_native::nativeRegressionRetryMaxFrames},
                {"maxTotalMilliseconds",firedodo_native::nativeRegressionRetryMaxMilliseconds},
                {"firstDirectory",firstDirectory},{"previousRun",previousLabel},{"previousDirectory",previousDirectory},
                {"nextRun",nextLabel},{"nextDirectory",nextDirectory},{"retryEligible",retryEligible()},
                {"scope","Each report retains its own strict verdict; stages and parity are never combined between attempts"}};
            if(!firedodo_native::native_regression_report_detail::file(std::filesystem::path(directory)/"attempt.json",
                boost::json::serialize(attempts)+"\n",&reason)) {
                reportFailed=true; suite.fail(token,"regression-attempt-report-write-failed");
                LL_WARNS("Firedodo") << "NativeRegression REPORT_FAIL run=" << label << " reason=" << reason << LL_ENDL;
            }
        }
        if(notify && !notified && !reportFailed && s.result!=firedodo_native::NativeRegressionResult::Pending && retryEligible()) {
            if(!retryAnnounced) {
                retryAnnounced=true;
                LLSD message; message["MESSAGE"]="Firedodo automatic render tests: the source position changed. Both cases will restart once with fresh data. Failed attempt retained: "+directory+"/report.html";
                LLNotificationsUtil::add("SystemMessage",message);
                LL_INFOS("Firedodo") << "NativeRegression RETRY_PENDING run=" << label << " attempt=" << attempt
                    << " reason=impostor-depth-coordinate-origin-or-anchor-changed report=" << directory << "/report.json" << LL_ENDL;
            }
            return;
        }
        if(notify && !notified && s.result!=firedodo_native::NativeRegressionResult::Pending) {
            notified=true;
            bool parity=true;
            for(const auto& a:artifacts) parity=parity && a.sourceCompared && a.comparison.valid && a.comparison.passed;
            std::string diagnostic=s.diagnostic.data();
            if(s.activeCase<s.cases.size() && s.cases[s.activeCase].hasRejectedEvent &&
               std::strcmp(s.cases[s.activeCase].rejectedEvent.diagnostic.data(),
                   "impostor-depth-coordinate-origin-or-anchor-changed")==0)
                diagnostic="the scene origin or avatar position changed between source and main captures";
            LLSD message;
            message["MESSAGE"]=reportFailed?
                std::string("Firedodo automatic render tests could not write their report. Run stopped. Directory: ")+directory:
                std::string("Firedodo automatic render tests: ")+
                (s.result==firedodo_native::NativeRegressionResult::Success?
                    (parity?"technical checks and source comparison passed. ":"technical checks passed; source images need review. "):
                 s.result==firedodo_native::NativeRegressionResult::Blocked?"blocked: ":"failed: ")+
                diagnostic+" Report: "+directory+"/report.html"+
                (previousDirectory.empty()?std::string():" Previous failed attempt: "+previousDirectory+"/report.html");
            LLNotificationsUtil::add("SystemMessage",message);
            LL_INFOS("Firedodo") << "NativeRegression COMPLETE run=" << label << " technical=" << unsigned(s.result)
                << " sourceParity=" << parity << " finalVisual=not-evaluated report=" << directory << "/report.json" << LL_ENDL;
        }
    }
    void fail(const char* reason,bool blocked=false) {
        if(!activeCase()) return;
        if(blocked) suite.block(token,reason); else suite.fail(token,reason);
        publish();
    }
    void observe(const firedodo_native::NativeRegressionEvent& e) {
        if(!activeCase()) return;
        // A long final render must not bypass the original whole-run budget
        // merely because it began before the deadline in the frame tick.
        if(!attemptBudgetAvailable()) { fail("regression-overall-attempt-budget-exhausted"); return; }
        firedodo_native::NativeRegressionCommand unused;
        suite.poll(LLFrameTimer::getFrameCount(),GetTickCount64(),unused);
        if(suite.active()) suite.observe(e);
        publish();
    }
    firedodo_native::NativeRegressionEvent event(firedodo_native::NativeRegressionStage stage,
        const firedodo_native::ImpostorIdentity& identity,U64 sourceFrame,U64 mainFrame,
        const firedodo_native::NativeRegressionMetadata& metadata) const {
        firedodo_native::NativeRegressionEvent e;
        e.token=token; e.stage=stage; e.avatarCookie=reinterpret_cast<std::uintptr_t>(lifetime);
        e.identity={identity.avatar,identity.resource,identity.generation,identity.backend};
        e.sourceFrame=sourceFrame; e.mainFrame=mainFrame; e.metadata=metadata;
        return e;
    }
    firedodo_native::NativeRegressionMetadata metadata(const firedodo_native::NativeImpostorAtlasImage& image) const {
        firedodo_native::NativeRegressionMetadata m;
        m.rootCount=roots.count; m.meshRoots=image.simpleAttachmentMeshRootCount(); m.rootFaces=roots.faces;
        m.geometry={image.simpleAttachmentDrawCount(),image.simpleAttachmentVertexCount(),image.simpleAttachmentIndexCount(),
            image.simpleAttachmentMeshDrawCount(),image.simpleAttachmentMeshVertexCount(),image.simpleAttachmentMeshIndexCount()};
        return m;
    }
    bool saveSourceImage(const char* suffix,const firedodo_native::ImpostorObservationPixels& pixels,std::string& filename) {
        if(!pixels.valid()) return false;
        std::vector<float> top(pixels.colors[0].size());
        const std::size_t stride=std::size_t(pixels.extent.width)*4;
        for(std::size_t y=0;y<pixels.extent.height;++y)
            std::copy_n(pixels.colors[0].data()+(pixels.extent.height-1-y)*stride,stride,top.data()+y*stride);
        filename=std::string(index()?"self-depth-":"self-planar-")+suffix+".bmp";
        std::string reason;
        if(!firedodo_native::writeNativeRegressionBmp(std::filesystem::path(directory)/filename,
            pixels.extent.width,pixels.extent.height,top.data(),top.size(),&reason)) {
            artifacts[index()].diagnostic=reason; filename.clear(); return false;
        }
        return true;
    }
};
