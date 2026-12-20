// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_default_probe_profile_capture.h"
#include <functional>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void need(bool good,const char* message)
{
    if(!good) throw std::runtime_error(message);
    ++checks;
}
struct Api
{
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
    std::function<void(std::uint32_t,int,const char* const*,std::uint32_t*)> glGetUniformIndices;
    std::function<void(std::uint32_t,int,const std::uint32_t*,std::uint32_t,int*)> glGetActiveUniformsiv;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<std::uint32_t()> glGetError;
};
struct Mock
{
    Api api;
    int current=17,linked=1,type=0x1404,count=1,location=6,value=1;
    bool inactive=false;
    unsigned queries=0,reads=0,errorAt=0,throwAt=0,errorReads=0;
    std::vector<std::uint32_t> errors;
    void query()
    {
        ++queries;
        if(queries==errorAt) errors.push_back(0x502);
        if(queries==throwAt) throw std::runtime_error("mock query exception");
    }
    Mock()
    {
        api.glGetIntegerv=[this](std::uint32_t pname,int* out) {
            query(); need(pname==0x8b8d,"queries current program"); *out=current;
        };
        api.glGetProgramiv=[this](std::uint32_t program,std::uint32_t pname,int* out) {
            query(); need(program==17 && pname==0x8b82,"queries expected program link"); *out=linked;
        };
        api.glGetUniformIndices=[this](std::uint32_t program,int size,const char* const*,std::uint32_t* out) {
            query(); need(program==17 && size==1,"queries one uniform index"); *out=inactive?0xffffffffu:4u;
        };
        api.glGetActiveUniformsiv=[this](std::uint32_t program,int size,const std::uint32_t* index,std::uint32_t pname,int* out) {
            query(); need(program==17 && size==1 && *index==4,"queries actual active scalar metadata");
            need(pname==0x8a37 || pname==0x8a38,"queries type or count"); *out=pname==0x8a37?type:count;
        };
        api.glGetUniformLocation=[this](std::uint32_t program,const char*) {
            query(); need(program==17,"queries expected uniform location"); return location;
        };
        api.glGetUniformiv=[this](std::uint32_t program,int at,int* out) {
            query(); ++reads; need(program==17 && at==location && at>=0,"reads valid scalar location"); *out=value;
        };
        api.glGetError=[this]() {
            ++errorReads;
            if(errors.empty()) return std::uint32_t(0);
            const auto result=errors.front(); errors.erase(errors.begin()); return result;
        };
    }
    Mock(const Mock&)=delete;
    Mock& operator=(const Mock&)=delete;
};
DefaultProbeCubeSnapshotScope validScope()
{
    DefaultProbeCubeSnapshotScope result;
    result.defaultSourceCube=true; result.shaderLevel=3;
    result.refmapLevel="0"; result.linkedDefinesObserved=true;
    return result;
}
void reject(Mock& mock,const DefaultProbeCubeSnapshotScope& scope,const char* reason=nullptr)
{
    DefaultProbeCubeSnapshotObservation output{true,true,1};
    std::string diagnostic;
    need(!captureDefaultProbeCubeSnapshot(mock.api,17,scope,output,diagnostic),"invalid capture rejected");
    need(!output.captured && !output.uniformActive && output.cubeSnapshot==-1,"rejection clears prior publication");
    need(!diagnostic.empty() && (!reason || diagnostic==reason),"rejection has exact stage diagnostic");
}
void run()
{
    const auto scope=validScope();
    DefaultProbeCubeSnapshotObservation output;
    std::string diagnostic="stale diagnostic";
    Mock active;
    need(captureDefaultProbeCubeSnapshot(active.api,17,scope,output,diagnostic) && output.captured &&
        output.uniformActive && output.cubeSnapshot==1 && diagnostic.empty(),"active linked integer one accepted");
    need(active.queries==7 && active.reads==1,"active scalar reads only after validated type count and location");
    Mock absent; absent.inactive=true; absent.location=-1;
    need(captureDefaultProbeCubeSnapshot(absent.api,17,scope,output,diagnostic) && output.captured &&
        !output.uniformActive && output.cubeSnapshot==1,"compiled no-consumer profile uses witnessed actual cube domain");
    need(absent.queries==4 && absent.reads==0,"inactive uniform makes no metadata or value reads");
    auto higherLevel=scope; higherLevel.shaderLevel=4;
    Mock higher; higher.inactive=true; higher.location=-1;
    need(captureDefaultProbeCubeSnapshot(higher.api,17,higherLevel,output,diagnostic),
        "class3 or higher source profile preserves default-only inactive-uniform support");
    for(unsigned member=0;member<5;++member)
    {
        auto consumed=scope;
        if(member==0) consumed.ssrDefined=true;
        if(member==1) consumed.sunShadowDefined=true;
        if(member==2) consumed.spotShadowDefined=true;
        if(member==3) consumed.hasSunShadowDefined=true;
        if(member==4) consumed.hasShadowsFeature=true;
        Mock missing; missing.inactive=true; missing.location=-1;
        reject(missing,consumed,"default-probe-cube-inactive-with-compiled-consumer");
        need(missing.reads==0,"compiled consumer cannot use absent-uniform fallback");
        Mock present;
        need(captureDefaultProbeCubeSnapshot(present.api,17,consumed,output,diagnostic),
            "active integer one still proves cube suppression with compiled consumers");
    }
    for(unsigned missing=0;missing<4;++missing)
    {
        auto invalid=scope;
        if(missing==0) invalid.defaultSourceCube=false;
        if(missing==1) invalid.shaderLevel=2;
        if(missing==2) invalid.refmapLevel="1";
        if(missing==3) invalid.linkedDefinesObserved=false;
        Mock mock; mock.inactive=true; mock.location=-1;
        reject(mock,invalid,"default-probe-invalid-linked-source-scope");
        need(mock.queries==0,"invalid source scope rejects before any GL query");
    }
    for(const char* level:{"","00","0 ","-1","3"})
    {
        auto invalid=scope; invalid.refmapLevel=level; Mock mock;
        reject(mock,invalid,"default-probe-invalid-linked-source-scope");
    }
    for(int value:{-1,0,2})
    {
        Mock mock; mock.value=value;
        reject(mock,scope,"default-probe-cube-active-value-not-one");
    }
    for(int type:{0x1406,0x8b56,0x8b53}) // FLOAT, BOOL, INT_VEC2
    {
        Mock mock; mock.type=type;
        reject(mock,scope,"default-probe-cube-uniform-type-or-count");
        need(mock.reads==0,"non-int scalar cannot reach destination read");
    }
    for(int count:{0,2,-1})
    {
        Mock mock; mock.count=count;
        reject(mock,scope,"default-probe-cube-uniform-type-or-count");
        need(mock.reads==0,"array or invalid count cannot overrun scalar destination");
    }
    for(int location:{-1,-2})
    {
        Mock mock; mock.location=location;
        reject(mock,scope,"default-probe-cube-active-location-missing");
        need(mock.reads==0,"negative active location cannot read a value");
    }
    for(int location:{0,6,-2})
    {
        Mock mock; mock.inactive=true; mock.location=location;
        reject(mock,scope,"default-probe-cube-inactive-location-mismatch");
    }
    Mock wrongProgram; wrongProgram.current=18;
    reject(wrongProgram,scope,"default-probe-current-program-mismatch");
    Mock unlinked; unlinked.linked=0;
    reject(unlinked,scope,"default-probe-program-unlinked");
    Mock dirty; dirty.errors={0x502,0x500};
    reject(dirty,scope,"default-probe-profile-upstream-error");
    need(dirty.queries==0 && dirty.errorReads==1 && dirty.errors.size()==1 && dirty.errors[0]==0x500,
        "upstream error rejects immediately and does not drain remaining errors");
    for(unsigned fail=1;fail<=7;++fail)
    {
        Mock mock; mock.errorAt=fail;
        reject(mock,scope);
        need(mock.queries==fail,"every active query error stops immediately without another observation");
    }
    for(unsigned fail=1;fail<=4;++fail)
    {
        Mock mock; mock.inactive=true; mock.location=-1; mock.errorAt=fail;
        reject(mock,scope);
        need(mock.queries==fail && mock.reads==0,"inactive query errors never become evidence of absence");
    }
    for(unsigned fail=1;fail<=7;++fail)
    {
        Mock mock; mock.throwAt=fail;
        reject(mock,scope,"default-probe-profile-api-exception");
    }
    for(unsigned entry=0;entry<7;++entry)
    {
        Mock mock;
        if(entry==0) mock.api.glGetIntegerv={};
        if(entry==1) mock.api.glGetProgramiv={};
        if(entry==2) mock.api.glGetUniformIndices={};
        if(entry==3) mock.api.glGetActiveUniformsiv={};
        if(entry==4) mock.api.glGetUniformLocation={};
        if(entry==5) mock.api.glGetUniformiv={};
        if(entry==6) mock.api.glGetError={};
        reject(mock,scope,"default-probe-missing-profile-entry-point");
        need(mock.queries==0,"missing API rejects before partial GL observation");
    }
    Mock noProgram;
    need(!captureDefaultProbeCubeSnapshot(noProgram.api,0,scope,output,diagnostic) &&
        !output.captured && output.cubeSnapshot==-1 && !noProgram.queries,"zero program fails atomically");
}
}
int main()
{
    try
    {
        run();
        for(const char* level:{"1","2","3"})
        {
            LocalProbeCubeSnapshotScope scope;scope.actualLocalSourceCube=true;
            scope.linked.shaderLevel=3;scope.linked.linkedDefinesObserved=true;scope.linked.refmapLevel=level;
            DefaultProbeCubeSnapshotObservation output;std::string diagnostic;
            Mock active;
            need(captureLocalProbeCubeSnapshot(active.api,17,scope,output,diagnostic)&&output.uniformActive,
                "local source active cube scalar observed");
            Mock inactive;inactive.inactive=true;inactive.location=-1;
            need(captureLocalProbeCubeSnapshot(inactive.api,17,scope,output,diagnostic)&&!output.uniformActive&&output.cubeSnapshot==1,
                "local source linker omission requires actual source invocation and absent consumers");
            scope.linked.ssrDefined=true;
            need(!captureLocalProbeCubeSnapshot(inactive.api,17,scope,output,diagnostic),"local missing cube with SSR consumer rejects");
            scope.linked.ssrDefined=false;scope.actualLocalSourceCube=false;
            need(!captureLocalProbeCubeSnapshot(inactive.api,17,scope,output,diagnostic),"local ordinary camera cannot certify inactive cube");
            scope.actualLocalSourceCube=true;scope.linked.refmapLevel="0";
            need(!captureLocalProbeCubeSnapshot(inactive.api,17,scope,output,diagnostic),"local scope cannot admit default profile");
        }
        std::cout<<"[PASS] default probe linked cube profile CPU capture: "<<checks<<" checks\n";
        return 0;
    }
    catch(const std::exception& failure)
    {
        std::cerr<<"[FAIL] "<<failure.what()<<'\n';
        return 1;
    }
}
