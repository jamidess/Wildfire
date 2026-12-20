// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define BOOST_JSON_NO_LIB
#include <boost/json/src.hpp>
#include "../firedodo_native_regression_report.h"
#include <chrono>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace native_regression_report_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void require(bool condition,const char* label)
{
    ++checks;
    if(!condition) throw std::runtime_error(label);
}
struct TemporaryDirectory
{
    std::filesystem::path path;
    TemporaryDirectory()
    {
        const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
        for(unsigned at=0;at<32;++at) {
            const auto candidate=std::filesystem::temp_directory_path()/
                ("firedodo-native-regression-report-"+std::to_string(stamp)+"-"+std::to_string(at));
            if(std::filesystem::create_directory(candidate)) { path=candidate; return; }
        }
        throw std::runtime_error("unique report test directory unavailable");
    }
    ~TemporaryDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove(path/"report.json",ignored);
        std::filesystem::remove(path/"report.html",ignored);
        std::filesystem::remove(path,ignored);
    }
};
static std::string read(const std::filesystem::path& path)
{
    std::ifstream stream(path,std::ios::binary);
    if(!stream) throw std::runtime_error("written report cannot be read");
    return std::string(std::istreambuf_iterator<char>(stream),{});
}
static boost::json::object readJson(const std::filesystem::path& directory)
{
    return boost::json::parse(read(directory/"report.json")).as_object();
}
static std::string string(const boost::json::value& value)
{
    const auto& text=value.as_string(); return std::string(text.data(),text.size());
}
static std::uint64_t number(const boost::json::value& value)
{
    return value.is_uint64()?value.as_uint64():static_cast<std::uint64_t>(value.as_int64());
}
static NativeRegressionSnapshot fixture()
{
    NativeRegressionSnapshot output;
    output.run=9007199254741009ull; output.result=NativeRegressionResult::Success; output.activeCase=1;
    output.expected.avatarCookie=static_cast<std::uintptr_t>(9007199254741011ull); output.expected.backend=19;
    output.expected.rootCount=2; output.expected.meshRoots=1; output.expected.rootFaces={{6,5}};
    output.expected.exactGeometry=true; output.expected.geometry={3,21,36,2,12,24};
    for(std::size_t at=0;at<output.cases.size();++at) {
        auto& item=output.cases[at];
        item.kind=at?NativeRegressionCase::SelfDepth:NativeRegressionCase::SelfPlanar;
        item.token={output.run,at+1}; item.result=NativeRegressionResult::Success;
        item.nextStage=NativeRegressionStage::Final;
        item.commandFrame=1000+100*at; item.sourceFrame=item.commandFrame+1; item.mainFrame=item.sourceFrame+1;
        item.identity={9007199254741013ull,22,31+at,19};
        item.metadata.rootCount=2; item.metadata.meshRoots=1; item.metadata.rootFaces={{6,5}};
        item.metadata.geometry=output.expected.geometry; item.commandsIssued=1; item.observedStages=4;
        for(std::size_t stageAt=0;stageAt<item.evidence.size();++stageAt) {
            auto& event=item.evidence[stageAt]; event.token=item.token;
            event.stage=static_cast<NativeRegressionStage>(stageAt); event.avatarCookie=output.expected.avatarCookie;
            event.identity=item.identity; event.sourceFrame=item.sourceFrame; event.mainFrame=stageAt?item.mainFrame:0;
            event.metadata=item.metadata; event.complete=true; event.nativeDepthReady=at!=0;
            event.physical=stageAt==0?9:1; event.owned=event.physical;
            event.impostorDraws=stageAt>=2?1:0; event.depthDraws=stageAt>=2 && at!=0?1:0;
            if(stageAt==3) {
                event.excludedRoots=2; event.excludedDraws=3; event.excludedFaces=11;
                event.excludedRootFaces={{6,5}}; event.excludedRootDraws={{1,2}}; event.exclusionComplete=true;
            }
        }
    }
    return output;
}
static std::array<NativeRegressionCaseArtifacts,2> artifacts()
{
    std::array<NativeRegressionCaseArtifacts,2> output;
    for(std::size_t at=0;at<output.size();++at) {
        auto& item=output[at]; const auto prefix=std::to_string(at+1);
        item.finalImage=prefix+"-final.bmp"; item.glSourceImage=prefix+"-gl-source.bmp";
        item.nativeSourceImage=prefix+"-native-source.BMP";
        item.sourceDirectory="C:\\diagnostic <folder>\\source & more";
        item.sourceCompared=true; item.comparison.valid=true; item.comparison.passed=true; item.comparison.pixels=4;
    }
    return output;
}
static void exactReport()
{
    TemporaryDirectory folder; auto snapshot=fixture(); auto files=artifacts();
    const std::string label="run <script>\"&'\nUTF8:\xC3\xA5";
    files[0].diagnostic="artifact <b>\"&'"; files[0].comparison.diagnostic="source <x> & text";
    snapshot.cases[0].diagnostic.fill('X');
    std::string diagnostic="previous failure";
    require(writeNativeRegressionReport(folder.path,label,snapshot,files,&diagnostic),"complete report writes");
    require(diagnostic.empty(),"successful report clears previous failure diagnostic");
    const auto report=readJson(folder.path);
    require(number(report.at("schemaVersion"))==1 && string(report.at("runLabel"))==label,"JSON schema and escaped UTF8 label round trip");
    require(number(report.at("run"))==snapshot.run,"run above double exact-integer range is preserved");
    require(string(report.at("technicalStatus"))=="success" && string(report.at("sourceParityStatus"))=="pass", "technical execution and measured source parity are separate");
    require(string(report.at("overallStatus"))=="source-pass-final-unmeasured", "source pass does not assert final scene parity");
    require(string(report.at("visualStatus"))=="not-evaluated" && string(report.at("fullSceneParityStatus"))=="not-measured", "visual and full scene always unevaluated");
    const auto& cases=report.at("cases").as_array(); require(cases.size()==2,"exactly two cases retained");
    for(std::size_t at=0;at<cases.size();++at) {
        const auto& item=cases[at].as_object(); const auto& expected=snapshot.cases[at];
        require(number(item.at("token").as_object().at("run"))==snapshot.run &&
            number(item.at("token").as_object().at("caseNumber"))==at+1,"case token is exact");
        require(number(item.at("sourceFrame"))==expected.sourceFrame && number(item.at("mainFrame"))==expected.mainFrame,"source/main frames preserved");
        require(number(item.at("identity").as_object().at("avatar"))==expected.identity.avatar,"identity above double exact range preserved");
        const auto& evidence=item.at("evidence").as_array(); require(evidence.size()==4,"four actual accepted stages included");
        const auto& source=evidence[0].as_object(); const auto& final=evidence[3].as_object();
        require(number(source.at("physical"))==9 && number(source.at("owned"))==9,"source full physical/owned counts retained");
        require(number(final.at("excludedDraws"))==3 && number(final.at("excludedFaces"))==11,"final total closure counts retained");
        require(number(final.at("excludedRootFaces").as_array()[1])==5 && number(final.at("excludedRootDraws").as_array()[1])==2,
            "per-root face and draw closure retained");
        require(number(item.at("metadata").as_object().at("geometry").as_object().at("meshIndices"))==24,"mesh subset count retained without double counting");
    }
    require(string(cases[0].as_object().at("diagnostic")).size()==128,"fixed diagnostic is bounded even without terminator");
    require(string(cases[0].as_object().at("artifacts").as_object().at("sourceDirectory"))==files[0].sourceDirectory,
        "source directory preserved as text");
    const auto html=read(folder.path/"report.html");
    require(html.find("<script>")==std::string::npos && html.find("&lt;script&gt;&quot;&amp;&#39;")!=std::string::npos,"HTML label escapes markup and attribute delimiters");
    require(html.find("src=\"1-final.bmp\"")!=std::string::npos && html.find("src=\"1-gl-source.bmp\"")!=std::string::npos &&
        html.find("src=\"1-native-source.BMP\"")!=std::string::npos,"all controlled image basenames embedded locally");
    require(html.find("href=\"C:")==std::string::npos && html.find("C:\\diagnostic &lt;folder&gt;\\source &amp; more")!=std::string::npos,"source directory is escaped text, never a hyperlink");
    require(html.find("artifact &lt;b&gt;&quot;&amp;&#39;")!=std::string::npos,"artifact diagnostic HTML is escaped");
    require(html.find("not-evaluated")!=std::string::npos && html.find("Exact report and accepted stage evidence")!=std::string::npos,"HTML retains status limits and complete evidence");
}
static void statusesAndPending()
{
    TemporaryDirectory folder; auto snapshot=fixture(); auto files=artifacts();
    files[0].comparison.passed=false; files[0].comparison.coverageMismatches=1;
    files[0].comparison.diagnostic="source-parity-mismatch coverage=1";
    require(writeNativeRegressionReport(folder.path,"mismatch",snapshot,files),"failed parity remains reportable");
    auto report=readJson(folder.path);
    require(string(report.at("technicalStatus"))=="success" && string(report.at("sourceParityStatus"))=="fail" &&
        string(report.at("overallStatus"))=="needs-review","source mismatch does not mask execution success or accept visuals");
    files=artifacts(); files[1]=NativeRegressionCaseArtifacts{};
    require(writeNativeRegressionReport(folder.path,"unavailable",snapshot,files),"unavailable pair report writes");
    report=readJson(folder.path);
    require(string(report.at("sourceParityStatus"))=="not-measured" && string(report.at("overallStatus"))=="needs-review","missing comparison requires review");
    files[1].sourceCompared=true; files[1].comparison.diagnostic="source-extent-mismatch";
    require(writeNativeRegressionReport(folder.path,"invalid pair",snapshot,files),"invalid comparison diagnostic report writes");
    report=readJson(folder.path);
    require(string(report.at("cases").as_array()[1].as_object().at("sourceParityStatus"))=="not-measured","invalid pair is not mislabeled pass or measured mismatch");
    snapshot.result=NativeRegressionResult::Failed;
    require(writeNativeRegressionReport(folder.path,"technical fail",snapshot,artifacts()),"technical failure writes");
    report=readJson(folder.path);
    require(string(report.at("overallStatus"))=="failed" && string(report.at("sourceParityStatus"))=="pass","measured source pass cannot override technical failure");

    NativeRegressionSnapshot pending; pending.run=37; pending.cases[0].token={37,1}; pending.cases[1].token={37,2};
    pending.cases[1].kind=NativeRegressionCase::SelfDepth;
    pending.cases[0].observedStages=1; pending.cases[0].evidence[0]=fixture().cases[0].evidence[0];
    pending.cases[0].evidence[1].physical=987654321;
    require(writeNativeRegressionReport(folder.path,"pending",pending,{}),"pending snapshot with unavailable expected metadata writes");
    report=readJson(folder.path);
    require(string(report.at("overallStatus"))=="pending" && string(report.at("technicalStatus"))=="pending","pending remains pending");
    require(report.at("cases").as_array()[0].as_object().at("evidence").as_array().size()==1 &&
        report.at("cases").as_array()[1].as_object().at("evidence").as_array().empty(),"only actually observed stages serialized");
    require(read(folder.path/"report.json").find("987654321")==std::string::npos,"unused evidence slots never fabricated into report");
    pending.result=NativeRegressionResult::Blocked; pending.cases[0].result=NativeRegressionResult::Blocked;
    require(writeNativeRegressionReport(folder.path,"preflight blocked",pending,{}),"blocked preflight writes without requiring an admitted source");
    report=readJson(folder.path); require(string(report.at("overallStatus"))=="blocked","blocked status retained");
}
static void rejectedEvidenceReport()
{
    TemporaryDirectory folder; auto snapshot=fixture(); auto files=artifacts();
    snapshot.result=NativeRegressionResult::Failed; snapshot.activeCase=1;
    auto& item=snapshot.cases[1]; item.result=NativeRegressionResult::Failed;
    item.observedStages=2; item.nextStage=NativeRegressionStage::Main; item.hasRejectedEvent=true;
    item.rejectedEvent=item.evidence[2]; item.rejectedEvent.complete=false;
    item.rejectedEvent.owned=0; item.rejectedEvent.unsupported=1;
    item.evidence[2].physical=987654321;
    copyNativeRegressionDiagnostic(item.rejectionReason,"regression-stage-incomplete");
    setNativeRegressionEventDiagnostic(item.rejectedEvent,"impostor-depth-noncanonical-uv <script>\"&'\nUTF8:\xC3\xA5");
    std::string diagnostic;
    require(writeNativeRegressionReport(folder.path,"rejected Main",snapshot,files,&diagnostic),"failed Main observation report writes independently of accepted evidence");
    auto report=readJson(folder.path); const auto& cases=report.at("cases").as_array(); const auto& failed=cases[1].as_object();
    require(cases[0].as_object().at("rejectedEvent").is_null(),"successful case has no invented rejected observation");
    require(number(failed.at("observedStages"))==2 && failed.at("evidence").as_array().size()==2 &&
        string(failed.at("nextStage"))=="main","rejected Main does not increase observed or serialized accepted stages");
    const auto& rejected=failed.at("rejectedEvent").as_object(); const auto& observed=rejected.at("event").as_object();
    require(!rejected.at("accepted").as_bool() && string(rejected.at("reason"))=="regression-stage-incomplete" &&
        string(observed.at("diagnostic"))==std::string(item.rejectedEvent.diagnostic.data()),
        "JSON preserves the rejection category separately from exact bounded producer detail");
    require(string(observed.at("stage"))=="main" && !observed.at("complete").as_bool() && number(observed.at("owned"))==0 &&
        number(observed.at("unsupported"))==1 && number(observed.at("sceneImageImports"))==0 &&
        number(observed.at("identity").as_object().at("generation"))==item.identity.generation,
        "rejected evidence keeps real identity, completeness, census and zero import observations");
    require(string(report.at("technicalStatus"))=="failed" && string(report.at("overallStatus"))=="failed" &&
        string(report.at("visualStatus"))=="not-evaluated" && string(report.at("fullSceneParityStatus"))=="not-measured",
        "reporting a failure cannot advance technical or visual acceptance");
    require(read(folder.path/"report.json").find("987654321")==std::string::npos,
        "unused accepted evidence remains excluded even when a separate rejection exists");
    const auto html=read(folder.path/"report.html");
    require(html.find("Rejected stage observation")!=std::string::npos && html.find("not counted as an accepted stage")!=std::string::npos &&
        html.find("<script>")==std::string::npos && html.find("&lt;script&gt;&quot;&amp;&#39;")!=std::string::npos,
        "HTML names rejected evidence and safely escapes producer detail independently of accepted-stage evidence");
    const auto beforeJson=read(folder.path/"report.json"),beforeHtml=html;
    for(unsigned invalid=0;invalid<5;++invalid) {
        auto bad=snapshot; auto& changed=bad.cases[1];
        if(invalid==0) changed.result=NativeRegressionResult::Success;
        else if(invalid==1) ++changed.rejectedEvent.token.run;
        else if(invalid==2) changed.rejectedEvent.stage=NativeRegressionStage::Final;
        else if(invalid==3) changed.observedStages=4;
        else changed.rejectionReason.fill(0);
        require(!writeNativeRegressionReport(folder.path,"invalid rejection",bad,files,&diagnostic) &&
            diagnostic=="native-regression-report-inconsistent-rejected-event",
            "inconsistent rejection cannot be laundered into a report as accepted or unrelated evidence");
        require(read(folder.path/"report.json")==beforeJson && read(folder.path/"report.html")==beforeHtml,
            "rejected inconsistent metadata preserves existing report files");
    }
    item.rejectedEvent.diagnostic.fill('X');
    require(writeNativeRegressionReport(folder.path,"bounded rejection",snapshot,files),"an unterminated fixed producer array remains bounded report data");
    report=readJson(folder.path);
    require(string(report.at("cases").as_array()[1].as_object().at("rejectedEvent").as_object().at("event").as_object().at("diagnostic")).size()==128,
        "report serialization never reads past the fixed producer diagnostic buffer");
}
static void invalidAndStorage()
{
    TemporaryDirectory folder; auto snapshot=fixture(); auto files=artifacts(); std::string diagnostic;
    require(writeNativeRegressionReport(folder.path,"baseline",snapshot,files),"rejection baseline writes");
    const auto beforeJson=read(folder.path/"report.json"),beforeHtml=read(folder.path/"report.html");
    const std::array<const char*,8> unsafe{{"../other.bmp","C:\\other.bmp","https://host/a.bmp","x/y.bmp","x\\y.bmp","x\".bmp",".hidden.bmp","source.html"}};
    for(const auto* filename:unsafe) {
        auto changed=files; changed[0].finalImage=filename;
        require(!writeNativeRegressionReport(folder.path,"unsafe",snapshot,changed,&diagnostic) && !diagnostic.empty(),"unsafe image source rejects");
        require(read(folder.path/"report.json")==beforeJson && read(folder.path/"report.html")==beforeHtml,"invalid input preserves both existing reports");
    }
    auto badSnapshot=snapshot; badSnapshot.cases[0].observedStages=5;
    require(!writeNativeRegressionReport(folder.path,"bad stage count",badSnapshot,files,&diagnostic),"evidence overflow rejects instead of truncating or inventing stages");
    auto badFiles=files; badFiles[0].comparison.colorMaxError[2]=(std::numeric_limits<double>::quiet_NaN)();
    require(!writeNativeRegressionReport(folder.path,"nonfinite",snapshot,badFiles,&diagnostic),"nonfinite statistic cannot produce invalid JSON");
    badFiles=files; badFiles[0].comparison.depthMaxSteps=-1;
    require(!writeNativeRegressionReport(folder.path,"negative",snapshot,badFiles,&diagnostic),"negative error statistic rejects");
    badFiles=files; badFiles[0].comparison.coverageMismatches=1;
    require(!writeNativeRegressionReport(folder.path,"inconsistent",snapshot,badFiles,&diagnostic),"caller cannot label mismatch counters passing");
    require(!writeNativeRegressionReport(folder.path,std::string(4097,'a'),snapshot,files,&diagnostic),"unbounded label rejects before serialization");
    require(!writeNativeRegressionReport(folder.path/"not-created","missing",snapshot,files,&diagnostic),"missing directory reports failure");
    require(!std::filesystem::exists(folder.path/"not-created"),"reporter creates no directories");
    require(!writeNativeRegressionReport({},"empty",snapshot,files,&diagnostic),"empty directory rejects");
    std::filesystem::remove(folder.path/"report.json"); std::filesystem::create_directory(folder.path/"report.json");
    require(!writeNativeRegressionReport(folder.path,"storage error",snapshot,files,&diagnostic) && !diagnostic.empty(),"directory at report file path reports storage failure");
}
} // namespace native_regression_report_test

int main()
{
    namespace test=native_regression_report_test;
    try {
        test::exactReport(); test::statusesAndPending(); test::rejectedEvidenceReport(); test::invalidAndStorage();
        std::cout<<"Native regression report CPU PASS checks="<<test::checks
            <<" jsonRoundTrip=1 escapedHtml=1 acceptedVisuals=0 fullSceneComparisons=0 GPU=0\n";
        return 0;
    }
    catch(const std::exception& failure) {
        std::cerr<<"Native regression report CPU FAIL checks="<<test::checks<<": "<<failure.what()<<'\n'; return 1;
    }
}
