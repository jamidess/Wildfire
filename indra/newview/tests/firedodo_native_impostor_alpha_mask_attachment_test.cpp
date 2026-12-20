// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Ordinary static cutout attachments: independent stock GLSL source, real
// indexed CPU meshes, actual native cache/atlas, then planar/depth consumers.
#define FIREDODO_IMPOSTOR_ORIENTATION_GPU_NO_MAIN 1
#include "firedodo_impostor_orientation_gpu_test.cpp"
#undef FIREDODO_IMPOSTOR_ORIENTATION_GPU_NO_MAIN
#include <set>
#include <functional>

namespace mask_attachment_test
{
namespace common=orientation_test;
namespace base=impostor_test;
namespace mesh=impostor_mesh_attachment_test;
namespace source=impostor_simple_attachment_test;
namespace two=impostor_two_attachment_test;
namespace post=impostor_post_test;
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
static void require(bool value,const std::string& text){material::demand(value,text);}
static unsigned checks=0;
static void check(bool value,const char* text){++checks;require(value,text);}
}
#include "firedodo_impostor_mask_attachment_gl_test.h"

namespace mask_attachment_test
{
static constexpr std::array<const char*,8> names{{"cutoff-zero","cutoff-one","vertex-alpha-product","animated-uv-equality",
    "opaque-under-mask","coplanar-mask-order","mirrored-culling","post-eyes-behind-holes"}};
struct Case { unsigned family=0,mode=1; std::vector<Draw> draws; std::vector<base::Fixture> avatar; post::Eyes eyes; bool withPost=false; };
static void image(Draw& draw,unsigned root,unsigned family)
{
    std::vector<base::Pixel> texels(16); const std::array<float,4> alpha{{0,.5f,1,.25f}};
    const std::array<float,3> color=root?std::array<float,3>{{.13f,.73f,.21f}}:std::array<float,3>{{.81f,.12f,.23f}};
    for(unsigned at=0;at<texels.size();++at) texels[at]={{color[0],color[1],color[2],family==0?0.f:alpha[(at+at/4)%4]}};
    draw.mesh.image=frozen_pbr::texture(86001+root,{{0,0,0,0}}); auto& mip=draw.mesh.image.mips[0]; mip.width=mip.height=4;
    mip.bytes.resize(texels.size()*sizeof(base::Pixel)); std::memcpy(mip.bytes.data(),texels.data(),mip.bytes.size());
    draw.mesh.image.filter=SkyTextureFilter::Point; draw.mesh.image.u=SkyTextureWrap::Repeat; draw.mesh.image.v=SkyTextureWrap::Mirror;
    draw.mesh.image.lastMip=0; draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);
}
static Case authored(unsigned family,unsigned mode)
{
    require(family<names.size()&&(mode==1||mode==3),"bounded explicit attachment family and raster mode");
    Case result; result.family=family; result.mode=mode; source::Case original(0); result.avatar=original.body; result.eyes=original.eyes;
    result.withPost=family==7; result.draws.emplace_back(0,true);
    if(family==4||family==5) { result.draws[0].masked=family==5; result.draws.emplace_back(1,true); }
    for(unsigned root=0;root<result.draws.size();++root) {
        auto& draw=result.draws[root]; draw.mesh.cookie=86101+root; draw.mesh.resource=86201+root;
        draw.mesh.pose.modelView=mesh::Mesh(0,family==6).pose.modelView;
        draw.mesh.pose.normalTransform=mesh::Mesh(0,family==6).pose.normalTransform;
        draw.mesh.pose.modelView[3]=0; draw.mesh.pose.modelView[7]=.05f;
        if(family==4&&!root) for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<4;++lane) draw.mesh.pose.modelView[row*4+lane]*=1.2f;
        draw.mesh.pose.modelViewProjection=source::multiply(source::projection(),draw.mesh.pose.modelView);
        draw.mesh.state.cullEnabled=true; draw.mesh.state.cullFace=GL_BACK; draw.mesh.state.frontFace=family==6?GL_CW:GL_CCW;
        draw.mesh.animation=source::identity();
        if(family==3||family==5) { draw.mesh.animation[3]=.1731f+(root?.21f:0.f); draw.mesh.animation[7]=.1137f; }
        for(auto& v:draw.mesh.vertices) { v.color={{255,255,255,static_cast<std::uint8_t>(family==2?128:255)}};
            v.uv={{(v.position[0]+.7f)/1.4f+.137f,(v.position[1]+.7f)/1.4f+.173f}}; }
        draw.cutoff=!draw.masked||family==0?0.f:family==1?1.f:family==2?.3f:.5f;
        draw.mesh.state.minimumAlpha=draw.cutoff; image(draw,root,family);
    }
    for(auto& input:result.avatar) {
        input.state.scope=AvatarDrawScope::ImpostorGeneration;
        if(input.pose.body&&mode==3) input.vertices[0].position[0]=2.5f;
        helpers::metadata(input.pose);
    }
    return result;
}
// Additional sampling regression only. The original sixteen factories above
// stay unchanged. This body has real perspective-W variation and a complete
// asymmetric authored mip chain, visible through the original mask's holes.
static Case mipAuthored(unsigned mode)
{
    auto result=authored(3,mode); auto& body=result.avatar.back();
    const std::array<std::array<float,3>,4> positions{{{{-.8f,-.8f,-1.25f}},{{1.3f,-.8f,-2.75f}},{{-.8f,.8f,-1.25f}},{{1.3f,.8f,-2.75f}}}};
    const std::array<std::array<float,2>,4> uv{{{{.1731f,.2137f}},{{4.1731f,.4137f}},{{.3731f,3.8137f}},{{4.3731f,4.0137f}}}};
    for(unsigned at=0;at<4;++at) { body.vertices[at].position=positions[at]; body.vertices[at].uv=uv[at]; }
    if(mode==3) body.vertices[0].position[0]=2.5f;
    body.image={}; body.image.resource=86601; body.image.revision=1; body.image.format=SkyTextureFormat::LinearRGBA32F;
    body.image.filter=SkyTextureFilter::Trilinear; body.image.u=SkyTextureWrap::Repeat; body.image.v=SkyTextureWrap::Mirror; body.image.lastMip=6;
    for(unsigned level=0;level<7;++level) {
        SkyTextureMip mip; mip.width=mip.height=64u>>level; std::vector<base::Pixel> values;
        for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x)
            values.push_back({{float(32+(31*x+17*y+19*level)%192)/256.f,float(32+(11*x+43*y+37*level)%192)/256.f,
                float(32+(67*x+7*y+23*level)%192)/256.f,1}});
        mip.bytes.resize(values.size()*sizeof(base::Pixel)); std::memcpy(mip.bytes.data(),values.data(),mip.bytes.size()); body.image.mips.push_back(std::move(mip));
    }
    body.image.revision=skyTextureContentRevision(body.image); helpers::metadata(body.pose);
    require(body.image.validate()==SkyTextureCheck::Ready,"additional source owns every original mip to1x1 with literal finite RGBA32F texels");
    return result;
}
// Separate additions: filtering now controls the MASK's discard decision,
// rather than only shading the avatar behind holes. No earlier factory changes.
static Case filteredMaskAuthored(unsigned mode,bool trilinear)
{
    auto result=authored(3,mode); auto& draw=result.draws[0];
    for(auto& v:draw.mesh.vertices) v.uv={{((v.position[0]+.7f)/1.4f)*1.85f+.137f,((v.position[1]+.7f)/1.4f)*1.67f+.173f}};
    auto& image=draw.mesh.image; image={}; image.resource=86701+(trilinear?1:0); image.revision=1;
    image.format=SkyTextureFormat::LinearRGBA32F; image.filter=trilinear?SkyTextureFilter::Trilinear:SkyTextureFilter::Linear;
    image.u=SkyTextureWrap::Repeat; image.v=SkyTextureWrap::Mirror; image.lastMip=6;
    for(unsigned level=0;level<7;++level) {
        SkyTextureMip mip; mip.width=mip.height=64u>>level; std::vector<base::Pixel> values;
        for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x)
            values.push_back({{.81f,.12f,.23f,float((13*x+7*y+11*level)%16)/16.f}});
        mip.bytes.resize(values.size()*sizeof(base::Pixel)); std::memcpy(mip.bytes.data(),values.data(),mip.bytes.size()); image.mips.push_back(std::move(mip));
    }
    image.revision=skyTextureContentRevision(image);
    require(image.validate()==SkyTextureCheck::Ready,"filtered mask owns every original asymmetric alpha mip and its complete literal sampler");
    return result;
}
// Two actual roots with independent spatial poses and physical alpha state.
// The earlier coplanar, equal-cutoff order fixture remains unchanged.
static Case twoRootMaskAuthored(unsigned mode)
{
    auto result=authored(5,mode);
    auto& first=result.draws[0]; first.mesh.pose.modelView[3]=-.15f; first.mesh.pose.modelView[7]=.06f; first.mesh.pose.modelView[11]=-1.2f;
    auto& second=result.draws[1]; second.mesh.pose=mesh::Mesh(1).pose;
    second.mesh.pose.modelView[3]=.2f; second.mesh.pose.modelView[7]=-.08f; second.mesh.pose.modelView[11]=-1.38f;
    for(unsigned root=0;root<2;++root) { auto& draw=result.draws[root];
        draw.cutoff=root?.75f:.375f; draw.mesh.state.minimumAlpha=draw.cutoff;
        draw.mesh.pose.modelViewProjection=source::multiply(source::projection(),draw.mesh.pose.modelView); }
    return result;
}
// A new, separately named setup fixes the first design's missing overlap
// witness. Keep twoRootMaskAuthored and its failed first-run evidence intact.
static Case overlappingRootMaskAuthored(unsigned mode)
{
    auto result=twoRootMaskAuthored(mode); auto& front=result.draws[0];
    front.mesh.pose.modelView={{.8f,0,0,.1f,0,.8f,0,-.08f,0,0,.25f,-.75f,0,0,0,1}};
    front.mesh.pose.normalTransform={{1.25f,0,0,0,0,1.25f,0,0,0,0,4,0}};
    front.mesh.pose.modelViewProjection=source::multiply(source::projection(),front.mesh.pose.modelView);
    // At source pixel153, the retained rear root wins triangle10. The front
    // ray intersects triangle2 at u~.834834,v~.744109 before this exact
    // quarter-period shift, which selects point texel(2,2), literal alpha0.
    front.mesh.animation[3]=.1731f-.25f;
    return result;
}
struct HoleSetupProof
{
    bool insideTriangle=false,frontStrictlyNear=false;
    unsigned texelX=0,texelY=0; float alpha=0;
    json::object report() const {
        return {{"sourcePixel",153},{"frontTriangleId",2},{"rearTriangleId",10},{"sourceNDC",json::array{.1875,-.1875}},
            {"frontTriangleContainsPixel",insideTriangle},{"frontWStrictlyBeforeRear",frontStrictlyNear},
            {"frontTexel",json::array{texelX,texelY}},{"frontTextureAlpha",alpha},{"frontCutoff",.375f}};
    }
};
static HoleSetupProof analyticHoleSetup(const Case& selected)
{
    require(selected.draws.size()==2,"analytic new setup retains exactly the original two indexed mesh roots");
    using V=std::array<double,3>; const auto& front=selected.draws[0]; const auto& original=front.mesh;
    const auto dot=[](const V& a,const V& b) { double sum=0; for(unsigned lane=0;lane<3;++lane)sum+=a[lane]*b[lane]; return sum; };
    const auto minus=[](const V& a,const V& b) { return V{{a[0]-b[0],a[1]-b[1],a[2]-b[2]}}; };
    std::array<V,3> positions{}; std::array<std::array<double,2>,3> uv{};
    for(unsigned corner=0;corner<3;++corner) { const auto& v=original.vertices[original.indices[3+corner]];
        for(unsigned row=0;row<3;++row) { double value=original.pose.modelView[row*4+3];
            for(unsigned lane=0;lane<3;++lane)value+=double(original.pose.modelView[row*4+lane])*v.position[lane]; positions[corner][row]=value; }
        for(unsigned row=0;row<2;++row) uv[corner][row]=double(original.animation[row*4])*v.uv[0]+double(original.animation[row*4+1])*v.uv[1]+original.animation[row*4+3];
    }
    const auto edge0=minus(positions[1],positions[0]),edge1=minus(positions[2],positions[0]);
    const V normal{{edge0[1]*edge1[2]-edge0[2]*edge1[1],edge0[2]*edge1[0]-edge0[0]*edge1[2],edge0[0]*edge1[1]-edge0[1]*edge1[0]}};
    const V ray{{.1875,-.1875,-1}}; const auto divisor=dot(normal,ray); require(divisor!=0,"new authored front triangle intersects the declared original source ray");
    const auto distance=dot(normal,positions[0])/divisor; const V point{{ray[0]*distance,ray[1]*distance,ray[2]*distance}};
    const auto relative=minus(point,positions[0]); const auto aa=dot(edge0,edge0),ab=dot(edge0,edge1),bb=dot(edge1,edge1),pa=dot(relative,edge0),pb=dot(relative,edge1);
    const auto denominator=aa*bb-ab*ab; require(denominator>0,"new authored triangle has nonzero area");
    const auto b=(bb*pa-ab*pb)/denominator,c=(aa*pb-ab*pa)/denominator,a=1-b-c;
    HoleSetupProof result; result.insideTriangle=distance>0&&a>0&&b>0&&c>0;
    const double u=a*uv[0][0]+b*uv[1][0]+c*uv[2][0],v=a*uv[0][1]+b*uv[1][1]+c*uv[2][1];
    const double repeatedU=u-std::floor(u),vPeriod=v-2*std::floor(v/2),mirroredV=vPeriod<=1?vPeriod:2-vPeriod;
    result.texelX=static_cast<unsigned>(std::floor(repeatedU*4)); result.texelY=std::min(3u,static_cast<unsigned>(std::floor(mirroredV*4)));
    require(result.texelX<4&&result.texelY<4,"analytic source sampler selects an original point texel");
    std::memcpy(&result.alpha,original.image.mips[0].bytes.data()+(result.texelY*4+result.texelX)*sizeof(base::Pixel)+3*sizeof(float),sizeof(float));
    std::array<double,2> minimum{{std::numeric_limits<double>::max(),std::numeric_limits<double>::max()}},maximum{};
    for(unsigned root=0;root<2;++root) for(const auto& vertex:selected.draws[root].mesh.vertices) {
        const auto& m=selected.draws[root].mesh.pose.modelViewProjection; double w=m[15]; for(unsigned lane=0;lane<3;++lane)w+=double(m[12+lane])*vertex.position[lane];
        minimum[root]=std::min(minimum[root],w); maximum[root]=std::max(maximum[root],w);
    }
    result.frontStrictlyNear=minimum[0]>0&&maximum[0]<minimum[1];
    require(result.insideTriangle&&result.frontStrictlyNear&&result.texelX==2&&result.texelY==2&&result.alpha==0&&front.cutoff==.375f,
        "analytic original geometry and point sampler prove the new front root covers pixel153 with a strict-near alpha0 hole");
    return result;
}
static ImpostorGenerationSource collect(const Case& selected)
{
    ImpostorGenerationCapture collector; ImpostorGenerationCaptureFlags flags;
    for(unsigned root=0;root<selected.draws.size();++root) {
        flags.approvedSimpleAttachmentCookies[root]=selected.draws[root].mesh.cookie;
        flags.approvedSimpleAttachmentMeshRoots[root]=true;
        flags.approvedSimpleAttachmentAlphaMaskRoots[root]=selected.draws[root].masked;
    }
    flags.attachmentDraws=selected.draws.size(); const ImpostorIdentity identity{1701,1702,1,1703}; const ImpostorCacheStamp stamp{1,1,1};
    const auto camera=source::camera(801); constexpr std::uintptr_t cookie=86301;
    require(collector.arm(801,1703)&&collector.begin(identity,cookie,stamp,{base::side,base::side},flags,&camera),"actual collector admits explicit ordinary-mask roots and original source camera");
    Id serial=0; ImpostorGenerationCensus census; census.complete=true;
    for(bool masked:{false,true}) {
        const auto count=static_cast<std::size_t>(std::count_if(selected.draws.begin(),selected.draws.end(),[&](const Draw& draw){return draw.masked==masked;}));
        if(!count) continue;
        const auto pass=masked?ImpostorGenerationCapturePass::DeferredAlphaMask:ImpostorGenerationCapturePass::DeferredSimple;
        require(collector.beginPass(pass),"physical SIMPLE then MASK families precede rigid/body without synthetic empty families");
        for(const auto& draw:selected.draws) if(draw.masked==masked) {
            const auto original=draw.source(); require(collector.simpleAttachmentDraw(cookie,++serial,draw.mesh.cookie,original,draw.mesh.pose,draw.mesh.state),
                "physical root owns original indexed mask topology, effective material/cutoff and complete transform");
            ++census.simpleAttachmentDraws; census.alphaMaskAttachmentDraws+=masked;
            ++census.simpleAttachmentMeshRoots; ++census.simpleAttachmentMeshDraws;
            census.simpleAttachmentMeshVertices+=draw.mesh.vertices.size(); census.simpleAttachmentMeshIndices+=draw.mesh.indices.size();
        }
        require(collector.endPass(count),"physical source-family census is exact");
    }
    for(const auto pass:{ImpostorGenerationCapturePass::DeferredRigid,ImpostorGenerationCapturePass::DeferredBody}) {
        require(collector.beginPass(pass),"ordinary avatar source boundaries remain complete"); std::size_t count=0;
        for(const auto& input:selected.avatar) if(input.pose.body==(pass==ImpostorGenerationCapturePass::DeferredBody)) {
            const auto original=input.draw(86401+serial); require(collector.deferredDraw(cookie,++serial,original,input.pose),"collector owns original avatar body and eyes behind attachment holes");
            ++count; census.opaqueBodyDraws+=input.pose.body; census.rigidEyeDraws+=!input.pose.body;
        }
        require(collector.endPass(count),"physical rigid/body counts remain exact");
    }
    require(collector.beginPass(ImpostorGenerationCapturePass::DeferredNoop)&&collector.endPass(0),"source no-op boundary is explicit");
    for(unsigned invocation=0;invocation<2;++invocation) {
        const auto pass=invocation?ImpostorGenerationCapturePass::Post1:ImpostorGenerationCapturePass::Post0;
        if(!selected.withPost) { require(collector.beginPass(pass,nullptr,true)&&collector.endPass(0),"both post phases are explicitly witnessed empty"); continue; }
        ImpostorGenerationPostInputs inputs; inputs.lighting=post::alpha::lighting(true); inputs.hasPbr=true; inputs.pbr=post::alpha::accepted::probe();
        require(collector.beginPass(pass,&inputs),"source post pass owns real classic lighting and probe packet");
        for(const auto& eye:selected.eyes[invocation]) { const auto original=eye.draw(86501+serial);
            require(collector.postDraw(cookie,++serial,original,eye.pose),"physical forward eye retains raw45 source and its original depth/alpha state"); }
        require(collector.endPass(selected.eyes[invocation].size()),"each physical eye invocation has complete source census");
        if(invocation) census.postDeferredRepeatEyeDraws=selected.eyes[invocation].size(); else census.postDeferredEyeDraws=selected.eyes[invocation].size();
    }
    require(collector.finish(identity,cookie,census),"complete authored ordinary-mask source transaction finishes atomically"); ImpostorGenerationSource output;
    require(collector.take(output)&&output.valid(),"only complete deep-owned mask source enters native generation");
    std::uint32_t mask=0; for(unsigned at=0;at<selected.draws.size();++at) if(selected.draws[at].masked) mask|=1u<<at;
    require(output.simpleAttachmentAlphaMaskDrawMask==mask&&output.census.alphaMaskAttachmentDraws==census.alphaMaskAttachmentDraws&&
        static_cast<unsigned>(selectImpostorAvatarSourceRaster(output.avatar,output.view).mode)==selected.mode,
        "explicit mask suffix and actual avatar raster selection survive source collection"); return output;
}
static void cpu()
{
    NativeImpostorAtlasImage invalidImage; const std::array<float,8> emptyCutoffs{};
    check(invalidImage.alphaMaskAttachmentDrawMask()==0&&invalidImage.alphaMaskAttachmentCutoffs()==emptyCutoffs,
        "invalid source lease cannot manufacture typed mask identity or cutoffs");
    for(unsigned family=0;family<8;++family) for(unsigned mode:{1u,3u}) {
        const auto selected=authored(family,mode); auto packet=collect(selected);
        check(packet.valid()&&packet.census.alphaMaskAttachmentDraws>0&&packet.simpleAttachmentAlphaMaskDrawMask!=0,"new source explicitly owns ordinary mask draw identity");
        check(packet.simpleAttachment.vertices().size()==6*selected.draws.size()&&packet.simpleAttachment.indices().size()==24*selected.draws.size(),"real indexed noncoplanar attachment topology survives capture");
        auto invalid=packet; invalid.simpleAttachmentAlphaMaskDrawMask|=1u<<selected.draws.size(); check(!invalid.valid(),"mask bits outside actual source draw tape reject");
        invalid=packet; ++invalid.census.alphaMaskAttachmentDraws; check(!invalid.valid(),"forged mask census cannot certify a different physical source");
        invalid=packet; invalid.simpleAttachmentStates.back().minimumAlpha=std::numeric_limits<float>::quiet_NaN(); check(!invalid.valid(),"nonfinite source cutoff rejects before native allocation");
        invalid=packet; invalid.simpleAttachmentStates.back().depthWrite=false; check(!invalid.valid(),"cutout source requires physical D24 writes");
        invalid=packet; invalid.simpleAttachmentStates.back().blendEnabled=true; invalid.simpleAttachmentStates.back().blends[0].enabled=true;
        check(!invalid.valid(),"alpha blend cannot masquerade as the ordinary cutout source");
    }
    for(unsigned mode:{1u,3u}) {
        const auto packet=collect(mipAuthored(mode)); const auto& original=packet.avatar.textures()[packet.avatar.draws().back().textureIndex];
        check(packet.valid()&&original.mips.size()==7&&original.mips.front().width==64&&original.mips.back().width==1&&
            original.lastMip&&*original.lastMip==6&&original.filter==SkyTextureFilter::Trilinear,"additional perspective body retains all seven authored source mip levels");
    }
    for(bool trilinear:{false,true}) for(unsigned mode:{1u,3u}) {
        const auto selected=filteredMaskAuthored(mode,trilinear); const auto packet=collect(selected); const auto& image=packet.simpleAttachment.textures().front();
        check(packet.valid()&&image.mips.size()==7&&image.mips.front().width==64&&image.mips.back().width==1&&image.lastMip&&*image.lastMip==6&&
            image.filter==(trilinear?SkyTextureFilter::Trilinear:SkyTextureFilter::Linear),"additional actual mask owns every authored alpha mip and explicit bilinear/trilinear sampler");
        float minimum=std::numeric_limits<float>::max(),maximum=0;
        for(const auto& v:selected.draws[0].mesh.vertices) { const auto& m=selected.draws[0].mesh.pose.modelViewProjection;
            const float w=m[12]*v.position[0]+m[13]*v.position[1]+m[14]*v.position[2]+m[15]; minimum=std::min(minimum,w); maximum=std::max(maximum,w); }
        check(minimum>0&&maximum-minimum>.5f,"actual mask indexed source has genuine perspective-W variation across its footprint");
    }
    for(unsigned mode:{1u,3u}) {
        const auto selected=twoRootMaskAuthored(mode); const auto packet=collect(selected);
        check(packet.valid()&&packet.census.simpleAttachmentMeshRoots==2&&packet.census.simpleAttachmentMeshDraws==2&&
            packet.simpleAttachmentMeshDrawMask==3&&packet.simpleAttachmentAlphaMaskDrawMask==3&&packet.census.alphaMaskAttachmentDraws==2,
            "complete ordinary mask source owns two separate actual mesh roots and both physical families");
        check(selected.draws[0].mesh.pose.modelView!=selected.draws[1].mesh.pose.modelView&&
            packet.simpleAttachmentStates[0].minimumAlpha==.375f&&packet.simpleAttachmentStates[1].minimumAlpha==.75f,
            "new two-root source retains distinct transforms and original physical cutoff order");
        auto spoof=packet; spoof.simpleAttachmentMeshDrawMask^=2;
        check(!spoof.valid(),"forged second-root mesh family bit cannot reuse a two-mesh source census");
    }
    for(unsigned mode:{1u,3u}) {
        const auto original=twoRootMaskAuthored(mode),selected=overlappingRootMaskAuthored(mode); const auto packet=collect(selected);
        check(packet.valid()&&packet.simpleAttachmentAlphaMaskDrawMask==3&&packet.census.simpleAttachmentMeshRoots==2,
            "new named overlap setup owns both original ordinary mask mesh roots");
        check(selected.draws[1].mesh.pose.modelView==original.draws[1].mesh.pose.modelView&&selected.draws[1].mesh.animation==original.draws[1].mesh.animation&&
            selected.draws[1].mesh.image.mips[0].bytes==original.draws[1].mesh.image.mips[0].bytes&&selected.draws[0].cutoff==.375f&&selected.draws[1].cutoff==.75f,
            "new setup preserves the original rear root and both physical cutoffs");
        const auto proof=analyticHoleSetup(selected); check(proof.insideTriangle&&proof.frontStrictlyNear&&proof.alpha==0,
            "new overlap setup is derived from CPU ray/triangle and literal point-texel math rather than GPU tuning");
    }
    std::cout<<"PASS: ordinary mask attachment CPU="<<checks<<" cases=16 mipCases=2 filteredMaskCases=4 twoRootMaskCases=2 devices=0 GLContexts=0\n";
}
static base::Image render(base::Oracle& stock,StockPrograms& program,post::PostOracle& forward,base::GlTargets& target,
    Case selected,bool indexed,bool opaque=false)
{
    target.bind(); for(const auto& draw:selected.draws) program.draw(draw,indexed,opaque);
    for(const auto& draw:selected.avatar) stock.draw(draw);
    if(selected.withPost) {
        forward.seed(selected.eyes[0][0].state.avatarSkin.palette); post::TargetApi api;
        for(auto& invocation:selected.eyes) {
            std::array<GLuint,2> cubes{}; forward.setup(post::alpha::lighting(true),post::alpha::accepted::probe(),nullptr,cubes);
            ImpostorAvatarDrawBufferScope scope; require(scope.begin(api)&&scope.readyForDraw(),"mask source eye pass routes only diffuse attachment0");
            for(const auto& eye:invocation) (void)forward.eyeDraw(eye);
            require(scope.end(api),"eye source MRT routing restores exactly"); glDeleteTextures(2,cubes.data());
        }
    }
    post::mask(stock); return target.read();
}
static material::Image reference(material::GLMaterial& observer,base::GlTargets& target,const base::Image& original)
{ auto result=common::image(original); common::shaderDepth(observer,target.depth,result); return result; }
static json::object geometryCompare(const std::array<base::Pixel,base::side*base::side>& actual,const MaskGeometryOracle& expected,unsigned roots)
{
    std::array<std::uint64_t,2> coverage{},gradient{}; std::uint64_t mismatches=0; float maximum=0;
    for(unsigned at=0;at<base::side*base::side;++at) {
        const auto& a=actual[at]; const auto& b=expected.owners[at]; bool failed=a[2]!=b[2]||a[3]!=b[3];
        for(unsigned lane=0;lane<4;++lane) require(std::isfinite(a[lane])&&std::isfinite(b[lane]),"all geometry pixels and background are finite");
        if(b[3]==0) failed|=a!=base::Pixel{}||b!=base::Pixel{};
        else { require(b[3]==1&&b[2]>=1&&b[2]<=8*roots&&b[2]==std::floor(b[2]),"independent mask winner owns an exact original triangle ID");
            const auto root=static_cast<unsigned>(b[2]-1)/8; ++coverage[root]; gradient[root]+=std::abs(b[0])>=.00002f||std::abs(b[1])>=.00002f; }
        for(unsigned lane=0;lane<2;++lane) { const auto error=std::abs(a[lane]-b[lane]); maximum=std::max(maximum,error); failed|=error>=.00002f; }
        mismatches+=failed;
    }
    for(unsigned root=0;root<roots;++root) require(coverage[root]&&gradient[root],"every actual indexed root has visible provenance and nonzero independently measured depth gradients");
    return {{"pixels",base::side*base::side},{"mismatchPixels",mismatches},{"gradientBound",.00002f},{"gradientMaxError",maximum},
        {"rootCoverage",json::array{coverage[0],coverage[1]}},{"rootNonzeroGradient",json::array{gradient[0],gradient[1]}}};
}
static std::uint64_t different(const material::Image& a,const material::Image& b)
{
    require(a.width==b.width&&a.height==b.height,"full-pixel independent control has unchanged dimensions"); std::uint64_t count=0;
    for(std::size_t at=0;at<a.depth.size();++at) { bool changed=std::abs(a.depth[at]-b.depth[at])>2.f/16777215.f;
        for(unsigned plane=0;plane<3;++plane) for(unsigned lane=0;lane<4;++lane) changed|=std::abs(a.colors[plane][at][lane]-b.colors[plane][at][lane])>=(plane==2?.00006f:.0041f); count+=changed; }
    return count;
}
static std::uint64_t depthCoverageDifferent(const material::Image& a,const material::Image& b)
{
    require(a.width==b.width&&a.height==b.height,"mask coverage control keeps every original source pixel"); std::uint64_t count=0;
    for(std::size_t at=0;at<a.depth.size();++at) count+=std::abs(a.depth[at]-b.depth[at])>2.f/16777215.f;
    return count;
}
static json::object terminalMetrics(const base::Image& expected,const base::Image& actual)
{
    std::array<std::uint64_t,4> counts{}; std::array<float,4> maximum{};
    std::uint64_t depthCount=0,covered=0; float depthMaximum=0;
    for(unsigned at=0;at<base::side*base::side;++at) {
        for(unsigned plane=0;plane<4;++plane) {
            float error=0; bool finite=true;
            for(unsigned lane=0;lane<4;++lane) {
                const auto a=expected.planes[plane][at][lane],b=actual.planes[plane][at][lane];
                finite&=std::isfinite(a)&&std::isfinite(b); error=std::max(error,std::abs(a-b));
            }
            counts[plane]+=!finite||error>=(plane==2?.00006f:plane==3?.002f:.0041f); maximum[plane]=std::max(maximum[plane],error);
        }
        const auto error=std::abs(expected.depth[at]-actual.depth[at]); depthMaximum=std::max(depthMaximum,error);
        depthCount+=!std::isfinite(expected.depth[at])||!std::isfinite(actual.depth[at])||error>=.00002f;
        covered+=expected.depth[at]<1;
    }
    const bool pass=covered&&depthCount==0&&std::all_of(counts.begin(),counts.end(),[](auto count){return count==0;});
    return {{"status",pass?"pass":"fail"},{"allOriginalPixelsCompared",base::side*base::side},
        {"colorMismatchPixels",json::array{counts[0],counts[1],counts[2],counts[3]}},
        {"colorMaxError",json::array{maximum[0],maximum[1],maximum[2],maximum[3]}},
        {"colorBounds",json::array{.0041f,.0041f,.00006f,.002f}},{"colorMismatchOperator",">="},
        {"depthMismatchPixels",depthCount},{"depthMaxError",depthMaximum},{"depthBound",.00002f},{"depthMismatchOperator",">="},{"referenceCoveredPixels",covered}};
}
static json::object terminal(raster::Files& files,const std::string& name,const base::Image& gl,const base::Image& native)
{
    json::object measured{{"GL",material::save(files,name+"-gl",common::image(gl))},{"native",material::save(files,name+"-native",common::image(native))},
        {"GLEmissive",common::raw(files,name+"-gl-emissive.f32",gl.planes[3].data(),sizeof(gl.planes[3]))},
        {"nativeEmissive",common::raw(files,name+"-native-emissive.f32",native.planes[3].data(),sizeof(native.planes[3]))},
        {"allPixelsCompared",true},{"bounds",json::array{.0041f,.0041f,.00006f,.002f}},{"depthBound",.00002f},{"status","observed"},{"comparison",terminalMetrics(gl,native)}};
    const auto stageName=name+"-stage.json"; const auto stageText=json::serialize(measured);
    files.write(stageName,stageText.data(),stageText.size());
    measured["observation"]=material::proof(stageName,vertex::read(files.directory/stageName,1024u*1024u));
    return measured;
}
static json::object run(raster::Files& files,base::Oracle& stock,StockPrograms& programs,post::PostOracle& forward,
    material::GLMaterial& observer,raster::NativeRaster& native,unsigned family,unsigned mode,bool mipAvatar=false,unsigned filteredMask=0,bool twoRootMask=false)
{
    const auto selected=twoRootMask?overlappingRootMaskAuthored(mode):filteredMask?filteredMaskAuthored(mode,filteredMask==2):mipAvatar?mipAuthored(mode):authored(family,mode); auto packet=collect(selected);
    base::GlTargets atlas(stock,true),indexedTarget(stock,true),controlTarget(stock,true);
    const auto glOriginal=render(stock,programs,forward,atlas,selected,false); const auto glImage=reference(observer,atlas,glOriginal);
    const auto indexed=reference(observer,indexedTarget,render(stock,programs,forward,indexedTarget,selected,true));
    const auto selectorComparison=material::compare(glImage,indexed); require(depth_only_test::passed(selectorComparison),"both real stock texture-selector variants agree at all original source bounds");
    auto uncut=selected; for(auto& draw:uncut.draws) if(draw.masked) { draw.cutoff=0; draw.mesh.state.minimumAlpha=0; }
    const auto uncutImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,uncut,true));
    const auto holes=different(glImage,uncutImage); require(family==0?holes==0:holes>0,"cutoff0 retains zero-alpha equality; positive cutoffs produce observable holes against a full-coverage control");
    auto wrong=selected;
    if(twoRootMask) { std::swap(wrong.draws[0].cutoff,wrong.draws[1].cutoff);
        for(auto& draw:wrong.draws) draw.mesh.state.minimumAlpha=draw.cutoff; }
    else if(family==0) { for(auto& draw:wrong.draws) if(draw.masked) draw.cutoff=.01f; }
    else if(family==2) { for(auto& draw:wrong.draws) for(auto& v:draw.mesh.vertices) v.color[3]=255; }
    else if(family==3) { for(auto& draw:wrong.draws) draw.mesh.animation=source::identity(); }
    else if(family==5) { std::reverse(wrong.draws.begin(),wrong.draws.end()); }
    else { for(auto& draw:wrong.draws) if(draw.masked) draw.cutoff=0; }
    const auto negative=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,wrong,true));
    const auto negativeDifference=different(glImage,negative); require(negativeDifference>0,"independent wrong cutoff, vertex alpha, UV or physical order decisively changes real source pixels");
    const auto opaque=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,selected,true,true));
    const auto opaqueDifference=different(glImage,opaque); require(opaqueDifference>0,"ordinary mask cannot silently use OpaqueSimple material semantics");
    material::Image withoutPostImage; std::uint64_t postDifference=0;
    if(selected.withPost) {
        auto without=selected; without.withPost=false;
        withoutPostImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,without,true));
        postDifference=different(glImage,withoutPostImage);
        require(postDifference>0,"both original physical post-eye invocations produce actual final source pixels behind cutout holes");
    }
    material::Image withoutMipImage,wrongMipImage; std::uint64_t withoutMipDifference=0,wrongMipDifference=0;
    if(mipAvatar) {
        auto without=selected; auto& image=without.avatar.back().image; image.mips.resize(1); image.lastMip=0; image.filter=SkyTextureFilter::Linear;
        image.revision=skyTextureContentRevision(image);
        withoutMipImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,without,true));
        withoutMipDifference=different(glImage,withoutMipImage);
        auto wrongMips=selected; auto& wrongImage=wrongMips.avatar.back().image;
        for(unsigned level=1;level<wrongImage.mips.size();++level) {
            auto& bytes=wrongImage.mips[level].bytes;
            for(std::size_t at=0;at<bytes.size();at+=sizeof(base::Pixel)) {
                base::Pixel pixel{}; std::memcpy(pixel.data(),bytes.data()+at,sizeof(pixel));
                for(unsigned lane=0;lane<3;++lane) pixel[lane]=1-pixel[lane]; std::memcpy(bytes.data()+at,pixel.data(),sizeof(pixel));
            }
        }
        wrongImage.revision=skyTextureContentRevision(wrongImage);
        wrongMipImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,wrongMips,true)); wrongMipDifference=different(glImage,wrongMipImage);
        require(withoutMipDifference>0&&wrongMipDifference>0,"actual visible body shading depends on both original mip filtering and retained higher mip texels");
    }
    material::Image pointMaskImage,baseMaskImage,wrongMaskMipImage; std::uint64_t pointMaskCoverage=0,baseMaskCoverage=0,wrongMaskMipCoverage=0;
    if(filteredMask) {
        auto point=selected; auto& pointImage=point.draws[0].mesh.image; pointImage.filter=SkyTextureFilter::Point; pointImage.mips.resize(1); pointImage.lastMip=0;
        pointImage.revision=skyTextureContentRevision(pointImage);
        pointMaskImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,point,true));
        pointMaskCoverage=depthCoverageDifferent(glImage,pointMaskImage);
        if(filteredMask==2) {
            auto baseOnly=selected; auto& baseImage=baseOnly.draws[0].mesh.image; baseImage.filter=SkyTextureFilter::Linear; baseImage.mips.resize(1); baseImage.lastMip=0;
            baseImage.revision=skyTextureContentRevision(baseImage);
            baseMaskImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,baseOnly,true));
            baseMaskCoverage=depthCoverageDifferent(glImage,baseMaskImage);
            auto wrongMips=selected; auto& wrongImage=wrongMips.draws[0].mesh.image;
            for(unsigned level=1;level<wrongImage.mips.size();++level) { auto& bytes=wrongImage.mips[level].bytes;
                for(std::size_t at=0;at<bytes.size();at+=sizeof(base::Pixel)) { base::Pixel pixel{}; std::memcpy(pixel.data(),bytes.data()+at,sizeof(pixel));
                    pixel[3]=1-pixel[3]; std::memcpy(bytes.data()+at,pixel.data(),sizeof(pixel)); } }
            wrongImage.revision=skyTextureContentRevision(wrongImage);
            wrongMaskMipImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,wrongMips,true));
            wrongMaskMipCoverage=depthCoverageDifferent(glImage,wrongMaskMipImage);
        }
    }
    material::Image swappedPoseImage,withoutSecondImage,withoutFirstImage,frontUncutImage;
    std::uint64_t swappedPoseDifference=0,withoutSecondDifference=0,withoutFirstDifference=0;
    json::value meshFamilySpoof=nullptr;
    if(twoRootMask) {
        auto swapped=selected; std::swap(swapped.draws[0].mesh.pose,swapped.draws[1].mesh.pose);
        swappedPoseImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,swapped,true)); swappedPoseDifference=different(glImage,swappedPoseImage);
        auto withoutSecond=selected; withoutSecond.draws.resize(1);
        withoutSecondImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,withoutSecond,true)); withoutSecondDifference=different(glImage,withoutSecondImage);
        auto withoutFirst=selected; withoutFirst.draws.erase(withoutFirst.draws.begin());
        withoutFirstImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,withoutFirst,true)); withoutFirstDifference=different(glImage,withoutFirstImage);
        auto frontUncut=selected; frontUncut.draws[0].cutoff=0; frontUncut.draws[0].mesh.state.minimumAlpha=0;
        frontUncutImage=reference(observer,controlTarget,render(stock,programs,forward,controlTarget,frontUncut,true));
        auto spoof=packet; spoof.simpleAttachmentMeshDrawMask^=2;
        NativeImpostorAtlas rejectedMesh; std::string diagnostic; const auto before=native.info->GetNumStoredMessages();
        const auto created=rejectedMesh.create(native.device.Get(),native.queue.Get(),spoof,&diagnostic),recorded=rejectedMesh.record();
        const auto after=native.info->GetNumStoredMessages();
        const bool absent=!rejectedMesh.output(0)&&!rejectedMesh.output(1)&&!rejectedMesh.output(2)&&!rejectedMesh.depthOutput()&&
            !rejectedMesh.readbackCommands()&&!rejectedMesh.image().valid();
        require(!spoof.valid()&&created==E_INVALIDARG&&recorded==E_UNEXPECTED&&diagnostic.empty()&&absent&&before==after,
            "a copied second-root mesh family spoof rejects before GPU allocation or commands, never becomes an alternate accepted source");
        meshFamilySpoof=json::object{{"originalMeshDrawMask",packet.simpleAttachmentMeshDrawMask},{"spoofedMeshDrawMask",spoof.simpleAttachmentMeshDrawMask},
            {"retainedMeshRoots",spoof.census.simpleAttachmentMeshRoots},{"retainedMeshDraws",spoof.census.simpleAttachmentMeshDraws},{"packetValid",spoof.valid()},
            {"createHRESULT",created},{"recordHRESULT",recorded},{"diagnostic",diagnostic},{"outputsAbsent",absent},{"debugMessagesAdded",after-before}};
    }
    auto disabled=packet; json::array disabledProjectionFlags;
    for(auto& pose:disabled.view.matrices) { pose.hasSourceProjectionGLZ=false; disabledProjectionFlags.push_back(pose.hasSourceProjectionGLZ); }
    require(disabled.valid()&&selectImpostorAvatarSourceRaster(disabled.avatar,disabled.view).mode==ImpostorAvatarRasterMode::Disabled,
        "missing original source projection metadata keeps the packet valid but disables the guarded avatar raster selection");
    NativeImpostorAtlas rejected; std::string rejectedDiagnostic; const auto messagesBefore=native.info->GetNumStoredMessages();
    const HRESULT rejectedCreate=rejected.create(native.device.Get(),native.queue.Get(),disabled,&rejectedDiagnostic);
    const HRESULT rejectedRecord=rejected.record(); const auto messagesAfter=native.info->GetNumStoredMessages();
    const bool rejectedOutputsAbsent=!rejected.output(0)&&!rejected.output(1)&&!rejected.output(2)&&!rejected.depthOutput()&&!rejected.readbackCommands()&&!rejected.image().valid();
    require(rejectedCreate==E_INVALIDARG&&rejectedDiagnostic=="alpha-mask-source-raster-selection-disabled"&&
        rejectedRecord==E_UNEXPECTED&&rejectedOutputsAbsent&&messagesBefore==messagesAfter,
        "mask source cannot silently use unguarded mode0 or allocate/record GPU work without original projection metadata");
    const json::object disabledGuard{{"packetValid",true},{"selectedMode",0},{"hasSourceProjectionGLZ",std::move(disabledProjectionFlags)},
        {"createHRESULT",rejectedCreate},{"recordHRESULT",rejectedRecord},{"diagnostic",rejectedDiagnostic},{"outputsAbsent",rejectedOutputsAbsent},
        {"debugMessagesAdded",messagesAfter-messagesBefore}};
    auto cache=std::make_unique<NativeImpostorCache>(); ImpostorCacheBudget budget; budget.maxEntries=budget.maxPending=1;
    require(cache->create(native.device.Get(),native.queue.Get(),1703,budget)==S_OK,"actual bounded cache owns a complete ordinary-mask generation");
    const auto identity=packet.identity; const ImpostorCacheStamp stamp{1,1,1}; const auto mask=packet.simpleAttachmentAlphaMaskDrawMask;
    const auto masks=packet.census.alphaMaskAttachmentDraws; const auto inputs=common::sourceInputs(files,packet);
    json::array postInputs;
    if(selected.withPost) for(unsigned invocation=0;invocation<2;++invocation) {
        const auto& pass=packet.avatarPost[invocation]; const auto& geometry=pass.avatar.geometry(); const auto stem="post"+std::to_string(invocation);
        postInputs.push_back(json::object{{"vertices",common::raw(files,stem+"-vertices.bin",geometry.vertices().data(),geometry.vertices().size()*sizeof(GrassVertex))},
            {"indices",common::raw(files,stem+"-indices.bin",geometry.indices().data(),geometry.indices().size()*sizeof(std::uint32_t))},
            {"retainedPalette",common::raw(files,stem+"-palette.bin",pass.avatar.states()[0].avatarSkin.palette.data(),sizeof(pass.avatar.states()[0].avatarSkin.palette))},
            {"lighting",common::raw(files,stem+"-lighting.bin",&pass.lighting,sizeof(pass.lighting))},{"draws",pass.avatar.states().size()},
            {"scope","authored owned source; opaque ABI bytes are hashes only"}});
    }
    two::QueueGate gate(native.device.Get(),native.queue.Get()); const auto submitted=cache->request(packet,stamp);
    if(FAILED(submitted)) ExitProcess(2);
    // No exception may destroy a submitted producer before this exact gate
    // and authoritative completion have retired.
    NativeImpostorAtlasImage image; const bool pending=cache->poll()==E_PENDING&&cache->acquire(identity.avatar,identity.resource,stamp,image)==S_FALSE&&!image.valid();
    packet={}; if(FAILED(gate.fence->Signal(1))) ExitProcess(2); gate.released=true;
    CloudCommandContext drain;
    if(FAILED(drain.create(native.device.Get(),native.queue.Get()))||FAILED(drain.begin())||FAILED(drain.submit())||FAILED(drain.wait(30000))) ExitProcess(2);
    std::size_t published=0,discarded=0;
    require(submitted==S_OK&&pending&&cache->poll(&published,&discarded)==S_OK&&published==1&&!discarded&&
        cache->acquire(identity.avatar,identity.resource,stamp,image)==S_OK&&image.valid()&&image.geometry()&&
        image.alphaMaskAttachmentDrawCount()==masks&&image.simpleAttachmentMeshRootCount()==selected.draws.size()&&image.sourceYMirrored()&&
        image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference,
        "pending mask source cannot publish early; retired lease preserves exact typed source census");
    std::array<float,8> expectedCutoffs{}; for(unsigned at=0;at<selected.draws.size();++at) if(selected.draws[at].masked) expectedCutoffs[at]=selected.draws[at].cutoff;
    const auto retiredCutoffs=image.alphaMaskAttachmentCutoffs();
    require(image.alphaMaskAttachmentDrawMask()==mask&&std::memcmp(retiredCutoffs.data(),expectedCutoffs.data(),sizeof(expectedCutoffs))==0,
        "actual retired lease binds original explicit mask bits and bitwise cutoffs; opaque and absent slots remain zero");
    json::array retiredCutoffValues; for(const auto cutoff:retiredCutoffs) retiredCutoffValues.push_back(cutoff);
    const json::object retiredMask{{"drawMask",image.alphaMaskAttachmentDrawMask()},{"cutoffs",std::move(retiredCutoffValues)}};
    const auto actual=common::image(two::readSource(native.device.Get(),native.queue.Get(),image));
    const auto comparison=material::compare(glImage,actual); MaskGeometryOracle geometry(programs,atlas,selected.draws);
    const auto actualGeometry=mesh::readGeometry(native.device.Get(),native.queue.Get(),image);
    const auto metadata=geometryCompare(actualGeometry,geometry,static_cast<unsigned>(selected.draws.size()));
    std::uint64_t bodyThroughHoles=0,secondThroughFirstHoles=0;
    if(twoRootMask) for(unsigned at=0;at<base::side*base::side;++at) {
        const auto id=geometry.owners[at][2];
        const auto attachmentColor=[](const base::Pixel& color,unsigned root) {
            const std::array<float,3> rgb=root?std::array<float,3>{{.13f,.73f,.21f}}:std::array<float,3>{{.81f,.12f,.23f}};
            for(unsigned lane=0;lane<3;++lane) if(std::abs(color[lane]-rgb[lane])>=.0041f)return false; return true; };
        bodyThroughHoles+=id==0&&glImage.depth[at]<1&&uncutImage.depth[at]+2.f/16777215.f<glImage.depth[at]&&
            (attachmentColor(uncutImage.colors[0][at],0)||attachmentColor(uncutImage.colors[0][at],1));
        secondThroughFirstHoles+=id>=9&&id<=16&&frontUncutImage.depth[at]+2.f/16777215.f<glImage.depth[at]&&attachmentColor(frontUncutImage.colors[0][at],0);
    }
    json::array meshInputs;
    for(unsigned at=0;at<selected.draws.size();++at) {
        const auto& draw=selected.draws[at]; const auto stem="attachment"+std::to_string(at); std::array<float,44> matrices{};
        std::copy(draw.mesh.pose.modelViewProjection.begin(),draw.mesh.pose.modelViewProjection.end(),matrices.begin());
        std::copy(draw.mesh.pose.modelView.begin(),draw.mesh.pose.modelView.end(),matrices.begin()+16);
        std::copy(draw.mesh.pose.normalTransform.begin(),draw.mesh.pose.normalTransform.end(),matrices.begin()+32);
        json::object input{{"masked",draw.masked},{"cutoff",draw.cutoff},{"frontFace",draw.mesh.state.frontFace},
            {"vertices",common::raw(files,stem+"-vertices.bin",draw.mesh.vertices.data(),sizeof(draw.mesh.vertices))},
            {"indices",common::raw(files,stem+"-indices.bin",draw.mesh.indices.data(),sizeof(draw.mesh.indices))},
            {"matrices",common::raw(files,stem+"-matrices.f32",matrices.data(),sizeof(matrices))},
            {"uvMatrix",common::raw(files,stem+"-uv.f32",draw.mesh.animation.data(),sizeof(draw.mesh.animation))},
            {"texture",common::raw(files,stem+"-texture.f32",draw.mesh.image.mips[0].bytes.data(),draw.mesh.image.mips[0].bytes.size())},
            {"textureWidth",draw.mesh.image.mips[0].width},{"textureHeight",draw.mesh.image.mips[0].height},{"textureU","repeat"},{"textureV","mirror"},
            {"textureFilter",draw.mesh.image.filter==SkyTextureFilter::Point?"point":draw.mesh.image.filter==SkyTextureFilter::Linear?"linear":"trilinear"}};
        if(filteredMask) { json::array mips; for(unsigned level=0;level<draw.mesh.image.mips.size();++level) { const auto& mip=draw.mesh.image.mips[level];
                mips.push_back(json::object{{"level",level},{"width",mip.width},{"height",mip.height},
                    {"bytes",common::raw(files,stem+"-mip"+std::to_string(level)+".f32",mip.bytes.data(),mip.bytes.size())}}); }
            input["textureMips"]=std::move(mips); input["textureFormat"]="linear-rgba32f"; input["textureLastMip"]=*draw.mesh.image.lastMip; }
        meshInputs.push_back(std::move(input));
    }
    const bool filteringControlsPass=!filteredMask||(pointMaskCoverage>0&&(filteredMask==1||(baseMaskCoverage>0&&wrongMaskMipCoverage>0)));
    const bool twoRootControlsPass=!twoRootMask||(negativeDifference&&swappedPoseDifference&&withoutSecondDifference&&withoutFirstDifference&&bodyThroughHoles&&secondThroughFirstHoles);
    const bool pass=depth_only_test::passed(comparison)&&raster::integer(metadata.at("mismatchPixels"))==0&&filteringControlsPass&&twoRootControlsPass;
    json::object measured{{"schema","firedodo-impostor-mask-attachment-case-v4"},{"family",names[family]},{"familyIndex",family},{"rasterMode",mode},
        {"technicalStatus",pass?"pass":"fail"},{"mipAvatar",mipAvatar},{"width",base::side},{"height",base::side},{"sourceInputs",inputs},
        {"sourceAlphaMaskDrawMask",mask},{"sourceAlphaMaskDraws",masks},{"sourceYMirrored",image.sourceYMirrored()},{"sourceSamplingPolicy",impostorSourceSamplingPolicyName(image.sourceSamplingPolicy())},{"disabledSelectionGuard",disabledGuard},{"attachmentInputs",std::move(meshInputs)},
        {"retiredAttachmentMask",retiredMask},
        {"GLNonIndexed",material::save(files,"gl-nonindexed",glImage)},{"GLIndexed",material::save(files,"gl-indexed",indexed)},
        {"native",material::save(files,"native",actual)},{"comparison",comparison},{"selectorComparison",selectorComparison},
        {"GLUncut",material::save(files,"gl-uncut",uncutImage)},{"holeDifferencePixels",holes},
        {"GLNegative",material::save(files,"gl-negative",negative)},{"negativeDifferencePixels",negativeDifference},
        {"GLOpaque",material::save(files,"gl-opaque",opaque)},{"opaqueDifferencePixels",opaqueDifference},
        {"GLWithoutPost",selected.withPost?json::value(material::save(files,"gl-without-post",withoutPostImage)):json::value(nullptr)},{"postDifferencePixels",postDifference},
        {"GLGeometry",common::raw(files,"gl-geometry.f32",geometry.owners.data(),sizeof(geometry.owners))},
        {"nativeGeometry",common::raw(files,"native-geometry.f32",actualGeometry.data(),sizeof(actualGeometry))},{"geometryComparison",metadata},

        {"postInvocations",selected.withPost?2:0},{"postInputs",std::move(postInputs)},{"pendingBlocked",pending},{"callerSourceExpiredBeforeRetirement",true},{"cacheClosedBeforeFinalConsumer",false}};
    measured["mipControls"]=mipAvatar?json::value(json::object{{"GLAllMipLevelsUploaded",true},{"levels",7},{"baseExtent",64},{"lastMip",6},
        {"GLWithoutMips",material::save(files,"gl-without-mips",withoutMipImage)},{"withoutMipDifferencePixels",withoutMipDifference},
        {"GLWrongHigherMips",material::save(files,"gl-wrong-higher-mips",wrongMipImage)},{"wrongHigherMipDifferencePixels",wrongMipDifference}}):json::value(nullptr);
    measured["filteredMask"]=filteredMask;
    if(filteredMask) {
        float minimum=std::numeric_limits<float>::max(),maximum=0;
        for(const auto& v:selected.draws[0].mesh.vertices) { const auto& m=selected.draws[0].mesh.pose.modelViewProjection;
            const float w=m[12]*v.position[0]+m[13]*v.position[1]+m[14]*v.position[2]+m[15]; minimum=std::min(minimum,w); maximum=std::max(maximum,w); }
        measured["filteredMaskControls"]=json::object{{"GLAllMipLevelsUploaded",true},{"levels",7},{"baseExtent",64},{"lastMip",6},{"perspectiveWBounds",json::array{minimum,maximum}},
            {"GLPoint",material::save(files,"gl-mask-point",pointMaskImage)},{"pointDepthCoverageDifferencePixels",pointMaskCoverage},
            {"GLWithoutMips",filteredMask==2?json::value(material::save(files,"gl-mask-without-mips",baseMaskImage)):json::value(nullptr)},{"withoutMipDepthCoverageDifferencePixels",baseMaskCoverage},
            {"GLWrongHigherMipAlpha",filteredMask==2?json::value(material::save(files,"gl-mask-wrong-higher-alpha",wrongMaskMipImage)):json::value(nullptr)},{"wrongHigherMipAlphaDepthCoverageDifferencePixels",wrongMaskMipCoverage}};
    } else measured["filteredMaskControls"]=nullptr;
    measured["twoRootMask"]=twoRootMask;
    measured["twoRootMaskSetup"]=twoRootMask?json::value("overlapping-front-hole-v1"):json::value(nullptr);
    if(twoRootMask) measured["twoRootMaskControls"]=json::object{
        {"analyticHoleSetup",analyticHoleSetup(selected).report()},
        {"retiredMeshRoots",image.simpleAttachmentMeshRootCount()},{"retiredMeshDraws",image.simpleAttachmentMeshDrawCount()},
        {"retiredMeshVertices",image.simpleAttachmentMeshVertexCount()},{"retiredMeshIndices",image.simpleAttachmentMeshIndexCount()},
        {"GLCutoffsSwapped",material::save(files,"gl-root-cutoffs-swapped",negative)},{"cutoffSwapDifferencePixels",negativeDifference},
        {"GLTransformsSwapped",material::save(files,"gl-root-transforms-swapped",swappedPoseImage)},{"transformSwapDifferencePixels",swappedPoseDifference},
        {"GLWithoutSecondRoot",material::save(files,"gl-without-second-root",withoutSecondImage)},{"withoutSecondDifferencePixels",withoutSecondDifference},
        {"GLWithoutFirstRoot",material::save(files,"gl-without-first-root",withoutFirstImage)},{"withoutFirstDifferencePixels",withoutFirstDifference},
        {"GLFrontRootUncut",material::save(files,"gl-front-root-uncut",frontUncutImage)},{"bodyThroughMaskHolesPixels",bodyThroughHoles},
        {"secondRootThroughFirstHolesPixels",secondThroughFirstHoles},{"meshFamilySpoofGuard",meshFamilySpoof}};
    else measured["twoRootMaskControls"]=nullptr;
    const auto stageText=json::serialize(measured); files.write("source-stage.json",stageText.data(),stageText.size());
    measured["sourceStage"] = material::proof("source-stage.json",vertex::read(files.directory/L"source-stage.json",1024u*1024u));
    auto planar=base::billboard(image); planar.state.cullEnabled=false; base::GlTargets target(stock,false);
    target.bind(); stock.terminalDraw(planar,atlas); const auto planarGL=target.read();
    const auto planarNative=base::consume(native.device.Get(),native.queue.Get(),base::frame({planar}));
    auto depth=planar; depth.depthCamera=source::camera(901); depth.modelViewProjection=source::multiply(depth.depthCamera.projection,depth.depthCamera.view);
    source::DepthOracle depthOracle(stock,geometry.texture); target.bind(); depthOracle.draw(depth,atlas,source::camera(801)); const auto depthGL=target.read();
    auto frame=base::frame({depth}); image={}; planar.image={}; depth.image={}; require(cache->close()==S_OK,"completed cache closes after handing final sole source lease to consumer"); cache.reset();
    const auto depthNative=base::consume(native.device.Get(),native.queue.Get(),std::move(frame),true);
    measured["cacheClosedBeforeFinalConsumer"]=true;
    measured["planar"]=terminal(files,"planar",planarGL,planarNative);
    measured["depthConsumer"]=terminal(files,"depth",depthGL,depthNative);
    const auto consumerText=json::serialize(measured); files.write("consumers-stage.json",consumerText.data(),consumerText.size());
    measured["consumersStage"]=material::proof("consumers-stage.json",vertex::read(files.directory/L"consumers-stage.json",1024u*1024u));
    bool terminalPass=true;
    for(const char* field:{"planar","depthConsumer"}) {
        auto& consumer=measured[field].as_object(); consumer["status"]=consumer["comparison"].as_object()["status"];
        terminalPass&=consumer["status"].as_string()=="pass";
    }
    measured["technicalStatus"]=pass&&terminalPass?"pass":"fail"; return measured;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output); files.complete=true; vertex::GLContext context; vertex::GLReplay identity;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr); glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock; StockPrograms programs(stock); post::PostOracle forward; material::GLMaterial observer(stock); raster::NativeRaster native(identity.luid);
    helpers::retainedDebug=native.info; material::status(native.info->SetMessageCountLimit(100000),"retain unfiltered ordinary-mask diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get(); mesh_spatial_test::diagnosticQueue=native.queue.Get();
    json::object artifacts; std::set<std::filesystem::path> copied; std::function<void(std::filesystem::path)> retain;
    retain=[&](std::filesystem::path path) { path=std::filesystem::absolute(path).lexically_normal(); if(!copied.insert(path).second)return;
        const auto relative=std::filesystem::relative(path,std::filesystem::current_path()); require(relative.native().find(L"..")!=0,"source proof remains repository-local");
        const auto bytes=vertex::read(path,4u*1024u*1024u); artifacts[relative.generic_u8string()]=common::raw(files,"source-"+std::to_string(copied.size())+"-"+path.filename().u8string(),bytes.data(),bytes.size());
        std::istringstream text(std::string(bytes.begin(),bytes.end())); std::string line; while(std::getline(text,line)) { const auto at=line.find("#include"); if(at==std::string::npos)continue;
            const auto first=line.find('"',at+8); if(first==std::string::npos)continue; const auto last=line.find('"',first+1); if(last==std::string::npos)continue;
            const auto local=path.parent_path()/std::filesystem::u8path(line.substr(first+1,last-first-1)); if(std::filesystem::is_regular_file(local))retain(local); }
    };
    retain("indra/newview/tests/firedodo_native_impostor_alpha_mask_attachment_test.cpp");
    for(const char* path:{"class1/objects/nonindexedTextureV.glsl","class1/objects/indexedTextureV.glsl","class1/deferred/diffuseV.glsl",
        "class1/deferred/diffuseF.glsl","class1/deferred/diffuseAlphaMaskF.glsl","class1/deferred/diffuseAlphaMaskIndexedF.glsl",
        "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl",
        "class1/deferred/avatarF.glsl","class1/deferred/diffuseNoColorV.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl",
        "class1/interface/debugV.glsl","class1/interface/debugF.glsl","class1/deferred/impostorV.glsl","class1/deferred/impostorF.glsl",
        "class1/deferred/alphaV.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
        "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
        "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class3/deferred/screenSpaceReflUtil.glsl",
        "class3/deferred/reflectionProbeF.glsl","class2/deferred/alphaF.glsl"}) retain(std::filesystem::path("indra/newview/app_settings/shaders")/path);
    json::array cases,mipCases,filteredMaskCases,twoRootMaskCases; unsigned failures=0;
    for(unsigned family=0;family<8;++family) for(unsigned mode:{1u,3u}) {
        const std::string name=std::string(names[family])+"-mode"+std::to_string(mode); raster::Files caseFiles(output/name); caseFiles.complete=true;
        json::object report;
        try { report=run(caseFiles,stock,programs,forward,observer,native,family,mode); }
        catch(const std::exception& error) {
            json::array errors; for(unsigned at=0;at<64;++at) { const auto code=glGetError(); if(code==GL_NO_ERROR)break; errors.push_back(code); if(at==63)helpers::glRetentionFailure=true; }
            const json::object failure{{"schema","firedodo-impostor-mask-attachment-failure-v1"},{"technicalStatus","fail"},{"case",name},
                {"exception",error.what()},{"completedCases",cases},{"sourceArtifacts",artifacts},{"sourceParityAccepted",false},{"fullSceneParityStatus","not-measured"},
                {"unfilteredD3D12Messages",helpers::debugMessages()},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
                {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
                {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure}};
            const auto failureText=json::serialize(failure); files.write("failure.json",failureText.data(),failureText.size()); throw;
        }
        failures+=report.at("technicalStatus").as_string()!="pass";
        const auto text=json::serialize(report); caseFiles.write("report.json",text.data(),text.size()); caseFiles.complete=true;
        const auto bytes=vertex::read(output/name/"report.json",2u*1024u*1024u); cases.push_back(json::object{{"name",name},{"report",material::proof(name+"/report.json",bytes)}});
        std::cout<<"MEASURE ordinary mask "<<name<<" "<<report.at("technicalStatus").as_string()<<'\n';
    }
    for(unsigned mode:{1u,3u}) {
        const std::string name="mip-avatar-mask-mode"+std::to_string(mode); raster::Files caseFiles(output/name); caseFiles.complete=true;
        const auto report=run(caseFiles,stock,programs,forward,observer,native,3,mode,true); failures+=report.at("technicalStatus").as_string()!="pass";
        const auto text=json::serialize(report); caseFiles.write("report.json",text.data(),text.size());
        const auto bytes=vertex::read(output/name/"report.json",2u*1024u*1024u); mipCases.push_back(json::object{{"name",name},{"report",material::proof(name+"/report.json",bytes)}});
        std::cout<<"MEASURE ordinary mask "<<name<<" "<<report.at("technicalStatus").as_string()<<'\n';
    }
    for(unsigned filter:{1u,2u}) for(unsigned mode:{1u,3u}) {
        const std::string name=std::string(filter==1?"bilinear":"trilinear")+"-filtered-mask-mode"+std::to_string(mode);
        raster::Files caseFiles(output/name); caseFiles.complete=true;
        const auto report=run(caseFiles,stock,programs,forward,observer,native,3,mode,false,filter); failures+=report.at("technicalStatus").as_string()!="pass";
        const auto text=json::serialize(report); caseFiles.write("report.json",text.data(),text.size());
        const auto bytes=vertex::read(output/name/"report.json",2u*1024u*1024u); filteredMaskCases.push_back(json::object{{"name",name},{"report",material::proof(name+"/report.json",bytes)}});
        std::cout<<"MEASURE ordinary mask "<<name<<" "<<report.at("technicalStatus").as_string()<<'\n';
    }
    for(unsigned mode:{1u,3u}) {
        const std::string name="two-overlapping-mask-roots-mode"+std::to_string(mode); raster::Files caseFiles(output/name); caseFiles.complete=true;
        const auto report=run(caseFiles,stock,programs,forward,observer,native,5,mode,false,0,true); failures+=report.at("technicalStatus").as_string()!="pass";
        const auto text=json::serialize(report); caseFiles.write("report.json",text.data(),text.size());
        const auto bytes=vertex::read(output/name/"report.json",2u*1024u*1024u); twoRootMaskCases.push_back(json::object{{"name",name},{"report",material::proof(name+"/report.json",bytes)}});
        std::cout<<"MEASURE ordinary mask "<<name<<" "<<report.at("technicalStatus").as_string()<<'\n';
    }
    const auto messages=helpers::debugMessages(); json::array errors; for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR)break; errors.push_back(error); if(at==63)helpers::glRetentionFailure=true; }
    const bool pass=!failures&&messages.empty()&&helpers::glCorrectnessIssues==0&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-mask-attachment-gpu-v4"},{"technicalStatus",pass?"pass":"fail"},{"caseCount",cases.size()},{"mipCaseCount",mipCases.size()},{"filteredMaskCaseCount",filteredMaskCases.size()},
        {"twoRootMaskCaseCount",twoRootMaskCases.size()},{"totalCaseCount",cases.size()+mipCases.size()+filteredMaskCases.size()+twoRootMaskCases.size()},
        {"numericalFailures",failures},{"cases",std::move(cases)},{"mipCases",std::move(mipCases)},{"filteredMaskCases",std::move(filteredMaskCases)},{"twoRootMaskCases",std::move(twoRootMaskCases)},{"sourceArtifacts",std::move(artifacts)},{"fullSceneParityStatus","not-measured"},
        {"retainedCoverageGap",json::object{{"originalReport","build-impostor-world-two-mask-attachments-gpu-v1/report.json"},
            {"status","retained-initial-design-coverage-gap"},{"originalTechnicalStatus","fail"},{"originalFailedCases",2},
            {"allOriginalNumericalComparisonsPassed",true},{"originalSecondRootThroughFirstHolesPixels",json::array{0,0}},
            {"replacementSetup","overlapping-front-hole-v1"},{"originalFactoryRetained","twoRootMaskAuthored"}}},
        {"sourceParityAccepted",false},{"liveCapture",false},{"productionIntegration",true},{"GLImageImports",0},{"renderedImageInputs",0},
        {"allOriginalPixelsCompared",true},{"originalTolerancesRetained",true},{"croppedPixels",0},{"excludedPixels",0},
        {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},{"GLCorrectnessIssues",helpers::glCorrectnessIssues},
        {"GLDriverPerformanceObservations",helpers::glDriverPerformance},{"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true; helpers::retainedDebug.Reset();
    require(pass,"ordinary mask attachment source/cache/consumers retain all original source and provenance bounds");
    std::cout<<"PASS: ordinary mask attachment GPU cases=16 mipCases=2 filteredMaskCases=4 twoRootMaskCases=2 actualCacheGenerations=24 consumerPairs=48 GLImageImports=0\n";
}
}
#ifndef FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    try { mask_attachment_test::cpu(); if(argc==2&&std::wstring(argv[1])==L"--cpu-only")return 0;
        mask_attachment_test::require(argc==3&&std::wstring(argv[1])==L"--output","usage: --cpu-only | --output <new-directory>");
        mask_attachment_test::gpu(std::filesystem::absolute(argv[2])); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n';
        try {if(impostor_raster_gpu_test::retainedDebug)(void)impostor_raster_gpu_test::debugMessages();}catch(...){}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}
#endif // FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN
