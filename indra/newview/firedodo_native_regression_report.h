// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_regression.h"
#include "firedodo_native_regression_compare.h"
#include <boost/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

namespace firedodo_native
{
struct NativeRegressionCaseArtifacts
{
    std::string finalImage,glSourceImage,nativeSourceImage,sourceDirectory,diagnostic;
    bool sourceCompared=false;
    NativeRegressionSourceComparison comparison;
};

namespace native_regression_report_detail
{
inline bool fail(std::string* diagnostic,const char* value) noexcept
{
    if(diagnostic) { try { *diagnostic=value; } catch(...) {} }
    return false;
}
inline const char* technical(NativeRegressionResult value) noexcept
{
    switch(value) {
    case NativeRegressionResult::Pending:return "pending";
    case NativeRegressionResult::Success:return "success";
    case NativeRegressionResult::Failed:return "failed";
    case NativeRegressionResult::Blocked:return "blocked";
    }
    return "unknown";
}
inline const char* kind(NativeRegressionCase value) noexcept
{
    switch(value) {
    case NativeRegressionCase::SelfPlanar:return "self-planar";
    case NativeRegressionCase::SelfDepth:return "self-depth";
    }
    return "unknown";
}
inline const char* stage(NativeRegressionStage value) noexcept
{
    switch(value) {
    case NativeRegressionStage::Source:return "source";
    case NativeRegressionStage::Ready:return "ready";
    case NativeRegressionStage::Main:return "main";
    case NativeRegressionStage::Final:return "final";
    }
    return "unknown";
}
inline std::string text(const std::array<char,128>& value)
{
    return std::string(value.begin(),std::find(value.begin(),value.end(),'\0'));
}
inline std::string escape(std::string_view value)
{
    std::string output;
    for(char ch:value) {
        switch(ch) {
        case '&':output+="&amp;";break;
        case '<':output+="&lt;";break;
        case '>':output+="&gt;";break;
        case '"':output+="&quot;";break;
        case '\'':output+="&#39;";break;
        default:output+=ch;break;
        }
    }
    return output;
}
// Images can only refer to a simple local basename, never a URI or traversal.
// Source-directory paths are deliberately not passed through this link route.
inline bool imageName(const std::string& value) noexcept
{
    if(value.empty()) return true;
    if(value.size()>128 || value.front()=='.') return false;
    for(unsigned char ch:value)
        if(!((ch>='a' && ch<='z') || (ch>='A' && ch<='Z') || (ch>='0' && ch<='9') || ch=='-' || ch=='_' || ch=='.')) return false;
    const auto dot=value.find_last_of('.');
    if(dot==std::string::npos) return false;
    if(value.size()-dot!=4) return false;
    const auto matches=[&](const char* extension) noexcept {
        for(std::size_t at=0;at!=4;++at) {
            char ch=value[dot+at];
            if(ch>='A' && ch<='Z') ch=static_cast<char>(ch-'A'+'a');
            if(ch!=extension[at]) return false;
        }
        return true;
    };
    return matches(".bmp") || matches(".png");
}
inline const char* parity(const NativeRegressionCaseArtifacts& item) noexcept
{
    if(!item.sourceCompared || !item.comparison.valid) return "not-measured";
    return item.comparison.passed?"pass":"fail";
}
inline const char* overall(NativeRegressionResult result,const char* sourceParity) noexcept
{
    if(result!=NativeRegressionResult::Success) return technical(result);
    return std::string_view(sourceParity)=="pass"?"source-pass-final-unmeasured":"needs-review";
}
inline boost::json::object token(const NativeRegressionToken& value)
{
    return {{"run",value.run},{"caseNumber",value.caseNumber}};
}
inline boost::json::object identity(const NativeRegressionIdentity& value)
{
    return {{"avatar",value.avatar},{"resource",value.resource},{"generation",value.generation},{"backend",value.backend}};
}
template<std::size_t N>
inline boost::json::array counts(const std::array<std::size_t,N>& value)
{
    boost::json::array output;
    for(auto item:value) output.push_back(static_cast<std::uint64_t>(item));
    return output;
}
inline boost::json::object geometry(const NativeRegressionGeometry& value)
{
    return {{"draws",static_cast<std::uint64_t>(value.draws)},
        {"vertices",static_cast<std::uint64_t>(value.vertices)},{"indices",static_cast<std::uint64_t>(value.indices)},
        {"meshDraws",static_cast<std::uint64_t>(value.meshDraws)},
        {"meshVertices",static_cast<std::uint64_t>(value.meshVertices)},{"meshIndices",static_cast<std::uint64_t>(value.meshIndices)}};
}
inline boost::json::object metadata(const NativeRegressionMetadata& value)
{
    return {{"rootCount",static_cast<std::uint64_t>(value.rootCount)},
        {"meshRoots",static_cast<std::uint64_t>(value.meshRoots)},
        {"rootFaces",counts(value.rootFaces)},{"geometry",geometry(value.geometry)}};
}
inline boost::json::object event(const NativeRegressionEvent& value)
{
    return {{"token",token(value.token)},{"stage",stage(value.stage)},
        {"avatarCookie",static_cast<std::uint64_t>(value.avatarCookie)},{"identity",identity(value.identity)},
        {"sourceFrame",value.sourceFrame},{"mainFrame",value.mainFrame},{"metadata",metadata(value.metadata)},
        {"complete",value.complete},{"nativeDepthReady",value.nativeDepthReady},
        {"physical",static_cast<std::uint64_t>(value.physical)},{"owned",static_cast<std::uint64_t>(value.owned)},
        {"missing",static_cast<std::uint64_t>(value.missing)},{"unsupported",static_cast<std::uint64_t>(value.unsupported)},
        {"impostorDraws",static_cast<std::uint64_t>(value.impostorDraws)},
        {"depthDraws",static_cast<std::uint64_t>(value.depthDraws)},{"directAvatarDraws",static_cast<std::uint64_t>(value.directAvatarDraws)},
        {"excludedRoots",static_cast<std::uint64_t>(value.excludedRoots)},
        {"excludedDraws",static_cast<std::uint64_t>(value.excludedDraws)},{"excludedFaces",static_cast<std::uint64_t>(value.excludedFaces)},
        {"excludedRootFaces",counts(value.excludedRootFaces)},{"excludedRootDraws",counts(value.excludedRootDraws)},
        {"exclusionComplete",value.exclusionComplete},
        {"glAtlasUploads",static_cast<std::uint64_t>(value.glAtlasUploads)},
        {"glDepthUploads",static_cast<std::uint64_t>(value.glDepthUploads)},
        {"sceneImageImports",static_cast<std::uint64_t>(value.sceneImageImports)},
        {"atlasProducerWaits",static_cast<std::uint64_t>(value.atlasProducerWaits)},{"hybridBackground",value.hybridBackground},
        {"diagnostic",text(value.diagnostic)}};
}
inline boost::json::value rejection(const NativeRegressionCaseSnapshot& value)
{
    if(!value.hasRejectedEvent) return nullptr;
    return boost::json::object{{"accepted",false},{"reason",text(value.rejectionReason)},
        {"event",event(value.rejectedEvent)}};
}
inline boost::json::object comparison(const NativeRegressionSourceComparison& value)
{
    boost::json::array maxima;
    for(auto maximum:value.colorMaxError) maxima.push_back(maximum);
    return {{"valid",value.valid},{"passed",value.passed},{"diagnostic",value.diagnostic},
        {"pixels",static_cast<std::uint64_t>(value.pixels)},
        {"coverageMismatches",static_cast<std::uint64_t>(value.coverageMismatches)},
        {"colorMismatchPixels",counts(value.colorMismatchPixels)},{"colorMaxError",std::move(maxima)},
        {"depthMismatchPixels",static_cast<std::uint64_t>(value.depthMismatchPixels)},{"depthMaxSteps",value.depthMaxSteps}};
}
inline bool admitted(const std::string& runLabel,const NativeRegressionSnapshot& snapshot,
                     const std::array<NativeRegressionCaseArtifacts,2>& artifacts,std::string* diagnostic) noexcept
{
    if(runLabel.size()>4096) return fail(diagnostic,"native-regression-report-label-too-large");
    for(std::size_t at=0;at<artifacts.size();++at) {
        const auto& item=artifacts[at];
        if(!imageName(item.finalImage) || !imageName(item.glSourceImage) || !imageName(item.nativeSourceImage))
            return fail(diagnostic,"native-regression-report-unsafe-image-name");
        if(item.sourceDirectory.size()>32768 || item.diagnostic.size()>4096 || item.comparison.diagnostic.size()>4096)
            return fail(diagnostic,"native-regression-report-artifact-text-too-large");
        if(snapshot.cases[at].observedStages>snapshot.cases[at].evidence.size())
            return fail(diagnostic,"native-regression-report-stage-count-outside-evidence");
        const auto& retained=snapshot.cases[at];
        if(retained.hasRejectedEvent && (retained.result!=NativeRegressionResult::Failed ||
           retained.rejectedEvent.token!=retained.token || retained.rejectedEvent.stage!=retained.nextStage ||
           retained.rejectionReason[0]=='\0' || retained.observedStages>=retained.evidence.size()))
            return fail(diagnostic,"native-regression-report-inconsistent-rejected-event");
        if(!std::isfinite(item.comparison.depthMaxSteps) || item.comparison.depthMaxSteps<0)
            return fail(diagnostic,"native-regression-report-invalid-depth-statistic");
        for(auto maximum:item.comparison.colorMaxError) if(!std::isfinite(maximum) || maximum<0)
            return fail(diagnostic,"native-regression-report-invalid-color-statistic");
        if(item.sourceCompared && item.comparison.valid) {
            const auto& value=item.comparison;
            bool clean=value.coverageMismatches==0 && value.depthMismatchPixels==0;
            for(auto count:value.colorMismatchPixels) clean=clean && count==0;
            if(!value.pixels || value.coverageMismatches>value.pixels || value.depthMismatchPixels>value.pixels || value.passed!=clean)
                return fail(diagnostic,"native-regression-report-inconsistent-source-comparison");
            for(auto count:value.colorMismatchPixels) if(count>value.pixels)
                return fail(diagnostic,"native-regression-report-inconsistent-source-comparison");
        }
    }
    return true;
}
inline boost::json::object document(const std::string& runLabel,const NativeRegressionSnapshot& snapshot,
                                    const std::array<NativeRegressionCaseArtifacts,2>& artifacts)
{
    const char* sourceParity="pass";
    for(const auto& item:artifacts) {
        if(std::string_view(parity(item))=="fail") { sourceParity="fail"; break; }
        if(std::string_view(parity(item))=="not-measured") sourceParity="not-measured";
    }
    boost::json::array cases;
    for(std::size_t at=0;at<snapshot.cases.size();++at) {
        const auto& value=snapshot.cases[at]; const auto& files=artifacts[at];
        boost::json::array evidence;
        for(std::size_t stageAt=0;stageAt<value.observedStages;++stageAt) evidence.push_back(event(value.evidence[stageAt]));
        cases.push_back(boost::json::object{{"kind",kind(value.kind)},{"token",token(value.token)},
            {"technicalStatus",technical(value.result)},{"sourceParityStatus",parity(files)},
            {"visualStatus","not-evaluated"},{"fullSceneParityStatus","not-measured"},
            {"overallStatus",overall(value.result,parity(files))},{"nextStage",stage(value.nextStage)},
            {"commandFrame",value.commandFrame},{"sourceFrame",value.sourceFrame},{"mainFrame",value.mainFrame},
            {"identity",identity(value.identity)},{"metadata",metadata(value.metadata)},
            {"commandsIssued",static_cast<std::uint64_t>(value.commandsIssued)},
            {"observedStages",static_cast<std::uint64_t>(value.observedStages)},{"evidence",std::move(evidence)},
            {"rejectedEvent",rejection(value)},
            {"diagnostic",text(value.diagnostic)},
            {"artifacts",boost::json::object{{"finalImage",files.finalImage},{"glSourceImage",files.glSourceImage},
                {"nativeSourceImage",files.nativeSourceImage},{"sourceDirectory",files.sourceDirectory},{"diagnostic",files.diagnostic}}},
            {"sourceCompared",files.sourceCompared},{"sourceComparison",comparison(files.comparison)}});
    }
    const auto& expected=snapshot.expected;
    return {{"schema","firedodo-native-regression-report"},{"schemaVersion",1},{"runLabel",runLabel},{"run",snapshot.run},
        {"technicalStatus",technical(snapshot.result)},{"sourceParityStatus",sourceParity},
        {"visualStatus","not-evaluated"},{"fullSceneParityStatus","not-measured"},
        {"overallStatus",overall(snapshot.result,sourceParity)},{"activeCase",static_cast<std::uint64_t>(snapshot.activeCase)},
        {"diagnostic",text(snapshot.diagnostic)},
        {"sourceComparisonScope","same-source-identity atlas only; caller establishes provenance; no masking, alignment or resampling"},
        {"finalImageScope","saved for manual review; animated full-scene images are not compared or accepted"},
        {"sourceComparisonBounds",boost::json::object{{"color",boost::json::array{double(.0041f),double(.0041f),double(.00006f)}},
            {"colorMismatchOperator",">="},{"depthD24Steps",2},{"depthMismatchOperator",">"}}},
        {"expected",boost::json::object{{"avatarCookie",static_cast<std::uint64_t>(expected.avatarCookie)},
            {"backend",expected.backend},{"rootCount",static_cast<std::uint64_t>(expected.rootCount)},
            {"meshRoots",static_cast<std::uint64_t>(expected.meshRoots)},{"rootFaces",counts(expected.rootFaces)},
            {"exactGeometry",expected.exactGeometry},{"geometry",geometry(expected.geometry)}}},{"cases",std::move(cases)}};
}
inline void image(std::string& html,const char* label,const std::string& filename)
{
    if(filename.empty()) return;
    html+="<figure><figcaption>"; html+=escape(label); html+="</figcaption><a href=\"";
    html+=escape(filename); html+="\"><img src=\""; html+=escape(filename);
    html+="\" alt=\""; html+=escape(label); html+="\"></a></figure>";
}
inline std::string html(const std::string& runLabel,const boost::json::object& report,
                        const NativeRegressionSnapshot& snapshot,const std::array<NativeRegressionCaseArtifacts,2>& artifacts)
{
    std::string output="<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Native regression report</title>"
        "<style>body{font:16px system-ui,sans-serif;margin:2rem;max-width:120rem}table{border-collapse:collapse}td,th{padding:.4rem .8rem;border:1px solid #aaa;text-align:left}"
        ".images{display:flex;flex-wrap:wrap;gap:1rem}figure{margin:0;max-width:45rem}img{display:block;max-width:100%;height:auto}pre{white-space:pre-wrap;overflow-wrap:anywhere}section{margin:2rem 0}</style></head><body><h1>Native regression report</h1><p>";
    output+=escape(runLabel); output+="</p><table><tbody>";
    for(const char* field:{"technicalStatus","sourceParityStatus","visualStatus","fullSceneParityStatus","overallStatus"}) {
        output+="<tr><th>"; output+=field; output+="</th><td>";
        const auto& status=report.at(field).as_string(); output+=escape(std::string_view(status.data(),status.size())); output+="</td></tr>";
    }
    output+="</tbody></table><p>Source parity covers the same captured source atlas only. Final images are saved for manual inspection; visual acceptance and animated full-scene parity are not evaluated.</p>";
    for(std::size_t at=0;at<snapshot.cases.size();++at) {
        const auto& files=artifacts[at]; const auto& value=snapshot.cases[at];
        output+="<section><h2>"; output+=kind(value.kind); output+="</h2><p>Technical: "; output+=technical(value.result);
        output+="; source parity: "; output+=parity(files); output+="; visual: not-evaluated; full scene: not-measured.</p>";
        output+="<p>Source directory: "; output+=escape(files.sourceDirectory); output+="</p><p>Case diagnostic: ";
        output+=escape(text(value.diagnostic)); output+="</p><p>Artifact diagnostic: "; output+=escape(files.diagnostic);
        output+="</p><p>Source parity diagnostic: "; output+=escape(files.comparison.diagnostic); output+="</p>";
        if(value.hasRejectedEvent) {
            output+="<h3>Rejected stage observation</h3><p>This observation was rejected and is not counted as an accepted stage.</p><p>Rejection reason: ";
            output+=escape(text(value.rejectionReason)); output+="</p><p>Producer diagnostic: ";
            output+=escape(text(value.rejectedEvent.diagnostic)); output+="</p><pre>";
            output+=escape(boost::json::serialize(rejection(value))); output+="</pre>";
        }
        output+="<div class=\"images\">";
        image(output,"Final native scene (manual review pending)",files.finalImage);
        image(output,"Captured OpenGL source",files.glSourceImage); image(output,"Captured native source",files.nativeSourceImage);
        output+="</div></section>";
    }
    output+="<details><summary>Exact report and accepted stage evidence</summary><pre>";
    output+=escape(boost::json::serialize(report)); output+="</pre></details></body></html>\n";
    return output;
}
inline bool file(const std::filesystem::path& path,const std::string& contents,std::string* diagnostic)
{
    std::ofstream stream(path,std::ios::binary|std::ios::trunc);
    if(!stream) return fail(diagnostic,"native-regression-report-open-failed");
    stream.write(contents.data(),static_cast<std::streamsize>(contents.size()));
    if(!stream) return fail(diagnostic,"native-regression-report-write-failed");
    stream.flush();
    if(!stream) return fail(diagnostic,"native-regression-report-flush-failed");
    stream.close();
    if(stream.fail()) return fail(diagnostic,"native-regression-report-close-failed");
    return true;
}
} // namespace native_regression_report_detail

// Writes/updates two diagnostic files in an existing controlled run directory.
// This is reporting only: it never advances the suite or accepts visual parity.
// Both documents are constructed before either existing file is opened. A disk
// failure can leave a partial update and is returned to the caller as a failure.
inline bool writeNativeRegressionReport(const std::filesystem::path& directory,const std::string& runLabel,
                                        const NativeRegressionSnapshot& snapshot,
                                        const std::array<NativeRegressionCaseArtifacts,2>& artifacts,
                                        std::string* diagnostic=nullptr) noexcept
{
    namespace detail=native_regression_report_detail;
    try {
        if(directory.empty() || !std::filesystem::is_directory(directory))
            return detail::fail(diagnostic,"native-regression-report-directory-unavailable");
        if(!detail::admitted(runLabel,snapshot,artifacts,diagnostic)) return false;
        const auto report=detail::document(runLabel,snapshot,artifacts);
        const auto json=boost::json::serialize(report)+"\n";
        const auto html=detail::html(runLabel,report,snapshot,artifacts);
        if(json.size()>4u*1024u*1024u || html.size()>4u*1024u*1024u)
            return detail::fail(diagnostic,"native-regression-report-document-too-large");
        if(!detail::file(directory/"report.json",json,diagnostic) || !detail::file(directory/"report.html",html,diagnostic)) return false;
        if(diagnostic) diagnostic->clear();
        return true;
    }
    catch(...) { return detail::fail(diagnostic,"native-regression-report-exception"); }
}
} // namespace firedodo_native
