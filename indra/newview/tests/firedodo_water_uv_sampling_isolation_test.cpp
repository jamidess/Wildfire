// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private shader compiler/sampling isolation. No production renderer changes.
#define FIREDODO_WATER_UV_SHADER_FIXTURE_ONLY
#include "firedodo_water_uv_shader_test.cpp"
#undef FIREDODO_WATER_UV_SHADER_FIXTURE_ONLY
#include <sstream>

namespace {
struct IsolationPipelines : UvPipelines {
    Com<ID3DBlob> passBlob;
    IsolationPipelines(ID3D12Device* device):UvPipelines(device) {
        const std::string source=nativeWaterShader();
        const auto start=source.find("struct VSOut {"),end=source.find("VSOut vs(",start);
        require(start!=std::string::npos && end!=std::string::npos,"isolation actual VSOut");
        passBlob=compile(uvGeometry(source.substr(start,end-start)),"uvPass","gs_5_0");
    }
    void usePixel(ID3D12Device* device,ID3DBlob* ps,bool originalSignature) {
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
        pd.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        const auto& geometryBlob=originalSignature?geometry[0]:passBlob;
        pd.GS={geometryBlob->GetBufferPointer(),geometryBlob->GetBufferSize()};
        pd.InputLayout={layout,3}; pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
        pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=8;
        for(unsigned p=0;p<8;++p) { pd.RTVFormats[p]=DXGI_FORMAT_R32G32B32A32_FLOAT;
            pd.BlendState.RenderTarget[p].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; }
        pd.DSVFormat=DXGI_FORMAT_D32_FLOAT; pd.DepthStencilState.DepthEnable=TRUE;
        pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        state[4].Reset();
        const auto hr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&state[4]));
        if(FAILED(hr)) {
            Com<ID3D12InfoQueue> messages; device->QueryInterface(IID_PPV_ARGS(&messages));
            if(messages) for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
                SIZE_T size=0; messages->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
                auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
                if(SUCCEEDED(messages->GetMessage(i,message,&size))) std::cerr<<message->pDescription<<std::endl;
            }
        }
        require(SUCCEEDED(hr),"isolation exact VS/GS with chosen PS");
    }
};
std::vector<std::string> instructions(ID3DBlob* shader) {
    Com<ID3DBlob> disassembly;
    require(SUCCEEDED(D3DDisassemble(shader->GetBufferPointer(),shader->GetBufferSize(),0,nullptr,&disassembly)),"private compiled shader disassembly");
    std::istringstream input(std::string(static_cast<const char*>(disassembly->GetBufferPointer()),disassembly->GetBufferSize()));
    std::vector<std::string> result; std::string line;
    while(std::getline(input,line)) if(!line.empty() && line[0]!='/' && line.find("dcl_")==std::string::npos && line.find("ps_5_0")==std::string::npos)
        result.push_back(line);
    return result;
}
void compareSampling(const Image& baseline,const Image& candidate,unsigned variant,unsigned scenario,unsigned permutation) {
    for(unsigned plane=1;plane<9;++plane) if(plane!=2)
        require(exactPlane(baseline[plane],candidate[plane]),"isolation UV/owners/reference/full D32 remain bit-exact");
    bool changed=false;
    for(unsigned plane: {0u,2u}) {
        unsigned channels=0,pixels=0; double maximum=0;
        for(unsigned p=0;p<width*height;++p) {
            bool pixelChanged=false;
            for(unsigned c=0;c<4;++c) {
                const unsigned at=p*4+c;
                const bool different=std::memcmp(&baseline[plane][at],&candidate[plane][at],sizeof(float))!=0;
                channels+=different; pixelChanged=pixelChanged || different;
                maximum=std::max(maximum,std::abs(double(baseline[plane][at])-candidate[plane][at]));
            }
            pixels+=pixelChanged;
        }
        changed=changed || channels>0;
        std::cout<<std::setprecision(17)<<"WaterUvIsolation variant="<<variant<<" scenario="<<scenario<<" permutation="<<permutation
            <<" plane="<<plane<<" changedPixels="<<pixels<<" changedChannels="<<channels<<" maxDelta="<<maximum
            <<" nonSamplingPlanesOriginalExact=1"<<std::endl;
    }
    if(variant<3 || variant>=5) require(!changed,"original/no-op and confined-precision inactive sampling stay exact");
    else require(changed,"historical precision leak remains a non-vacuous negative control");
}
} // namespace

