// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private UV-only ABI/sampling test. Reuse the actual-water fixture/owners,
// not its old position-correction candidate. No live water parity certification.
#define FIREDODO_WATER_RASTER_FIXTURE_ONLY
#include "firedodo_water_raster_stage_test.cpp"
#undef FIREDODO_WATER_RASTER_FIXTURE_ONLY
#include <iomanip>

namespace {
const std::string uvFields=R"(
    nointerpolation float4 uvOrigin:TEXCOORD11;
    nointerpolation float4 uvBase0:TEXCOORD12;
    nointerpolation float4 uvBase1:TEXCOORD13;
    nointerpolation float4 uvDx0:TEXCOORD14;
    nointerpolation float4 uvDx1:TEXCOORD15;
    nointerpolation float4 uvDy0:TEXCOORD16;
    nointerpolation float4 uvDy1:TEXCOORD17;
)";
std::string uvOutput(std::string input,bool geometry) {
    const auto close=input.rfind('}'); require(close!=std::string::npos,"actual water varying declaration");
    input.insert(close,uvFields+(geometry?"uint primitive:SV_PrimitiveID;\n":""));
    if(geometry) input.replace(input.find("VSOut"),5,"UvOut");
    return input;
}
std::string uvGeometry(const std::string& declaration) {
    return declaration+uvOutput(declaration,true)+R"(
float2 grid(float4 p) {
    precise float2 scale=float2(160.5,98.5);
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    return round(window*256)/256;
}
bool strictInside(float4 p) {
    return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;
}
UvOut forward(VSOut v,uint primitive) {
    UvOut o=(UvOut)0;
    o.position=v.position; o.normal=v.normal; o.bigWave=v.bigWave; o.littleWave=v.littleWave;
    o.viewPosition=v.viewPosition; o.worldView=v.worldView; o.tangent=v.tangent;
    o.reference=v.reference; o.varyingLight=v.varyingLight;
    o.waveLinear0=v.waveLinear0; o.waveLinear1=v.waveLinear1; o.primitive=primitive;
    o.uvOrigin.xy=grid(v.position); return o;
}
[maxvertexcount(3)] void uvPass(triangle VSOut v[3],uint primitive:SV_PrimitiveID,inout TriangleStream<UvOut> stream) {
    for(uint i=0;i<3;++i) stream.Append(forward(v[i],primitive)); stream.RestartStrip();
}
[maxvertexcount(3)] void uvCorrect(triangle VSOut v[3],uint primitive:SV_PrimitiveID,inout TriangleStream<UvOut> stream) {
    bool admitted=true;
    for(uint i=0;i<3;++i) admitted=admitted && strictInside(v[i].position)
        && all(isfinite(v[i].bigWave)) && all(isfinite(v[i].littleWave));
    precise float2 s0=grid(v[0].position),s1=grid(v[1].position),s2=grid(v[2].position);
    precise float2 q1=s1-s0,q2=s2-s0;
    precise float area=q1.x*q2.y-q1.y*q2.x;
    admitted=admitted && all(isfinite(s0)) && all(isfinite(s1)) && all(isfinite(s2)) && isfinite(area) && area!=0;
    float4 b0=0,b1=0,dx0=0,dx1=0,dy0=0,dy1=0;
    if(admitted) {
        precise float4 f00=float4(v[0].bigWave,v[0].littleWave.xy)/v[0].position.w;
        precise float4 f10=float4(v[1].bigWave,v[1].littleWave.xy)/v[1].position.w;
        precise float4 f20=float4(v[2].bigWave,v[2].littleWave.xy)/v[2].position.w;
        precise float4 f01=float4(v[0].littleWave.zw,1,0)/v[0].position.w;
        precise float4 f11=float4(v[1].littleWave.zw,1,0)/v[1].position.w;
        precise float4 f21=float4(v[2].littleWave.zw,1,0)/v[2].position.w;
        b0=f00; b1=f01;
        dx0=((f10-f00)*q2.y-(f20-f00)*q1.y)/area;
        dy0=((f20-f00)*q1.x-(f10-f00)*q2.x)/area;
        dx1=((f11-f01)*q2.y-(f21-f01)*q1.y)/area;
        dy1=((f21-f01)*q1.x-(f11-f01)*q2.x)/area;
        admitted=all(isfinite(b0)) && all(isfinite(b1)) && all(isfinite(dx0)) &&
            all(isfinite(dx1)) && all(isfinite(dy0)) && all(isfinite(dy1));
    }
    for(uint vertexIndex=0;vertexIndex<3;++vertexIndex) {
        UvOut o=forward(v[vertexIndex],primitive);
        if(admitted) {
            o.uvOrigin=float4(s0,1,0); o.uvBase0=b0; o.uvBase1=b1;
            o.uvDx0=dx0; o.uvDx1=dx1; o.uvDy0=dy0; o.uvDy1=dy1;
        }
        stream.Append(o);
    }
    stream.RestartStrip();
}
)";
}
std::string uvPixel(std::string source,const std::string& declaration) {
    const auto start=source.find(declaration); require(start!=std::string::npos,"private PS input extension site");
    source.replace(start,declaration.size(),uvOutput(declaration,false));
    const auto entry=source.find("PSOut ps(VSOut input"); require(entry!=std::string::npos,"retained water PS entry");
    source.replace(entry,8,"PSOut retainedPs"); // Body below is retained without edits.
    source+=R"(
bool replaceWave(inout VSOut v) {
    if(v.uvOrigin.z!=1) return false;
    precise float2 pixelLocation=float2(v.position.x,197-v.position.y);
    precise float2 delta=pixelLocation-v.uvOrigin.xy;
    precise float4 n0=v.uvBase0+v.uvDx0*delta.x+v.uvDy0*delta.y;
    precise float4 n1=v.uvBase1+v.uvDx1*delta.x+v.uvDy1*delta.y;
    if(!all(isfinite(n0)) || !all(isfinite(n1)) || n1.z<=0) return false;
    // Keep the plane evaluation precise, but do not propagate a precise final
    // quotient through mutable input waves into the retained sampling body.
    float4 u0=n0/n1.z;
    float2 u1=n1.xy/n1.z;
    if(!all(isfinite(u0)) || !all(isfinite(u1))) return false;
    v.bigWave=u0.xy; v.littleWave=float4(u0.zw,u1); return true;
}
PSOut uvPs(VSOut input,uint primitive:SV_PrimitiveID) {
    replaceWave(input); return retainedPs(input,primitive);
}
PSOut badUvPs(VSOut input,uint primitive:SV_PrimitiveID) {
    if(replaceWave(input)) input.bigWave.x+=.25; // Deliberate sampling/model error.
    return retainedPs(input,primitive);
}
)";
    return source;
}
struct UvPipelines : Pipelines {
    std::array<Com<ID3D12PipelineState>,2> uvFeedback;
    UvPipelines(ID3D12Device* device):Pipelines(device) {
        const std::string source=nativeWaterShader();
        const auto start=source.find("struct VSOut {"),end=source.find("VSOut vs(",start);
        require(start!=std::string::npos && end!=std::string::npos,"actual VSOut extraction");
        const std::string declaration=source.substr(start,end-start);
        const auto gs=uvGeometry(declaration),ps=uvPixel(source,declaration);
        const auto pass=compile(gs,"uvPass","gs_5_0"),correct=compile(gs,"uvCorrect","gs_5_0");
        const auto wrapped=compile(ps,"uvPs","ps_5_0"),bad=compile(ps,"badUvPs","ps_5_0");
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(unsigned s=2;s<=4;++s) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
            const auto& geometryBlob=s==4?pass:correct; const auto& pixelBlob=s==3?bad:wrapped;
            pd.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
            pd.GS={geometryBlob->GetBufferPointer(),geometryBlob->GetBufferSize()};
            pd.PS={pixelBlob->GetBufferPointer(),pixelBlob->GetBufferSize()};
            pd.InputLayout={layout,3}; pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
            pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=8;
            for(unsigned p=0;p<8;++p) { pd.RTVFormats[p]=DXGI_FORMAT_R32G32B32A32_FLOAT;
                pd.BlendState.RenderTarget[p].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; }
            pd.DSVFormat=DXGI_FORMAT_D32_FLOAT; pd.DepthStencilState.DepthEnable=TRUE;
            pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
            pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            state[s].Reset();
            require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&state[s]))),"UV-only actual VS/wrapped water PS raster");
            if(s==3) continue;
            // Private reference payload stores snapped corner xy + admission.
            // All original clip and raw six-wave components remain unchanged.
            const D3D12_SO_DECLARATION_ENTRY entries[]={
                {0,"SV_Position",0,0,4,0},{0,"TEXCOORD",11,0,3,0},
                {0,"TEXCOORD",0,0,2,0},{0,"TEXCOORD",1,0,4,0}};
            const UINT stride=13*sizeof(float);
            pd.PS={}; pd.StreamOutput={entries,4,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};
            pd.NumRenderTargets=0; for(auto& format:pd.RTVFormats) format=DXGI_FORMAT_UNKNOWN;
            pd.DSVFormat=DXGI_FORMAT_UNKNOWN; pd.DepthStencilState={};
            require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&uvFeedback[s==2?1:0]))),
                "SO companion shares exact actual VS/private GS blobs");
        }
    }
};
struct UvFixture : Fixture {
    WaterReferenceDrawConstants constants{};
    unsigned scenario=0;
    UvFixture(unsigned permutation,unsigned variant):Fixture(permutation),scenario(variant) {
        constants=syntheticConstants(snapshot);
        if(!variant) return;
        // A stronger independent sensitivity population: world span64 while
        // retaining the original variable perspective W and clip geometry.
        std::array<WaterVertex,triangles*3> vertices{};
        std::array<std::uint32_t,triangles*3> indices{};
        for(unsigned t=0;t<triangles;++t) for(unsigned v=0;v<3;++v) {
            for(unsigned c=0;c<3;++c) vertices[t*3+v].position[c]=positions[t][v][c]*64;
            vertices[t*3+v].normal={0,0,1}; vertices[t*3+v].uv={float(v)*.5f,float(t)*.125f};
            indices[t*3+v]=order[t]*3+(v+permutation)%3;
        }
        std::array<SkyTextureSnapshot,2> textures{};
        for(unsigned t=0;t<2;++t) {
            auto& texture=textures[t]; texture.resource=801+t; texture.role=SkyTextureRole::Environment;
            texture.format=SkyTextureFormat::LinearRGBA8; texture.u=texture.v=SkyTextureWrap::Repeat;
            texture.filter=SkyTextureFilter::Linear;
            std::vector<unsigned char> pixels(64*64*4);
            for(unsigned y=0;y<64;++y) for(unsigned x=0;x<64;++x) {
                const unsigned at=(y*64+x)*4;
                pixels[at]=static_cast<unsigned char>(64+(x*11+y*3+t*17)%128);
                pixels[at+1]=static_cast<unsigned char>(64+(y*13+x*5+t*19)%128);
                pixels[at+2]=255; pixels[at+3]=255;
            }
            texture.mips={{64,64,std::move(pixels)}}; texture.revision=skyTextureContentRevision(texture);
        }
        WaterDrawSource draw; draw.resource=811; draw.revision=821; draw.vertices=vertices.data();
        draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
        WaterParameters params; params.blendFactor=.35f; params.phaseTime=17;
        params.waveDirection1={.7f,.3f}; params.waveDirection2={.2f,.8f}; params.normalScale={2,2,2};
        require(snapshot.capture({823,827,829,839},&draw,1,textures.data(),2,params)==WaterCheck::Ready,"perspective/high-frequency actual-wave fixture");
        auto matrices=syntheticMatrices();
        for(unsigned c=0;c<3;++c) matrices.modelViewProjection[c*5]=matrices.modelView[c*5]=1.f/64;
        matrices.modelViewProjection[12]/=64; matrices.modelViewProjection[13]/=64;
        const auto packet=waterDrawConstants(matrices,snapshot.parameters(),width,height,0);
        std::copy(packet.begin(),packet.end(),constants.begin());
    }
};
std::vector<NativeWaterVertexOutput> uvCorners(ID3D12Device* device,ID3D12CommandQueue* queue,
    const UvPipelines& pipelines,const UvFixture& fixture,bool corrected) {
    WaterResourceSet resources; WaterReferenceBuffer constants;
    NativeWaterVertexOutputBuffer feedback; CloudCommandContext commands;
    require(SUCCEEDED(resources.create(device,fixture.snapshot)) &&
        SUCCEEDED(constants.update(device,{fixture.constants})) &&
        SUCCEEDED(feedback.create(device,triangles*3)) && SUCCEEDED(commands.create(device,queue)) &&
        SUCCEEDED(commands.begin(pipelines.uvFeedback[corrected?1:0].Get())),"actual VS/private UV SO owners");
    auto* list=commands.list(); list->SetGraphicsRootSignature(pipelines.root.Get());
    list->SetGraphicsRootConstantBufferView(0,constants.address(0));
    list->SetGraphicsRootConstantBufferView(3,resources.lightingAddress());
    require(resources.recordUploads(list),"UV SO actual vertex upload");
    feedback.begin(list); list->DrawIndexedInstanced(triangles*3,1,0,0,0); feedback.end(list);
    require(SUCCEEDED(constants.reserve(commands.fence(),commands.recordingValue())) &&
        SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"UV SO owner retirement");
    resources.retireUploads();
    std::vector<NativeWaterVertexOutput> output;
    require(SUCCEEDED(feedback.copy(output)) && output.size()==triangles*3,"actual VS SO corners/counters");
    return output;
}
bool exactPlane(const std::vector<float>& a,const std::vector<float>& b) {
    return a.size()==b.size() && std::memcmp(a.data(),b.data(),a.size()*sizeof(float))==0;
}
bool exactImage(const Image& a,const Image& b) {
    for(unsigned p=0;p<9;++p) if(!exactPlane(a[p],b[p])) return false;
    return true;
}
double expectedWave(const std::vector<NativeWaterVertexOutput>& corners,unsigned primitive,unsigned channel,unsigned x,unsigned y) {
    const auto* v=&corners[primitive*3];
    // Corrected GS transports the same anchor to every emitted corner.
    // Model independently uses PASS companion's individual chosen grid corners.
    // Reused raster fixture readbacks are TOP-row-first; GS model grid is
    // bottom-row-first. Convert here, not by altering raster/ownership arrays.
    const double sx=x+.5,sy=height-y-.5;
    const double q1x=double(v[1].reference[0])-v[0].reference[0],q1y=double(v[1].reference[1])-v[0].reference[1];
    const double q2x=double(v[2].reference[0])-v[0].reference[0],q2y=double(v[2].reference[1])-v[0].reference[1];
    const double area=q1x*q2y-q1y*q2x; require(std::isfinite(area) && area!=0,"independent nondegenerate actual-wave model");
    const double dx=sx-v[0].reference[0],dy=sy-v[0].reference[1];
    const double l1=(dx*q2y-dy*q2x)/area,l2=(q1x*dy-q1y*dx)/area,l0=1-l1-l2;
    const double weights[]={l0,l1,l2}; double numerator=0,denominator=0;
    for(unsigned i=0;i<3;++i) {
        const double weight=weights[i]/v[i].clip[3]; denominator+=weight;
        numerator+=weight*nativeWaterVertexWaveCoordinates(v[i])[channel];
    }
    require(std::isfinite(denominator) && denominator>0,"positive actual-wave model denominator");
    return numerator/denominator;
}
void checkUv(const Image& baseline,const Image& candidate,const Image& bad,
    const UvFixture& fixture,const std::vector<NativeWaterVertexOutput>& passCorners,unsigned permutation) {
    require(exactPlane(baseline[8],candidate[8]) && exactPlane(baseline[8],bad[8]),"full original D32 preserved");
    unsigned covered=0,applied=0,fallback=0,changedUv=0,changedSampling=0,badRejected=0,badSamplingChanged=0;
    double maxModelError=0,maxUvChange=0,maxSamplingChange=0;
    for(unsigned p=0;p<width*height;++p) {
        const unsigned at=p*4; const float owner=baseline[4][at+2];
        require(candidate[4][at+2]==owner && candidate[4][at+3]==baseline[4][at+3] &&
            bad[4][at+2]==owner && bad[4][at+3]==baseline[4][at+3],"full coverage/primitive/draw IDs exact");
        if(owner==0) {
            for(unsigned plane=0;plane<9;++plane) for(unsigned c=0;c<4;++c)
                require(candidate[plane][at+c]==baseline[plane][at+c] && bad[plane][at+c]==baseline[plane][at+c],
                    "uncovered never counted as agreement");
            continue;
        }
        ++covered; const unsigned primitive=static_cast<unsigned>(owner)-92;
        if(!admitted[fixture.order[primitive]]) {
            ++fallback;
            for(unsigned plane=0;plane<9;++plane)
                require(std::memcmp(&candidate[plane][at],&baseline[plane][at],4*sizeof(float))==0 &&
                    std::memcmp(&bad[plane][at],&baseline[plane][at],4*sizeof(float))==0,"clipped fallback all nine planes exact");
            continue;
        }
        ++applied; double uvChange=0,samplingChange=0,badError=0; bool badSampling=false;
        for(unsigned c=0;c<6;++c) {
            const unsigned plane=c<4?3u:4u,channel=c<4?c:c-4;
            const double reference=expectedWave(passCorners,primitive,c,p%width,p/width);
            maxModelError=std::max(maxModelError,std::abs(candidate[plane][at+channel]-reference));
            badError=std::max(badError,std::abs(bad[plane][at+channel]-reference));
            uvChange=std::max(uvChange,std::abs(double(candidate[plane][at+channel])-baseline[plane][at+channel]));
        }
        // Actual retained PS normal-map samples, wave normal/color. Not live optics.
        for(unsigned plane=0;plane<3;++plane) for(unsigned c=0;c<4;++c) {
            samplingChange=std::max(samplingChange,std::abs(double(candidate[plane][at+c])-baseline[plane][at+c]));
            badSampling=badSampling || bad[plane][at+c]!=candidate[plane][at+c];
        }
        // Non-wave varyings exported by original PS must remain bit-exact.
        for(unsigned plane=5;plane<9;++plane)
            require(std::memcmp(&candidate[plane][at],&baseline[plane][at],4*sizeof(float))==0,"reference/linear waves/raw PS W/depth unchanged");
        changedUv+=uvChange>0; changedSampling+=samplingChange>0; badRejected+=badError>.00025; badSamplingChanged+=badSampling;
        maxUvChange=std::max(maxUvChange,uvChange); maxSamplingChange=std::max(maxSamplingChange,samplingChange);
    }
    require(covered && applied && fallback && changedUv && changedSampling,"non-vacuous actual-wave and retained sampling sensitivity");
    std::cout<<std::setprecision(17)<<"WaterUvShader scenario="<<fixture.scenario<<" permutation="<<permutation<<" covered="<<covered<<" applied="<<applied
        <<" clippedExact="<<fallback<<" changedUv="<<changedUv<<" changedActualSampling="<<changedSampling
        <<" maxUvChange="<<maxUvChange<<" maxSamplingChange="<<maxSamplingChange<<" maxIndependentModelError="<<maxModelError
        <<" badUvRejected="<<badRejected<<" badUvSamplingChanged="<<badSamplingChanged
        <<" fullCoverageOwnerD32Exact=1 actualVSBlobShared=1 originalPSBodyRetained=1 sameWrappedPSForPassCorrection=1 inactiveOriginalSamplingBitParity=1"
        <<" syntheticInputMode=0 liveOpticsAdmission=0 productionAccepted=0"<<std::endl;
    require(maxModelError<=.00025 && badRejected==applied && badSamplingChanged>0,"actual six-wave model and deliberate sampling-coordinate rejection");
}
} // namespace

