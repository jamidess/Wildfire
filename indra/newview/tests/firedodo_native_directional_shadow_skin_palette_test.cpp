// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the established hardware/context and independent raster/PCF/HDR oracles.
// Their renamed entry points are not executed; no fixture or production state is changed.
#define main stockLinkedFixtureMain
#pragma warning(push)
// A reused native fixture declares global `size`; the GL metadata helper's
// unrelated local active-array `size` is intentionally scoped inside its query.
#pragma warning(disable:4716 4459)
#include "firedodo_gl_directional_shadow_linked_test.cpp"
#pragma warning(pop)
#undef main
#define main nativeDirectionalFixtureMain
#include "firedodo_native_directional_shadow_test.cpp"
#undef main
#include "../firedodo_native_simple.h"

struct PaletteApi:Api {
    PFNGLGETACTIVEUNIFORMPROC glGetActiveUniform=entry<PFNGLGETACTIVEUNIFORMPROC>("glGetActiveUniform");
};
using Packed=std::array<float,4>;
using GlJoint=std::array<float,12>;
using GlPalette=std::array<GlJoint,SkinPalette::maxJoints>;
static GlJoint glJoint(float x=0,float y=0,float z=0) {
    return {{1,0,0,x,0,1,0,y,0,0,1,z}};
}
static std::vector<double> paletteState() {
    std::vector<double> result;
    for(auto name:{GL_CURRENT_PROGRAM,GL_DRAW_FRAMEBUFFER_BINDING,GL_READ_FRAMEBUFFER_BINDING,
        GL_VERTEX_ARRAY_BINDING,GL_ARRAY_BUFFER_BINDING,GL_ELEMENT_ARRAY_BUFFER_BINDING,
        GL_ACTIVE_TEXTURE,GL_TEXTURE_BINDING_2D,GL_PIXEL_PACK_BUFFER_BINDING,GL_PACK_ALIGNMENT,
        GL_DEPTH_FUNC,GL_FRONT_FACE,GL_CULL_FACE_MODE,GL_CLIP_ORIGIN,GL_CLIP_DEPTH_MODE}) {
        GLint value=0; glGetIntegerv(name,&value); result.push_back(value);
    }
    for(auto name:{GL_BLEND,GL_DEPTH_TEST,GL_DEPTH_CLAMP,GL_CULL_FACE,GL_SCISSOR_TEST,GL_POLYGON_OFFSET_FILL}) result.push_back(glIsEnabled(name));
    GLboolean write=0; glGetBooleanv(GL_DEPTH_WRITEMASK,&write); result.push_back(write);
    return result;
}
struct StockCasterFixture {
    PaletteApi& api; GLuint program=0,color=0,depth=0,fbo=0,vao=0,vbo=0;
    GLint position=-1,weights=-1;
    explicit StockCasterFixture(PaletteApi& a):api(a) {
        glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST); glEnable(GL_DEPTH_CLAMP); glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthFunc(GL_LESS); glDepthMask(GL_TRUE); glDepthRange(0,1); glFrontFace(GL_CCW);
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        api.glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE); glViewport(0,0,size,size);
        glPixelStorei(GL_PACK_ALIGNMENT,4);
        api.glCreateTextures(GL_TEXTURE_2D,1,&color); api.glTextureStorage2D(color,1,GL_RGBA32F,size,size);
        api.glCreateTextures(GL_TEXTURE_2D,1,&depth); api.glTextureStorage2D(depth,1,GL_DEPTH_COMPONENT24,size,size);
        api.glCreateFramebuffers(1,&fbo); api.glNamedFramebufferTexture(fbo,GL_COLOR_ATTACHMENT0,color,0);
        api.glNamedFramebufferTexture(fbo,GL_DEPTH_ATTACHMENT,depth,0);
        api.glNamedFramebufferDrawBuffer(fbo,GL_COLOR_ATTACHMENT0); api.glNamedFramebufferReadBuffer(fbo,GL_COLOR_ATTACHMENT0);
        require(api.glCheckNamedFramebufferStatus(fbo,GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"stock tail caster owned D24 FBO");
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao);
        api.glGenBuffers(1,&vbo); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        program=shadowProgram(api,Kind::Opaque,true,false); api.glUseProgram(program);
        position=api.glGetAttribLocation(program,"position"); weights=api.glGetAttribLocation(program,"weight4");
        require(position>=0&&weights>=0,"stock linked actual rigged caster attributes");
        const auto unit=identity();
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"projection_matrix"),1,GL_FALSE,unit.data());
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_FALSE,unit.data());
    }
    void upload(const GlPalette& palette,GLsizei count) {
        api.glUseProgram(program); const auto location=api.glGetUniformLocation(program,"matrixPalette[0]");
        require(location>=0,"linked global110 palette location");
        api.glUniformMatrix3x4fv(location,count,GL_FALSE,palette[0].data());
        require(glGetError()==GL_NO_ERROR,"stock exact short/full matrixPalette upload");
    }
    SkinPalette captureEffective() {
        const auto before=paletteState(); SkinPalette owned; std::string diagnostic;
        const bool ok=captureDirectionalShadowSkinPalette(api,program,owned,diagnostic);
        if(!ok) std::cerr<<"palette capture: "<<diagnostic<<std::endl;
        require(ok&&owned.joints.size()==110&&owned.valid(),"capture all actual linked110 finite matrix entries");
        require(paletteState()==before&&glGetError()==GL_NO_ERROR,"effective palette read leaves GL scene/context/bindings unchanged");
        return owned;
    }
    Caster caster(const SkinPalette& palette,Packed packed) {
        Caster value(-.75f,-.25f,-.5f,.25f,-.5f); value.skinned=true;
        DirectionalShadowDrawState state; GrassDrawMatrices matrices; M4 animation;
        std::vector<std::uint32_t> textures,samplers; std::string diagnostic;
        require(captureDirectionalShadowDrawState(api,program,DirectionalShadowMask::Opaque,true,0,
            state,matrices,animation,textures,samplers,diagnostic,0,true,true,{size,size}),"capture actual linked projection/modelview/raster state");
        value.matrices=std::move(matrices); value.matrices.skin=palette; value.state=state;
        for(auto& vertex:value.vertices) vertex.weights=packed;
        return value;
    }
    std::vector<float> draw(const Caster& value) {
        std::array<float,18> positions{};
        for(unsigned i=0;i<6;++i) for(unsigned c=0;c<3;++c) positions[i*3+c]=value.vertices[value.indices[i]].position[c];
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(positions),positions.data(),GL_STATIC_DRAW);
        api.glEnableVertexAttribArray(static_cast<GLuint>(position));
        api.glVertexAttribPointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,0,nullptr);
        api.glDisableVertexAttribArray(static_cast<GLuint>(weights)); const auto packed=value.vertices[0].weights;
        api.glVertexAttrib4f(static_cast<GLuint>(weights),packed[0],packed[1],packed[2],packed[3]);
        const float clearDepth=1; api.glClearNamedFramebufferfv(fbo,GL_DEPTH,0,&clearDepth);
        api.glUseProgram(program); glDrawArrays(GL_TRIANGLES,0,6);
        std::vector<float> bottomUp(size*size),topDown(size*size);
        glReadPixels(0,0,size,size,GL_DEPTH_COMPONENT,GL_FLOAT,bottomUp.data());
        require(glGetError()==GL_NO_ERROR,"unchanged linked stock rigged draw and D24 depth readback");
        for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x) topDown[y*size+x]=bottomUp[(size-1-y)*size+x];
        return topDown;
    }
    ~StockCasterFixture() {
        api.glUseProgram(0); api.glDeleteProgram(program); api.glBindVertexArray(0);
        api.glDeleteBuffers(1,&vbo); api.glDeleteVertexArrays(1,&vao); api.glBindFramebuffer(GL_FRAMEBUFFER,0);
        api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&color); glDeleteTextures(1,&depth);
    }
};
struct IndexedStockResult { std::vector<float> depth,color; };
static IndexedStockResult drawIndexedStock(StockCasterFixture& stock,const std::vector<GrassVertex>& vertices,
    const std::vector<std::uint16_t>& indices,unsigned offset,unsigned count) {
    auto& api=stock.api; std::vector<std::array<float,7>> data(vertices.size());
    for(std::size_t i=0;i<vertices.size();++i) {
        std::copy(vertices[i].position.begin(),vertices[i].position.end(),data[i].begin());
        std::copy(vertices[i].weights.begin(),vertices[i].weights.end(),data[i].begin()+3);
    }
    api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,stock.vbo);
    api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(data.size()*sizeof(data[0])),data.data(),GL_STATIC_DRAW);
    api.glEnableVertexAttribArray(static_cast<GLuint>(stock.position)); api.glEnableVertexAttribArray(static_cast<GLuint>(stock.weights));
    api.glVertexAttribPointer(static_cast<GLuint>(stock.position),3,GL_FLOAT,GL_FALSE,sizeof(data[0]),nullptr);
    api.glVertexAttribPointer(static_cast<GLuint>(stock.weights),4,GL_FLOAT,GL_FALSE,sizeof(data[0]),reinterpret_cast<const void*>(sizeof(float)*3));
    GLuint elements=0; api.glGenBuffers(1,&elements); api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,elements);
    api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(indices.size()*sizeof(indices[0])),indices.data(),GL_STATIC_DRAW);
    const float clearDepth=1; const V4 clearColor{{.125f,.25f,.375f,.5f}};
    api.glClearNamedFramebufferfv(stock.fbo,GL_DEPTH,0,&clearDepth); api.glClearNamedFramebufferfv(stock.fbo,GL_COLOR,0,clearColor.data());
    api.glUseProgram(stock.program);
    entry<PFNGLDRAWRANGEELEMENTSPROC>("glDrawRangeElements")(GL_TRIANGLES,5,9,static_cast<GLsizei>(count),GL_UNSIGNED_SHORT,
        reinterpret_cast<const void*>(std::size_t(offset)*sizeof(std::uint16_t)));
    IndexedStockResult result; result.depth.resize(size*size); result.color.resize(size*size*4);
    std::vector<float> bottomDepth(size*size),bottomColor(size*size*4);
    glReadPixels(0,0,size,size,GL_DEPTH_COMPONENT,GL_FLOAT,bottomDepth.data()); glReadPixels(0,0,size,size,GL_RGBA,GL_FLOAT,bottomColor.data());
    for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x) {
        result.depth[y*size+x]=bottomDepth[(size-1-y)*size+x];
        for(unsigned c=0;c<4;++c) result.color[(y*size+x)*4+c]=bottomColor[((size-1-y)*size+x)*4+c];
    }
    api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0); api.glDeleteBuffers(1,&elements);
    require(glGetError()==GL_NO_ERROR,"stock indexed repeated-padding draw at nonzero element offset and exact depth/color readback"); return result;
}
static void repeatedIndexPadding(StockCasterFixture& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    GlPalette glPalette; for(auto& joint:glPalette) joint=glJoint(); glPalette[7]=glJoint(.5f,.125f,.25f);
    stock.upload(glPalette,110); const auto palette=stock.captureEffective();
    auto real=stock.caster(palette,{7.75f,109,200,-20});
    std::vector<GrassVertex> fullVertices(12);
    for(unsigned i=0;i<4;++i) fullVertices[5+i]=real.vertices[i];
    fullVertices[9].position={.125f,.25f,0}; fullVertices[9].weights={0,0,0,0};
    // Prefix indices lie outside the advertised range and MUST NOT be read:
    // LLVertexBuffer draws from indices_offset * sizeof(U16), with absolute indices.
    const std::vector<std::uint16_t> padded{65535,3,2,9,9,9,5,7,6,7,8,6,9,9,5,5,9,9};
    const std::vector<std::uint16_t> baseline{65535,3,2,5,7,6,7,8,6};
    const auto stockPadded=drawIndexedStock(stock,fullVertices,padded,3,15);
    const auto stockBaseline=drawIndexedStock(stock,fullVertices,baseline,3,6);
    require(stockPadded.depth==stockBaseline.depth&&stockPadded.color==stockBaseline.color,"actual unchanged stock GL repeated invalid-skin padding adds no pixels/depth/color to real caster");
    const std::vector<std::uint16_t> emptyTape{65535,3,2,9,9,9,9,9,5,5,9,9};
    const auto stockEmpty=drawIndexedStock(stock,fullVertices,emptyTape,3,9);
    for(std::size_t i=0;i<size*size;++i) {
        require(stockEmpty.depth[i]==1,"actual stock all-repeated invalid skin cannot cover depth");
        for(unsigned c=0;c<4;++c) close(stockEmpty.color[i*4+c],V4{{.125f,.25f,.375f,.5f}}[c],"actual stock all-repeated invalid skin cannot cover color",0);
    }
    std::vector<GrassVertex> range(fullVertices.begin()+5,fullVertices.begin()+10);
    std::vector<std::uint32_t> sourceIndices;
    for(unsigned i=0;i<15;++i) {
        std::uint16_t element=0; std::memcpy(&element,reinterpret_cast<const std::uint8_t*>(padded.data())+(3+i)*sizeof(element),sizeof(element));
        require(element>=5&&element<10,"source mirror advertised-range admission before topology filtering"); sourceIndices.push_back(element-5);
    }
    std::vector<std::uint32_t> filtered; std::size_t repeated=0;
    require(filterDirectionalShadowTriangles(sourceIndices,range.size(),filtered,repeated)==GrassCheck::Ready&&repeated==3&&filtered==std::vector<std::uint32_t>{0,2,1,2,3,1},"remove only three repeated-index triangles, preserve exact real caster triangle order from nonzero source offset");
    std::vector<SimpleTextureBatch> groups;
    require(splitSimpleTextureBatch(range,filtered,std::vector<std::uint32_t>(range.size()),1,groups)==GrassCheck::Ready&&groups.size()==1&&groups[0].vertices.size()==4&&groups[0].indices.size()==6,"post-filter compaction excludes zero-weight padding vertex while retaining every real caster corner");
    Caster compact=real;
    std::copy(groups[0].vertices.begin(),groups[0].vertices.end(),compact.vertices.begin()); std::copy(groups[0].indices.begin(),groups[0].indices.end(),compact.indices.begin());
    const auto native=render(device,queue,oneCaster(compact)); const auto original=render(device,queue,oneCaster(real)); unsigned coverage=0;
    for(unsigned c=0;c<4;++c) for(std::size_t i=0;i<size*size;++i) {
        close(native.maps[c][i],stockPadded.depth[i],"filtered native four maps mirror entire actual padded stock indexed tape",.0000002f);
        if(c==0&&stockPadded.depth[i]<1) ++coverage;
    }
    require(coverage==96&&native.maps==original.maps&&native.visibility==original.visibility&&native.lit==original.lit,
        "topological padding removal preserves all four actual native maps, receiver visibility and final HDR bit-exactly");
    filtered={1,2,3}; repeated=99;
    require(filterDirectionalShadowTriangles({4,4,4,4,4,0,0,4,4},5,filtered,repeated)==GrassCheck::Ready&&filtered.empty()&&repeated==3,"all-degenerate tape is successful empty, including live one-vertex/three-index zero-weight shape");
    auto emptyPacket=capture(parameters(),Casts{}); require(emptyPacket.ready()&&emptyPacket.draws().empty(),"all-pruned invocation has valid complete empty four-cascade ownership");
    require(filterDirectionalShadowTriangles({},0,filtered,repeated)==GrassCheck::Ready&&filtered.empty()&&repeated==0,"empty triangle invocation admitted without fabricated geometry");
    require(filterDirectionalShadowTriangles({0,0,1,0,1,0,0,1,1,1,2,3,3,2,1},4,filtered,repeated)==GrassCheck::Ready&&repeated==3&&filtered==std::vector<std::uint32_t>{1,2,3,3,2,1},"all partial-repeat permutations excluded while nondegenerate winding/order remains exact");
    require(filterDirectionalShadowTriangles({0,0},4,filtered,repeated)==GrassCheck::InvalidData&&filtered.empty()&&repeated==0,"malformed triangle tape fails atomically");
    filtered={1,2,3}; repeated=99;
    require(filterDirectionalShadowTriangles({999,999,0},4,filtered,repeated)==GrassCheck::InvalidData&&filtered.empty()&&repeated==0,"even repeated out-of-range triples reject atomically before any pruning");
    require(filterDirectionalShadowTriangles({0,1,2},3,filtered,repeated)==GrassCheck::Ready&&filtered==std::vector<std::uint32_t>{0,1,2}&&repeated==0,"distinct indices are retained without inspecting positions or weakening skin admission");
    Caster invalid=real; for(auto& vertex:invalid.vertices) vertex.weights={0,0,0,0}; auto source=invalid.source(22100);
    std::array<DirectionalShadowCascadeSource,4> sources; for(auto& c:sources) c={true,&source,1}; DirectionalShadowSnapshot packet; GrassCaptureDiagnostic diagnostic;
    require(packet.capture(parameters(),sources,&diagnostic)==GrassCheck::InvalidData&&!packet.ready()&&std::strcmp(diagnostic.attribute,"shadow-skin-weight")==0,
        "actual distinct-index zero-weight caster remains strict FAIL, never dropped or given invented skin");
    std::cout<<"[PASS] Actual indexed stock GL at nonzero offset: all/partial repeated zero-weight padding covers no color/depth; three excluded triangles +96-pixel real caster preserved through exact compaction/four native maps/PCF/HDR; empty succeeds, distinct-index bad skin and malformed/out-of-range remain atomic FAIL"<<std::endl;
}
static void nativeDebugGate(ID3D12InfoQueue* messages) {
    unsigned clear=0,sampler=0,unexpected=0;
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"focused palette debug queue discarded no evidence");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; require(SUCCEEDED(messages->GetMessage(i,nullptr,&bytes)),"palette debug message size");
        std::vector<unsigned char> storage(bytes); auto* m=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(i,m,&bytes)),"palette debug read");
        if(m->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<m->pDescription<<std::endl; require(false,"native palette debug error/corruption"); }
        if(m->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            const bool baseline=std::any_of(legacyMessageRanges.begin(),legacyMessageRanges.end(),[i](const auto& range) { return i>=range.first&&i<range.second; });
            if(baseline&&std::strstr(m->pDescription,"did not pass any clear value to resource creation")) ++clear;
            else if(baseline&&std::strstr(m->pDescription,"ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter")) ++sampler;
            else { ++unexpected; std::cerr<<"Unexpected warning "<<m->ID<<": "<<m->pDescription<<std::endl; }
        }
    }
    require(unexpected==0,"native palette new/unclassified warnings");
    std::cout<<"[PASS] Debug: new/unclassified="<<unexpected<<", errors=0, discarded=0; exact unchanged receiver/lighting call ranges optimized-clear="<<clear<<", noncomparison sampler="<<sampler<<std::endl;
}
static void strictWeightsAndOwnership(const SkinPalette& actual) {
    require(validSkinWeights({7.75f,109,200,-20},110),"positive tail joint and empty globally clamped lanes valid in owned effective110");
    require(!validSkinWeights({7.75f,109,200,-20},2),"old short CPU palette correctly rejects real positive tail reference");
    require(validSkinWeights({-.5f,200.5f,109,0},110),"fract before global floor clamp reads joints0/109");
    require(!validSkinWeights({7,109,200,-20},110),"all-zero fractions remain strictly invalid");
    require(!validSkinWeights({std::numeric_limits<float>::infinity(),0,0,0},110),"nonfinite packed values remain strictly invalid");
    auto old=Caster(); old.skinned=true; old.matrices.skin=actual; old.matrices.skin.joints.resize(2);
    for(auto& vertex:old.vertices) vertex.weights={7.75f,109,200,-20};
    auto source=old.source(22000); std::array<DirectionalShadowCascadeSource,4> cascades;
    for(auto& c:cascades) c={true,&source,1}; DirectionalShadowSnapshot packet; GrassCaptureDiagnostic diagnostic;
    require(packet.capture(parameters(),cascades,&diagnostic)==GrassCheck::InvalidData&&std::strcmp(diagnostic.attribute,"shadow-skin-weight")==0&&!packet.ready(),"old CPU metadata-only palette reproduces exact live capture rejection without changing validator");
    old.matrices.skin=actual; source=old.source(22000);
    require(packet.capture(parameters(),cascades)==GrassCheck::Ready&&packet.draws().size()==4,"same actual caster admits with exact effective linked palette");
    const auto retained=packet.draws()[0].matrices.skin.joints[7]; old.matrices.skin.joints[7].fill(99);
    require(packet.draws()[0].matrices.skin.joints[7]==retained&&packet.draws()[3].matrices.skin.joints[7]==retained,"all four owned draw palettes survive producer mutation");
    std::cout<<"[PASS] Unchanged strict global110/fract-before-clamp/zero-lane validator; exact old short-palette shadow-skin-weight reproduction and corrected deep-owned four-cascade retry"<<std::endl;
}
int main() {
    Context context; PaletteApi api; StockCasterFixture stock(api);
    GlPalette original; for(auto& joint:original) joint=glJoint();
    original[0]=glJoint(-.5f); original[1]=glJoint(-.25f); original[7]=glJoint(.5f,.125f,.25f);
    original[109]=glJoint(.25f,-.25f,-.125f);
    stock.upload(original,2); const auto initial=stock.captureEffective();
    require(initial.joints[7]==GlJoint{}&&initial.joints[109]==GlJoint{},"initial linked tail is actual zero storage, never fabricated identity/last-joint padding");
    stock.upload(original,110); auto shortPalette=original; shortPalette[0]=glJoint(-.375f); shortPalette[1]=glJoint(-.125f);
    shortPalette[7]=glJoint(-99,-99,-99); shortPalette[109]=glJoint(-99,-99,-99);
    stock.upload(shortPalette,2); auto effective=stock.captureEffective();
    require(effective.joints[0]==skinJointFromOpenGL(shortPalette[0])&&effective.joints[1]==skinJointFromOpenGL(shortPalette[1])&&
        effective.joints[7]==skinJointFromOpenGL(original[7])&&effective.joints[109]==skinJointFromOpenGL(original[109]),"short upload preserves exact finite OLD linked tail, distinct from short CPU cache and last joint");
    strictWeightsAndOwnership(effective);
    Com<ID3D12Debug> debugLayer; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugLayer))),"native palette debug interface"); debugLayer->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"native palette DXGI");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"native palette hardware device"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"native palette debug queue");
    require(SUCCEEDED(messages->SetMessageCountLimit(100000)),"retain full native palette diagnostic evidence"); primaryMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native palette direct queue");
    std::vector<Packed> weights{{7.75f,109,200,-20},{110.5f,7,200,-20},{-.5f,109,200,7},
        {-.25f,200.5f,109,0},{std::nextafter(8.f,7.f),109,200,-20}};
    Result decisive;
    for(std::size_t caseIndex=0;caseIndex<weights.size();++caseIndex) {
        auto caster=stock.caster(effective,weights[caseIndex]); const auto reference=stock.draw(caster);
        const auto native=render(device.Get(),queue.Get(),oneCaster(caster)); unsigned covered=0;
        for(unsigned c=0;c<4;++c) for(std::size_t i=0;i<reference.size();++i) {
            close(native.maps[c][i],reference[i],"all four native D32 silhouettes/depth match unchanged linked stock D24 tail/global-clamp skin",.0000002f);
            if(c==0&&reference[i]<1) ++covered;
        }
        require(covered>=48,"tail/global-clamp fixture casts substantial actual native+stock silhouette");
        if(caseIndex==0) decisive=native;
        std::cout<<"[PASS] Stock GL→owned110→four native maps case="<<caseIndex<<" packed="<<weights[caseIndex][0]<<","<<weights[caseIndex][1]<<","<<weights[caseIndex][2]<<","<<weights[caseIndex][3]
            <<" covered="<<covered<<"; independent full-map skin/raster/PCF/HDR oracle and exact receiver MRT/D32 preservation"<<std::endl;
    }
    auto lastJoint=stock.caster(effective,weights[0]); lastJoint.matrices.skin.joints[7]=effective.joints[1];
    const auto invented=render(device.Get(),queue.Get(),oneCaster(lastJoint));
    unsigned changedDepth=0,changedVisibility=0; float hdrDelta=0;
    for(std::size_t i=0;i<size*size;++i) {
        if(decisive.maps[0][i]!=invented.maps[0][i]) ++changedDepth;
        if(std::abs(decisive.visibility[i]-invented.visibility[i])>.01f) ++changedVisibility;
        for(unsigned c=0;c<3;++c) hdrDelta=std::max(hdrDelta,std::abs(decisive.lit[i*4+c]-invented.lit[i*4+c]));
    }
    require(changedDepth>=96&&changedVisibility>=48&&hdrDelta>.05f,"last-joint/invented padding negative is decisively wrong in map silhouette, native visibility and final HDR");
    auto ownedCaster=stock.caster(effective,weights[0]); const auto retained=effective.joints[7];
    original[7]=glJoint(-1,.5f,.5f); stock.upload(original,110); effective.joints.clear();
    require(ownedCaster.matrices.skin.joints[7]==retained,"caster owns actual effective palette after GL program uniform replacement and capture producer destruction");
    const auto after=render(device.Get(),queue.Get(),oneCaster(ownedCaster));
    require(after.maps==decisive.maps&&after.visibility==decisive.visibility&&after.lit==decisive.lit,"retained tail produces bit-identical four maps/native visibility/HDR after linked program is changed");
    std::cout<<"[PASS] No last-joint padding: map pixels="<<changedDepth<<", native visibility pixels="<<changedVisibility<<", HDR negative delta="<<hdrDelta<<"; producer mutation leaves exact owned result"<<std::endl;
    // Independent GL fixture agent's shear/scale/translation example, repeated
    // here through the actual native producer and receiver rather than a mask import.
    GlPalette shear; for(auto& joint:shear) joint=glJoint();
    shear[90]={{.6f,-.1f,0,-.2f,.15f,.7f,0,.1f,0,0,.8f,-.25f}};
    shear[109]={{.8f,.2f,0,.3f,-.05f,.5f,0,-.2f,0,0,1,.15f}};
    stock.upload(shear,110);
    for(unsigned j=0;j<4;++j) shear[j]=glJoint(9.f+j,-8.f-j,.7f);
    stock.upload(shear,4); const auto retainedShear=stock.captureEffective();
    auto sheared=stock.caster(retainedShear,{90.625f,109.375f,0,1});
    sheared.vertices[0].position={-1,-1,.2f}; sheared.vertices[1].position={-1,3,.2f};
    sheared.vertices[2].position={3,-1,.2f}; sheared.vertices[3].position=sheared.vertices[2].position;
    const auto glShear=stock.draw(sheared);
    const auto nativeShear=render(device.Get(),queue.Get(),oneCaster(sheared),parameters(),.75f);
    unsigned shearCoverage=0;
    for(unsigned c=0;c<4;++c) for(std::size_t i=0;i<glShear.size();++i) {
        close(nativeShear.maps[c][i],glShear[i],"GL retained90/109 affine tail matches actual four native maps",.0000002f);
        if(c==0&&glShear[i]<1) { ++shearCoverage; close(glShear[i],.5375f,"independent actual stock weighted shear depth",.0000002f); }
    }
    require(shearCoverage==636,"independent stock90/109 retained affine tail has exact636-pixel native silhouette");
    require(*std::min_element(nativeShear.visibility.begin(),nativeShear.visibility.end())<.5f,"retained affine tail actually shadows native receiver and HDR");
    std::cout<<"[PASS] Independent stock linked90/109 retained affine-tail fixture: four native maps cover636 pixels at D24/D32 depth .5375 after short4 upload; full independent PCF/HDR and receiver ownership preserved"<<std::endl;
    repeatedIndexPadding(stock,device.Get(),queue.Get());
    require(debugErrors==0&&glGetError()==GL_NO_ERROR,"linked GL debug errors/undefined behavior absent"); nativeDebugGate(messages.Get());
    return 0;
}