int main() {
    Com<ID3D12Debug> debug; const bool enabled=SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if(enabled) debug->EnableDebugLayer();
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue; Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"sampling isolation native device");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"sampling isolation queue");
    device.As(&info); IsolationPipelines pipelines(device.Get());
    const std::string original=nativeWaterShader();
    const auto start=original.find("struct VSOut {"),end=original.find("VSOut vs(",start);
    const auto declaration=original.substr(start,end-start);
    std::string extended=original; extended.replace(start,declaration.size(),uvOutput(declaration,false));
    std::string noop=extended;
    const auto entry=noop.find("PSOut ps(VSOut input"); require(entry!=std::string::npos,"no-op entry rename");
    noop.replace(entry,8,"PSOut retainedPs");
    noop+="\nPSOut noopPs(VSOut input,uint primitive:SV_PrimitiveID) { return retainedPs(input,primitive); }\n";
    std::string leaked=uvPixel(original,declaration);
    for(const char* marker:{"float4 u0=","float2 u1="}) {
        const auto at=leaked.find(marker); require(at!=std::string::npos,"historical quotient precision control");
        leaked.insert(at,"precise ");
    }
    std::string branch=leaked;
    branch+=R"(
PSOut branchPs(VSOut input,uint primitive:SV_PrimitiveID) {
    [branch] if(input.uvOrigin.z!=1) return retainedPs(input,primitive);
    replaceWave(input); return retainedPs(input,primitive);
}
)";
    std::string noQuotientPrecision=leaked;
    for(const char* marker:{"precise float4 u0=","precise float2 u1="}) {
        const auto at=noQuotientPrecision.find(marker); require(at!=std::string::npos,"private quotient precision control");
        noQuotientPrecision.erase(at,8);
    }
    std::string noPrivatePrecision=uvPixel(original,declaration);
    const auto correctionStart=noPrivatePrecision.find("bool replaceWave("); require(correctionStart!=std::string::npos,"private precision control start");
    for(auto at=noPrivatePrecision.find("precise ",correctionStart);at!=std::string::npos;at=noPrivatePrecision.find("precise ",at))
        noPrivatePrecision.erase(at,8);
    const std::array<Com<ID3DBlob>,7> shaders={{pipelines.pixel,compile(extended,"ps","ps_5_0"),
        compile(noop,"noopPs","ps_5_0"),compile(leaked,"uvPs","ps_5_0"),compile(branch,"branchPs","ps_5_0"),
        compile(noQuotientPrecision,"uvPs","ps_5_0"),compile(noPrivatePrecision,"uvPs","ps_5_0")}};
    const auto baseInstructions=instructions(shaders[0].Get());
    for(unsigned variant=0;variant<shaders.size();++variant) {
        const auto ops=instructions(shaders[variant].Get());
        unsigned samples=0,mad=0,preciseOps=0;
        for(std::size_t i=0;i<ops.size();++i) {
            mad+=ops[i].find("mad ")!=std::string::npos; preciseOps+=ops[i].find("[precise")!=std::string::npos;
            if(ops[i].find("sample")!=std::string::npos && samples++<6)
                std::cout<<"WaterUvIsolationSampling variant="<<variant<<" instruction="<<ops[i]
                    <<" next="<<(i+1<ops.size()?ops[i+1]:"<end>")<<" after="<<(i+2<ops.size()?ops[i+2]:"<end>")<<std::endl;
        }
        unsigned mismatch=0,logged=0;
        for(std::size_t i=0;i<std::max(ops.size(),baseInstructions.size());++i) {
            const auto a=i<baseInstructions.size()?baseInstructions[i]:"<end>";
            const auto b=i<ops.size()?ops[i]:"<end>";
            if(a!=b) { ++mismatch; if(variant==3 && logged++<12)
                std::cout<<"WaterUvIsolationInstruction index="<<i<<" baseline="<<a<<" wrapped="<<b<<std::endl; }
        }
        std::cout<<"WaterUvIsolationBytecode variant="<<variant<<" originalInstructions="<<baseInstructions.size()
            <<" candidateInstructions="<<ops.size()<<" positionalInstructionDifferences="<<mismatch<<" instructionTextExact="<<(ops==baseInstructions)
            <<" sampleInstructions="<<samples<<" madInstructions="<<mad<<" preciseInstructions="<<preciseOps<<std::endl;
        pipelines.usePixel(device.Get(),shaders[variant].Get(),variant==0);
        for(unsigned scenario=0;scenario<2;++scenario) for(unsigned permutation=0;permutation<2;++permutation) {
            UvFixture fixture(permutation,scenario);
            const auto baseline=render(device.Get(),queue.Get(),pipelines,fixture,0,false,&fixture.constants);
            const auto candidate=render(device.Get(),queue.Get(),pipelines,fixture,4,false,&fixture.constants);
            compareSampling(baseline,candidate,variant,scenario,permutation);
            const auto repeat=render(device.Get(),queue.Get(),pipelines,fixture,4,false,&fixture.constants);
            require(exactImage(candidate,repeat),"isolation retired repeat all nine planes exact");
        }
    }
    unsigned errors=0;
    if(info) for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"isolation debug message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            ++errors; std::cerr<<message->pDescription<<std::endl;
        }
    }
    std::cout<<"WaterUvIsolationDebug enabled="<<enabled<<" errors="<<errors<<std::endl;
    require(errors==0,"isolation validation errors zero");
    std::cout<<"[PASS] Inactive private water UV compiler/sampling isolation; no live optics or production change"<<std::endl;
}