#ifndef FIREDODO_WATER_UV_SHADER_FIXTURE_ONLY
int main() {
    Com<ID3D12Debug> debug; const bool enabled=SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if(enabled) debug->EnableDebugLayer();
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue; Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"native UV shader device");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"private actual UV queue");
    device.As(&info); UvPipelines pipelines(device.Get());
    for(unsigned scenario=0;scenario<2;++scenario) for(unsigned permutation=0;permutation<2;++permutation) {
        UvFixture fixture(permutation,scenario);
        const auto originalCorners=uvCorners(device.Get(),queue.Get(),pipelines,fixture,false);
        const auto candidateCorners=uvCorners(device.Get(),queue.Get(),pipelines,fixture,true);
        const auto repeatCorners=uvCorners(device.Get(),queue.Get(),pipelines,fixture,true);
        require(std::memcmp(candidateCorners.data(),repeatCorners.data(),candidateCorners.size()*sizeof(NativeWaterVertexOutput))==0,
            "UV SO retired repeat exact");
        for(unsigned i=0;i<triangles*3;++i) {
            const auto& corner=candidateCorners[i];
            std::cout<<"WaterUvShaderCorner scenario="<<scenario<<" permutation="<<permutation<<" corner="<<i
                <<" clip="<<corner.clip[0]<<','<<corner.clip[1]<<','<<corner.clip[2]<<','<<corner.clip[3]
                <<" admitted="<<corner.reference[2]<<std::endl;
            require(std::memcmp(originalCorners[i].clip.data(),candidateCorners[i].clip.data(),4*sizeof(float))==0 &&
                std::memcmp(originalCorners[i].bigWave.data(),candidateCorners[i].bigWave.data(),2*sizeof(float))==0 &&
                std::memcmp(originalCorners[i].littleWave.data(),candidateCorners[i].littleWave.data(),4*sizeof(float))==0,
                "actual VS original clip/raw six-wave bits preserved through UV GS");
            require(originalCorners[i].reference[2]==0 && candidateCorners[i].reference[2]==float(admitted[fixture.order[i/3]]),
                "GPU gate/strip association for every actual VS corner");
        }
        const auto baseline=render(device.Get(),queue.Get(),pipelines,fixture,0,false,&fixture.constants);
        const auto pass=render(device.Get(),queue.Get(),pipelines,fixture,1,false,&fixture.constants);
        const auto extendedPass=render(device.Get(),queue.Get(),pipelines,fixture,4,false,&fixture.constants);
        const auto candidate=render(device.Get(),queue.Get(),pipelines,fixture,2,false,&fixture.constants);
        const auto bad=render(device.Get(),queue.Get(),pipelines,fixture,3,false,&fixture.constants);
        inspect(baseline,fixture,"UV-original"); inspect(candidate,fixture,"UV-candidate");
        for(unsigned plane=0;plane<9;++plane) {
            unsigned changes=0; double maximum=0;
            for(std::size_t i=0;i<baseline[plane].size();++i) {
                changes+=std::memcmp(&baseline[plane][i],&extendedPass[plane][i],sizeof(float))!=0;
                maximum=std::max(maximum,std::abs(double(baseline[plane][i])-extendedPass[plane][i]));
            }
            std::cout<<std::setprecision(17)<<"WaterUvShaderPass scenario="<<scenario<<" permutation="<<permutation<<" plane="<<plane<<" originalGSExact="<<exactPlane(baseline[plane],pass[plane])
                <<" extendedPassChangedChannels="<<changes<<" maxDelta="<<maximum<<std::endl;
        }
        require(exactImage(baseline,pass),"original vs original-GS pass all nine planes bit-exact");
        require(exactImage(baseline,extendedPass),"inactive UV wrapper preserves ORIGINAL sampling and all nine planes bit-exact");
        checkUv(baseline,candidate,bad,fixture,originalCorners,permutation);
        const auto repeat=render(device.Get(),queue.Get(),pipelines,fixture,2,false,&fixture.constants);
        const auto restore=render(device.Get(),queue.Get(),pipelines,fixture,0,false,&fixture.constants);
        require(exactImage(candidate,repeat) && exactImage(baseline,restore),"actual sampling retired repeat/original restore exact");
        std::cout<<"WaterUvShaderRetirement scenario="<<scenario<<" permutation="<<permutation<<" SORepeatExact=1 rasterRepeatExact=1 originalRestoredExact=1"<<std::endl;
    }
    unsigned errors=0;
    if(info) for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"read UV shader debug messages");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            ++errors; std::cerr<<message->pDescription<<std::endl;
        }
    }
    std::cout<<"WaterUvShaderDebug enabled="<<enabled<<" errors="<<errors<<std::endl;
    require(errors==0,"zero actual UV shader validation errors");
    std::cout<<"[PASS] Private actual-water VS/retained PS-body UV-only ABI and normal-map sampling; synthetic geometry/resources, NOT live optics/GL parity or production fix"<<std::endl;
}
#endif
