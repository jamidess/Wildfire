// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Test-only replay of frame 17224's five unclipped and two clipped observed triangles. No viewer
// source, matrix, texture, lighting, or production shader is changed by this test.
#include <d3d12.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#include <d3d12sdklayers.h>
#endif
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_water_sparse_readback.h"
#include "../firedodo_native_water_vertex_output.h"
#include <cstring>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <limits>
#include <cfenv>
#ifdef FIREDODO_WATER_QUAD_REPHASE_46591
#include "firedodo_water_quad_rephase_source_control.h"
#endif
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
#include "../firedodo_water_normal_replay_io.h"
#if !defined(FIREDODO_WATER_QUAD_REPHASE_46591) || !defined(FIREDODO_WATER_FOOTPRINT_46591)
#error Same-pass original normal sampling requires the private rephase fixture
#endif
#endif
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME22605) || defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME10073) || defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME14333) || defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME46591)
#define FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
#endif
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
#include <sstream>
#endif
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")

namespace firedodo_literal_test {
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME46591)
constexpr unsigned width=1544,height=1335;
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE)
constexpr unsigned width=2341,height=1852;
#else
constexpr unsigned width=3841,height=1978;
#endif
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME37938) || defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME20679) || defined(FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE)
#define FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
#ifndef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#error Captured quad frames require the bounded focused triangle test
#endif
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME46591)
constexpr unsigned capturedLodFrame=46591,derivativePlanes=9;
#ifdef FIREDODO_WATER_FOOTPRINT_46591
constexpr unsigned sparsePoints=17;
#else
constexpr unsigned sparsePoints=15;
#endif
constexpr unsigned capturedPixelX=628,capturedPixelY=1030;
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME14333)
constexpr unsigned capturedLodFrame=14333,derivativePlanes=9,sparsePoints=15;
constexpr unsigned capturedPixelX=1542,capturedPixelY=1727;
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME10073)
constexpr unsigned capturedLodFrame=10073,derivativePlanes=9,sparsePoints=15;
constexpr unsigned capturedPixelX=1913,capturedPixelY=1645;
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME22605)
constexpr unsigned capturedLodFrame=22605,derivativePlanes=9,sparsePoints=15;
constexpr unsigned capturedPixelX=454,capturedPixelY=1569;
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME20679)
constexpr unsigned capturedLodFrame=20679,derivativePlanes=9,sparsePoints=15;
constexpr unsigned capturedPixelX=2178,capturedPixelY=131;
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667)
constexpr unsigned capturedLodFrame=34667,derivativePlanes=9,sparsePoints=17;
constexpr unsigned capturedPixelX=3526,capturedPixelY=1255;
#else
constexpr unsigned capturedLodFrame=37938,derivativePlanes=9,sparsePoints=15;
constexpr unsigned capturedPixelX=708,capturedPixelY=1629;
#endif
#else
constexpr unsigned capturedLodFrame=15463,derivativePlanes=6,sparsePoints=9;
#endif
struct CapturedVertex {
    std::array<float,4> glClip,nativeClip;
    std::array<float,6> glUV,nativeUV;
};
struct Fixture {
    int region; unsigned x,y; std::array<CapturedVertex,3> vertex;
    int basisDx=4,basisDy=1;
    bool clipped=false;
};
constexpr unsigned unclippedCount=5;
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
#ifndef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
#error Common gradient candidate requires the bounded frame34667 query fixture
#endif
constexpr unsigned fixtureCount=8;
#else
constexpr unsigned fixtureCount=7;
#endif
static bool validVariant(const Fixture& fixture,unsigned variant)
{
    return !fixture.clipped || variant<4 || variant/4==6 || variant/4>=8;
}
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
static
#else
static const
#endif
std::array<Fixture,fixtureCount> fixtures{{
    {-1,2684,1814,{{
        {{{116.298782f,202.757248f,243.343414f,243.495865f}},{{116.298782f,202.757248f,243.419617f,243.495865f}},{{10.918233871459961f,-5.12000036239624f,114.85482025146484f,-113.9009780883789f,26.733505249023438f,-25.600004196166992f}},{{10.918233871459961f,-5.119999885559082f,114.85482025146484f,-113.90096282958984f,26.733505249023438f,-25.600000381469727f}}},
        {{{95.9139023f,220.74614f,263.192169f,263.340759f}},{{95.9138947f,220.74614f,263.266449f,263.340759f}},{{12.092884063720703f,-5.12000036239624f,128.06964111328125f,-113.9009780883789f,29.670129776000977f,-25.600004196166992f}},{{12.092884063720703f,-5.12000036239624f,128.06964111328125f,-113.9009780883789f,29.670129776000977f,-25.600004196166992f}}},
        {{{75.935585f,202.391174f,242.939484f,243.09201f}},{{75.9355774f,202.391174f,243.015747f,243.09201f}},{{11.999214172363281f,-3.8399999141693115f,127.0158462524414f,-85.10096740722656f,29.43595314025879f,-19.200000762939453f}},{{11.999214172363281f,-3.8399999141693115f,127.0158462524414f,-85.10096740722656f,29.43595314025879f,-19.200000762939453f}}}
    }}},
    {12,475,1855,{{
        {{{-444.80072f,517.981018f,591.158447f,591.242981f}},{{-444.80072f,517.980957f,591.200623f,591.242981f}},{{39.9300537109375f,1.2799999713897705f,441.23779296875f,30.099031448364258f,99.26305389404297f,6.400000095367432f}},{{39.9300537109375f,1.2799999713897705f,441.23779296875f,30.099031448364258f,99.26305389404297f,6.400000095367432f}}},
        {{{-424.822388f,536.335938f,611.411133f,611.491699f}},{{-424.822388f,536.335938f,611.451355f,611.491699f}},{{39.78672790527344f,-3.021614816134388e-7f,439.6253967285156f,1.2990257740020752f,98.90474700927734f,-0.000001510807464910613f}},{{39.78672790527344f,0.0f,439.6253662109375f,1.2990325689315796f,98.90473937988281f,0.0f}}},
        {{{-467.733704f,538.218506f,613.488281f,613.568481f}},{{-467.733765f,538.218506f,613.52832f,613.568481f}},{{41.82863235473633f,1.2800003290176392f,462.5968017578125f,30.09903907775879f,104.00950622558594f,6.400001525878906f}},{{41.82863235473633f,1.2799999713897705f,462.5968017578125f,30.099031448364258f,104.00950622558594f,6.400000095367432f}}}
    }}},
    {10,2408,1450,{{
        {{{17.6268768f,1.95084763f,21.775486f,21.9712143f}},{{17.6268768f,1.95085526f,21.8733501f,21.9712105f}},{{7.5897111892700195f,5.119999885559082f,77.40894317626953f,116.49903106689453f,18.41219711303711f,25.600000381469727f}},{{7.5897111892700195f,5.119999885559082f,77.40894317626953f,116.49903106689453f,18.41219711303711f,25.600000381469727f}}},
        {{{37.6052094f,20.3058128f,42.0281868f,42.2199593f}},{{37.6052094f,20.3058205f,42.1240692f,42.2199554f}},{{7.683380603790283f,3.8399999141693115f,78.46272277832031f,87.69902801513672f,18.646371841430664f,19.200000762939453f}},{{7.683380603790283f,3.8399999141693115f,78.46272277832031f,87.69902801513672f,18.646371841430664f,19.200000762939453f}}},
        {{{-2.75799561f,19.9397392f,41.6242599f,41.8161125f}},{{-2.75799561f,19.9397392f,41.720192f,41.8161125f}},{{8.410614967346191f,5.119999885559082f,86.64410400390625f,116.49903106689453f,20.46445655822754f,25.600000381469727f}},{{8.410614967346191f,5.119999885559082f,86.64410400390625f,116.49903106689453f,20.46445655822754f,25.600000381469727f}}}
    }},128,-128},
    {13,1438,1812,{{
        {{{-45.154007f,201.292938f,241.727692f,241.880478f}},{{-45.154007f,201.292938f,241.804077f,241.880478f}},{{16.368576049804688f,-2.4353619210160105e-7f,176.17115783691406f,1.2990270853042603f,40.35935974121094f,-0.0000012176809605080052f}},{{16.368576049804688f,0.0f,176.17115783691406f,1.2990325689315796f,40.35935974121094f,0.0f}}},
        {{{-65.5388947f,219.281815f,261.576477f,261.725372f}},{{-65.5388947f,219.281815f,261.65094f,261.725372f}},{{17.395004272460938f,4.88224884520605e-7f,187.71849060058594f,1.2990435361862183f,42.92543029785156f,0.0000024411244794464437f}},{{17.395004272460938f,3.721910957210639e-7f,187.71849060058594f,1.2990409135818481f,42.92543029785156f,0.0000018609555354487384f}}},
        {{{-85.5171967f,200.926865f,241.323761f,241.476624f}},{{-85.5171967f,200.926865f,241.400208f,241.476624f}},{{17.538331985473633f,1.279999852180481f,189.3309326171875f,30.099029541015625f,43.28375244140625f,6.399999618530273f}},{{17.538331985473633f,1.2799999713897705f,189.3309326171875f,30.099031448364258f,43.28375244140625f,6.400000095367432f}}}
    }}},
    {15,3355,1749,{{
        {{{117.518471f,93.7256927f,123.038979f,123.214935f}},{{117.518471f,93.7256927f,123.126953f,123.214935f}},{{7.314538955688477f,-1.2799996137619019f,74.3132553100586f,-27.500957489013672f,17.724267959594727f,-6.399998188018799f}},{{7.314538955688477f,-1.2799994945526123f,74.3132553100586f,-27.50095558166504f,17.724267959594727f,-6.399997711181641f}}},
        {{{97.1335907f,111.714569f,142.887756f,143.05983f}},{{97.1335907f,111.714569f,142.973785f,143.05983f}},{{8.135442733764648f,-1.279999017715454f,83.54841613769531f,-27.500944137573242f,19.776525497436523f,-6.39999532699585f}},{{8.135442733764648f,-1.279999017715454f,83.54841613769531f,-27.500946044921875f,19.776525497436523f,-6.39999532699585f}}},
        {{{77.1552734f,93.3596039f,122.635056f,122.811089f}},{{77.1552734f,93.3596039f,122.723076f,122.811089f}},{{8.278769493103027f,2.3733372245260398e-7f,85.16084289550781f,1.2990379333496094f,20.134843826293945f,0.0000011866686691064388f}},{{8.278769493103027f,0.0f,85.16084289550781f,1.2990325689315796f,20.134843826293945f,0.0f}}}
    }},32,4},
    {1,1115,133,{{
        {{{-2.35142517f,-16.4041157f,1.52278614f,1.72246456f}},{{-2.35142517f,-16.4041138f,1.62262917f,1.72246456f}},{{7.443856239318848f,6.399999618530273f,75.76807403564453f,145.2990264892578f,18.04755973815918f,32.0f}},{{7.443856239318848f,6.399999618530273f,75.76807403564453f,145.2990264892578f,18.04755973815918f,32.0f}}},
        {{{17.6268768f,1.95084763f,21.775486f,21.9712143f}},{{17.6268768f,1.95085526f,21.8733501f,21.9712105f}},{{7.5897111892700195f,5.119999885559082f,77.40894317626953f,116.49903106689453f,18.41219711303711f,25.600000381469727f}},{{7.5897111892700195f,5.119999885559082f,77.40894317626953f,116.49903106689453f,18.41219711303711f,25.600000381469727f}}},
        {{{-22.7363129f,1.58477402f,21.3715591f,21.5673637f}},{{-22.7363129f,1.5847702f,21.4694691f,21.5673676f}},{{8.264759063720703f,6.399999618530273f,85.00323486328125f,145.2990264892578f,20.099817276000977f,32.0f}},{{8.264759063720703f,6.399999618530273f,85.00323486328125f,145.2990264892578f,20.099817276000977f,32.0f}}}
    }},4,1,true},
    {3,3406,358,{{
        {{{38.0117645f,-16.0380383f,1.92671299f,2.12631512f}},{{38.0117645f,-16.0380383f,2.02651787f,2.12631512f}},{{5.911661624908447f,5.119999885559082f,58.530879974365234f,116.49903106689453f,14.217072486877441f,25.600000381469727f}},{{5.911661624908447f,5.119999885559082f,58.530879974365234f,116.49903106689453f,14.217072486877441f,25.600000381469727f}}},
        {{{17.6268768f,1.95084763f,21.775486f,21.9712143f}},{{17.6268768f,1.95085526f,21.8733501f,21.9712105f}},{{7.5897111892700195f,5.119999885559082f,77.40894317626953f,116.49903106689453f,18.41219711303711f,25.600000381469727f}},{{7.5897111892700195f,5.119999885559082f,77.40894317626953f,116.49903106689453f,18.41219711303711f,25.600000381469727f}}},
        {{{-2.35142517f,-16.4041157f,1.52278614f,1.72246456f}},{{-2.35142517f,-16.4041138f,1.62262917f,1.72246456f}},{{7.443856239318848f,6.399999618530273f,75.76807403564453f,145.2990264892578f,18.04755973815918f,32.0f}},{{7.443856239318848f,6.399999618530273f,75.76807403564453f,145.2990264892578f,18.04755973815918f,32.0f}}}
    }},4,1,true}
}};
struct Vertex { std::array<float,4> clip,uv; std::array<float,2> tail; float sourceW=0; };
static_assert(sizeof(Vertex)==44 && offsetof(Vertex,uv)==16 && offsetof(Vertex,tail)==32 && offsetof(Vertex,sourceW)==40,
    "literal vertex upload must match both API input layouts");
using Packet=std::array<std::array<float,4>,5>;
constexpr unsigned modelVariants=24,commonVariants=36,variants=44;
// variant=4*setup+clip/UV combination. Setup0 is unchanged. Setup1/2
// normalize XYZ/W on the CPU (double then float, or float division), setup3
// applies an a-priori eight-bit window snap on the CPU, setup4/5 normalize
// in the actual VS by division or reciprocal multiplication. Original W and
// UVs are retained separately; setups1-5/7 use explicit linear PS quotients.
// Setup6/7 are TEST-ONLY GL-origin viewport compensation candidates. Setup6
// restores original W and perspective varyings; setup7 uses unit W/linear quotient.
// Neither alters input UVs or selects a per-fixture correction/tolerance.
// Setup8 selects setup6 or unchanged setup0 ONCE for the whole triangle from
// its actual three homogeneous inputs. It never uses fixture.clipped as a gate.
// Native-only setups9/10 insert a pass-through / primitive-gated geometry
// shader AFTER the same unmodified VS. No CPU gate selects their GPU branch.
static bool primitiveInside(const std::array<Vertex,3>& triangle,bool native)
{
    for(const auto& vertex:triangle) {
        const auto& p=vertex.clip;
        for(float value:p) if(!std::isfinite(value)) return false;
        if(!(p[3]>0 && std::abs(p[0])<p[3] && std::abs(p[1])<p[3] &&
            p[2]<p[3] && p[2]>(native?0:-p[3]))) return false;
    }
    return true;
}
static unsigned effectiveSetup(const std::array<Vertex,3>& triangle,unsigned variant,bool native)
{
    if(variant/4>=9) return 0;
    return variant/4==8?(primitiveInside(triangle,native)?6u:0u):variant/4;
}
using Results=std::array<std::array<Packet,variants>,fixtureCount>;
struct Detail {
    std::array<Packet,2> neighbor{};
    std::array<std::array<float,4>,derivativePlanes> derivative{};
    std::array<Packet,4> quad{};
    Packet selectedCapturePixel{};
    std::array<std::array<float,4>,9> mip{}; // frame34667 synthetic query/shared-gradient controls only
#ifdef FIREDODO_WATER_QUAD_REPHASE_46591
    std::array<std::array<float,4>,6> rephase{}; // private native gradients and synthetic samples
#endif
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
    std::array<std::array<float,4>,9> normals{}; // implicit, fine, GPU transport; original bytes, own raster UV
#endif
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
    std::array<std::array<std::array<float,4>,8>,4> commonQuad{};
#endif
};
using Details=std::array<std::array<Detail,variants>,fixtureCount>;
static Details glDetails,nativeDetails;
#ifdef FIREDODO_WATER_FOOTPRINT_46591
// Fresh pass-through observations, not captured per-pixel production normals.
static std::array<std::array<float,4>,6> footprintGradients46591{};
static unsigned nativeFootprintRowPhase46591=0;
#ifdef FIREDODO_WATER_QUAD_REPHASE_46591
static float rephaseExtent46591=1335;
static unsigned rephaseWControl46591=0;
#endif
#endif
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
static const firedodo_native::SkyTextureSnapshot* samePassTexture46591=nullptr;
#endif
#ifdef FIREDODO_WATER_EXPLICIT_QUOTIENT_TEST
#ifndef FIREDODO_WATER_LOD_TRIANGLE_FRAME20679
#error Explicit quotient experiment requires the bounded original frame20679 fixture
#endif
// Opt-in private experiment: change only the fragment UV construction. Retain
// the original VS position/W and already exported linear numerator/denominator.
static bool explicitQuotient=false;
static void selectExplicitQuotient(std::string& source) {
    if(!explicitQuotient)return;
    const std::string condition="(setup==0 || setup==6)";
    std::size_t at=0;unsigned replacements=0;
    while((at=source.find(condition,at))!=std::string::npos){
        source.replace(at,condition.size(),"false");at+=5;++replacements;
    }
    require(replacements==4,"exact four fragment perspective-selection expressions");
}
#endif
using EmittedClips=std::array<std::array<std::array<std::array<float,4>,3>,variants>,fixtureCount>;
static EmittedClips glClips,nativeClips;
using StreamPayload=std::array<std::array<std::array<std::array<float,13>,3>,variants>,fixtureCount>;
static StreamPayload nativePayload;
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
#ifndef FIREDODO_WATER_LOD_TRIANGLE_FRAME20679
#error Vertex-plane export requires the bounded original frame20679 fixture
#endif
// Read-only companions retain the existing VS/PS source and original SO layout.
static bool exportVertexPlanes=false;
using PlaneGLPayload=std::array<std::array<std::array<std::array<float,15>,3>,variants>,fixtureCount>;
static PlaneGLPayload planeGLPayload;
static StreamPayload planeNativeBasisPayload;
using PlaneQuadBasis=std::array<std::array<std::array<std::array<float,4>,4>,variants>,fixtureCount>;
static PlaneQuadBasis planeGLBasis,planeNativeBasis;
#endif
static const std::array<std::array<std::array<float,6>,2>,fixtureCount> capturedUV{{
    {{{{11.58363151550293f,-4.8118047714233398f,122.34054565429688f,-106.96658325195312f,28.396997451782227f,-24.059028625488281f}},
      {{11.583697319030762f,-4.8119487762451172f,122.34127807617188f,-106.96981811523438f,28.397161483764648f,-24.059743881225586f}}}},
    {{{{39.999736785888672f,1.2737421989440918f,442.02175903320312f,29.958230972290039f,99.437263488769531f,6.3687119483947754f}},
      {{40.005081176757812f,1.2731062173843384f,442.08184814453125f,29.94392204284668f,99.450630187988281f,6.3655314445495605f}}}},
    {{{{8.148987770080566f,4.738941669464111f,83.70079803466797f,107.92522430419922f,19.810388565063477f,23.69470977783203f}},
      {{8.14898681640625f,4.7389421463012695f,83.70079803466797f,107.92523193359375f,19.810386657714844f,23.694713592529297f}}}},
    {{{{16.86636734008789f,0.45154014229774475f,181.7713165283203f,11.458685874938965f,41.60383987426758f,2.257700204849243f}},
      {{16.86636734008789f,0.45154038071632385f,181.7713165283203f,11.458691596984863f,41.60383605957031f,2.257702112197876f}}}},
    {{{{7.9170098304748535f,-0.8947743773460388f,81.0910415649414f,-18.833389282226562f,19.23044204711914f,-4.47387170791626f}},
      {{7.9170098304748535f,-0.894774317741394f,81.0910415649414f,-18.833391189575195f,19.23044204711914f,-4.47387170791626f}}}},
    {{{{7.677632808685303f,6.188163757324219f,78.39806365966797f,140.53274536132812f,18.632001876831055f,30.940826416015625f}},
      {{7.677633285522461f,6.188165187835693f,78.3980712890625f,140.5327606201172f,18.632001876831055f,30.94083023071289f}}}},
    {{{{7.454811096191406f,5.723940372467041f,75.89132690429688f,130.0876922607422f,18.074949264526367f,28.61970329284668f}},
      {{7.454811096191406f,5.723941802978516f,75.89131927490234f,130.0877227783203f,18.074947357177734f,28.61971092224121f}}}}
}};
static constexpr float capturedDen[fixtureCount][2]={{.0039961175061762333f,.0039960662834346294f},
    {.0016887049423530698f,.0016884948126971722f},
    {0.024482566863298416f,0.024482576176524162f},
    {0.0041087307035923f,0.0041087307035923f},
    {0.007654472719877958f,0.007654472719877958f},
    {0.09860509634017944f,0.09860517829656601f},
    {0.08594171702861786f,0.08594193309545517f}};
static double even8(double window)
{
    const double scaled=window*256,low=std::floor(scaled),fraction=scaled-low;
    const double nearest=fraction<.5?low:(fraction>.5?low+1:(std::fmod(low,2)==0?low:low+1));
    return nearest/256;
}
static float separateViewport(float coordinate,float scale)
{
    // Force the two independently rounded binary32 operations in this CPU
    // hypothesis. It is not an observation of driver viewport instructions.
    volatile float product=coordinate*scale;
    volatile float sum=product+scale;
    return sum;
}
struct SetupStats {
    unsigned count=0,separateOutsideHalf=0,fusedOutsideHalf=0;
    double separateMax=0,fusedMax=0;
};
static SetupStats setupStats;
static std::array<SetupStats,fixtureCount> fixtureSetupStats;
static void accumulateSetup(SetupStats& stats,double separateError,double fusedError)
{
    ++stats.count; stats.separateMax=std::max(stats.separateMax,separateError);
    stats.fusedMax=std::max(stats.fusedMax,fusedError);
    if(separateError>1.0/512) ++stats.separateOutsideHalf;
    if(fusedError>1.0/512) ++stats.fusedOutsideHalf;
}
static void reportVertex(const Fixture& fixture,unsigned variant,const char* api,unsigned index,
    const std::array<float,4>& clip,const std::array<double,2>& inferred)
{
    for(float c:clip) require(std::isfinite(c),"finite literal pre-raster clip output");
    (std::strcmp(api,"D3D12")==0?nativeClips:glClips)[&fixture-fixtures.data()][variant][index]=clip;
    require(clip[3]>0 && (variant<4 || variant/4==6 || variant/4>=8 || clip[3]==1),"literal normalized vertex W exactly one");
    if(variant/4==6 || variant/4>=8) {
        const bool nativeClip=variant%4==1 || variant%4==3;
        auto source=nativeClip?fixture.vertex[index].nativeClip:fixture.vertex[index].glClip;
        const bool nativeAPI=std::strcmp(api,"D3D12")==0;
        if(nativeAPI && !nativeClip) source[2]=(source[2]+source[3])*.5f;
        if(!nativeAPI && nativeClip) source[2]=2*source[2]-source[3];
        require(clip[3]==source[3] && clip[2]==source[2],
            "compensation leaves original vertex Z and W untouched");
    }
    require((fixture.clipped || (std::abs(clip[0])<clip[3] && std::abs(clip[1])<clip[3])) && clip[2]<clip[3] &&
        clip[2]>(std::strcmp(api,"D3D12")==0?0:-clip[3]),
        "observed VS output has valid depth and declared XY clipping scope");
    const double x=(double(clip[0])/clip[3]+1)*width*.5;
    const double y=(double(clip[1])/clip[3]+1)*height*.5;
    const float ndcX=clip[0]/clip[3],ndcY=clip[1]/clip[3];
    const bool native=std::strcmp(api,"D3D12")==0;
    const double separateX=even8(separateViewport(ndcX,float(width)*.5f));
    const double separateY=native?height-even8(separateViewport(-ndcY,float(height)*.5f)):
        even8(separateViewport(ndcY,float(height)*.5f));
    const double fusedX=even8(std::fma(ndcX,float(width)*.5f,float(width)*.5f));
    const double fusedY=native?height-even8(std::fma(-ndcY,float(height)*.5f,float(height)*.5f)):
        even8(std::fma(ndcY,float(height)*.5f,float(height)*.5f));
    if(!fixture.clipped && variant>=4 && variant<modelVariants) {
        const double separateError=std::max(std::abs(inferred[0]-separateX),std::abs(inferred[1]-separateY));
        const double fusedError=std::max(std::abs(inferred[0]-fusedX),std::abs(inferred[1]-fusedY));
        accumulateSetup(setupStats,separateError,fusedError);
        accumulateSetup(fixtureSetupStats[&fixture-fixtures.data()],separateError,fusedError);
    }
    std::cout<<"WaterLiteralVertex region="<<fixture.region<<" variant="<<variant<<" setup="<<variant/4
        <<" api="<<api<<" vertex="<<index<<" observedClip=";
    for(unsigned c=0;c<4;++c) std::cout<<(c?",":"")<<clip[c];
    std::cout<<" CPUProjectedXY="<<x<<","<<y<<" CPU8bitXY="<<std::round(x*256)/256<<","<<std::round(y*256)/256
        <<" CPUSeparateEvenXY="<<separateX<<","<<separateY<<" CPUFMAEvenXY="<<fusedX<<","<<fusedY
        <<" geometryStage="<<(variant>=commonVariants)
        <<" source="<<(variant>=commonVariants?"private-retained-VS-plus-GS-SO":"private-TF-or-retained-VS-SO")
        <<" hiddenRasterVertexUnobserved=1"<<std::endl;
}
using Basis=std::array<std::array<float,4>,3>;
static std::array<std::array<double,2>,3> reportBasis(const Fixture& fixture,unsigned variant,const char* api,const Basis& basis)
{
#ifdef FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
    // This original triangle spans less than one window row. Do not infer an
    // affine plane from cleared/noncollinear neighbor packets or relocate it.
    unsigned covered=0;
    for(const auto& point:basis) { for(float c:point) require(std::isfinite(c),"finite sparse basis"); covered+=point[3]>0; }
    std::cout<<"WaterLiteralUnavailableBasis region="<<fixture.region<<" variant="<<variant<<" api="<<api
        <<" coveredPoints="<<covered<<" affineRecoverySkipped=1 skippedIsNotAgreement=1 hiddenRasterVertexUnobserved=1"<<std::endl;
    return {};
#endif
    // Independent one-hot noperspective varyings at three fixed fixture pixels.
    // Offsets chosen for geometric coverage, never from observed interpolation.
    // Recover the affine plane's three unit-weight locations, NOT the hidden
    // rasterizer vertices. Float plane coefficient/evaluation error remains.
    for(const auto& point:basis) {
        for(float c:point) require(std::isfinite(c),"finite observed one-hot plane");
        require(point[3]==1 && std::abs(point[0]+point[1]+point[2]-1)<1e-6f,
            "three fixed neighboring pixels covered with partition-of-unity basis");
    }
    if(fixture.clipped) {
        std::cout<<"WaterLiteralClippedBasis region="<<fixture.region<<" variant="<<variant<<" api="<<api
            <<" coveredPoints=3 affineRecoverySkipped=1 hiddenClipVerticesUnobserved=1"<<std::endl;
        return {};
    }
    const double a=basis[0][0],b=basis[0][1];
    require(fixture.basisDx!=0 && fixture.basisDy!=0,"independent basis axes");
    const double ax=(double(basis[1][0])-a)/fixture.basisDx,ay=(double(basis[2][0])-a)/fixture.basisDy;
    const double bx=(double(basis[1][1])-b)/fixture.basisDx,by=(double(basis[2][1])-b)/fixture.basisDy;
    const double determinant=ax*by-ay*bx;
    require(std::isfinite(determinant) && std::abs(determinant)>1e-12,"nondegenerate affine basis recovery");
    std::array<std::array<double,2>,3> result{};
    for(unsigned i=0;i<3;++i) {
        const double u=(i==0?1:0)-a,v=(i==1?1:0)-b;
        const double x=fixture.x+.5+(u*by-ay*v)/determinant;
        const double y=fixture.y+.5+(ax*v-u*bx)/determinant;
        result[i]={{x,y}};
        std::cout<<"WaterLiteralBasis region="<<fixture.region<<" variant="<<variant<<" setup="<<variant/4
            <<" api="<<api<<" vertex="<<i<<" inferredAffineXY="<<x<<","<<y
            <<" measuredCenterWeight="<<basis[0][i]<<" measuredRightWeight="<<basis[1][i]
            <<" measuredVerticalWeight="<<basis[2][i]<<" basisDx="<<fixture.basisDx<<" basisDy="<<fixture.basisDy
            <<" hiddenRasterVertexUnobserved=1"<<std::endl;
    }
    return result;
}
static std::array<Vertex,3> vertices(const Fixture& fixture,unsigned variant,bool native)
{
    require(variant<variants,"bounded fixed literal control selector");
    // All four clip/UV combinations are tested in BOTH APIs, with identical XYW.
    // Only Z is converted to the other API's convention. Clipped fixtures keep
    // the original vertices and use hardware clipping, never CPU replacements.
    require(validVariant(fixture,variant),"clipped inputs exclude unit-W diagnostic controls");
    const unsigned combination=variant%4,setup=variant/4;
    const bool nativeClip=(combination==1 || combination==3),nativeUV=(combination==1 || combination==2);
    std::array<Vertex,3> result{};
    bool xyOutside=false;
    for(unsigned i=0;i<3;++i) {
        const auto& v=fixture.vertex[i]; auto& out=result[i];
        out.clip=nativeClip?v.nativeClip:v.glClip;
        out.sourceW=out.clip[3];
        if(native && !nativeClip) out.clip[2]=(out.clip[2]+out.clip[3])*.5f;
        if(!native && nativeClip) out.clip[2]=2*out.clip[2]-out.clip[3];
        const auto& uv=nativeUV?v.nativeUV:v.glUV;
        std::copy_n(uv.begin(),4,out.uv.begin()); std::copy_n(uv.begin()+4,2,out.tail.begin());
        if(setup>0 && setup<4) {
            // Fixed, a-priori diagnostic transforms; NEVER fitted to a fragment
            // value and NEVER used by the viewer. Preserve original W for UV/w.
            const auto original=out.clip;
            for(unsigned c=0;c<3;++c) out.clip[c]=setup==2?original[c]/original[3]:
                float(double(original[c])/double(original[3]));
            if(setup==3) {
                for(unsigned c=0;c<2;++c) {
                    const double size=c==0?width:height;
                    const double window=(double(original[c])/double(original[3])+1)*size*.5;
                    const double snapped=std::round(window*256)/256;
                    out.clip[c]=float(2*snapped/size-1);
                }
            }
            out.clip[3]=1;
        }
        const bool inside=std::abs(out.clip[0])<out.clip[3] && std::abs(out.clip[1])<out.clip[3];
        xyOutside|=!inside;
        require(out.clip[3]>0 && (fixture.clipped || inside) && out.clip[2]<out.clip[3] &&
            out.clip[2]>(native?0:-out.clip[3]),"literal fixture depth and declared XY clipping scope");
    }
    require(!fixture.clipped || xyOutside,"clipped fixture really requires hardware XY clipping");
    return result;
}
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
#include "firedodo_water_common_gradient_fixture.h"
#endif
static void report(const Fixture& fixture,unsigned variant,const char* api,const Packet& packet)
{
    unsigned nativePhase=0;
#ifdef FIREDODO_WATER_FOOTPRINT_46591
    nativePhase=nativeFootprintRowPhase46591;
#endif
    require(packet[4][0]==float(fixture.x)+.5f && packet[4][1]==
        (std::strcmp(api,"GL")==0?float(fixture.y)+.5f:float(height-1-fixture.y+nativePhase)+.5f) &&
        packet[4][3]>0 && packet[1][2]>0,"literal covered pixel and positive reciprocal plane");
    require(variant<4 || variant/4==6 || variant/4>=8 || packet[4][3]==1,"normalized setup actually reaches raster with unit W");
    for(unsigned plane=0;plane<5;++plane) {
        for(float v:packet[plane]) require(std::isfinite(v),"finite literal interpolation export");
        std::cout<<std::setprecision(17)<<"WaterLiteral v1 frame="
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
            <<(&fixture==fixtures.data()?34667:17224)
#else
            <<capturedLodFrame
#endif
#else
            <<17224
#endif
            <<" region="<<fixture.region
            <<" variant="<<variant<<" setup="<<variant/4<<" fragmentQuotient="<<(variant>=4 && variant/4!=6 && variant/4<8)
            <<" api="<<api<<" plane="<<plane<<" value=";
        for(unsigned c=0;c<4;++c) std::cout<<(c?",":"")<<packet[plane][c];
        std::cout<<std::endl;
    }
    // This checks internal reconstruction, NOT equality to the original shader,
    // nor cross-API parity. Absolute cancellation on a thin triangle is observed.
    double residual=0;
    for(unsigned c=0;c<6;++c) {
        const double uv=c<4?packet[0][c]:packet[1][c-4];
        const double numerator=c<4?packet[2][c]:packet[3][c-4];
        residual=std::max(residual,std::abs(uv-numerator/packet[1][2]));
    }
    if(!fixture.clipped) require(residual<.001,"literal independent quotient is bounded, not fitted to capture");
    std::cout<<"WaterLiteralCheck region="<<fixture.region<<" variant="<<variant<<" api="<<api
        <<" quotientResidual="<<residual<<" clippedInput="<<fixture.clipped
        <<" clippingQuotientInformational="<<fixture.clipped<<std::endl;
    const bool native=std::strcmp(api,"D3D12")==0;
    if(variant==(native?1u:0u)
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
        && false // Previous frame's goldens are not this capture's observations.
#endif
    ) {
        const auto f=static_cast<unsigned>(&fixture-fixtures.data()); const unsigned a=native?1u:0u; unsigned exact=0;
        for(unsigned c=0;c<6;++c) if((c<4?packet[0][c]:packet[1][c-4])==capturedUV[f][a][c]) ++exact;
        // Informational hardware observation, not a portable expected GPU value.
        std::cout<<"WaterLiteralCaptureMatch region="<<fixture.region<<" api="<<api<<" exactUV="<<exact
            <<" of=6 exactDen="<<(packet[1][2]==capturedDen[f][a])<<" originalShaderUnobserved=1"<<std::endl;
    }
}
static Results runGL(Api& api)
{
    Results result{};
    std::string vertexSource=R"GLSL(#version 420 compatibility
layout(location=0) in vec4 clip; layout(location=1) in vec4 uv; layout(location=2) in vec2 tail;
layout(location=3) in float sourceW;
uniform int setup;
out vec4 p0; out vec2 p1; noperspective out vec4 n0; noperspective out vec4 n1;
noperspective out vec3 basis;
void main(){gl_Position=clip;
if(setup==4)gl_Position=vec4(clip.xyz/clip.w,1);
if(setup==5)gl_Position=vec4(clip.xyz*(1/clip.w),1);
if(setup==6 || setup==7){
    precise vec2 ndc=clip.xy/clip.w;
    precise vec2 product=ndc*vec2(1920.5,989);
    precise vec2 window=product+vec2(1920.5,989);
    precise vec2 snapped=roundEven(window*256)/256;
    precise vec2 recovered=snapped/vec2(1920.5,989)-vec2(1);
    if(setup==6)gl_Position.xy=recovered*clip.w;
    else gl_Position=vec4(recovered,clip.z/clip.w,1);
}
p0=uv;p1=tail;n0=uv/sourceW;n1=vec4(tail,1,0)/sourceW;
basis=gl_VertexID==0?vec3(1,0,0):(gl_VertexID==1?vec3(0,1,0):vec3(0,0,1));}
)GLSL";
#ifdef FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
    // Only the new bounded fixture: use its actual extent, never historical
    // 3841x1978 constants or a pixel-dependent coefficient correction.
    const std::string oldScale="1920.5,989",newScale="1170.5,926";
    std::size_t scaleAt=0;unsigned scaleCount=0;
    while((scaleAt=vertexSource.find(oldScale,scaleAt))!=std::string::npos){
        vertexSource.replace(scaleAt,oldScale.size(),newScale);scaleAt+=newScale.size();++scaleCount;}
    require(scaleCount==3,"three GL viewport-control extent constants");
#endif
    const auto vs=api.shader(GL_VERTEX_SHADER,vertexSource);
    std::string fragmentSource=R"GLSL(#version 420 compatibility
#extension GL_ARB_derivative_control : require
in vec4 p0; in vec2 p1; noperspective in vec4 n0; noperspective in vec4 n1;
noperspective in vec3 basis;
uniform int mode; uniform int setup; out vec4 value;
void main(){if(mode==0)value=(setup==0 || setup==6)?p0:n0/n1.z;else if(mode==1)value=vec4((setup==0 || setup==6)?p1:n1.xy/n1.z,n1.z,gl_FragCoord.w);
else if(mode==2)value=n0;else if(mode==3)value=vec4(n1.xy,0,0);else if(mode==5)value=vec4(basis,1);
else if(mode==6){float q=fract(gl_FragCoord.x);value=roundEven(vec4(q,q+1,-q,-q-1));}
else if(mode>=7){vec4 a=(setup==0 || setup==6)?p0:n0/n1.z;vec2 b=(setup==0 || setup==6)?p1:n1.xy/n1.z;
if(mode<10)value=mode==7?dFdx(a):(mode==8?dFdy(a):vec4(dFdx(b),dFdy(b)));
else if(mode<13)value=mode==10?dFdxFine(a):(mode==11?dFdyFine(a):vec4(dFdxFine(b),dFdyFine(b)));
else value=mode==13?dFdxCoarse(a):(mode==14?dFdyCoarse(a):vec4(dFdxCoarse(b),dFdyCoarse(b)));}else value=gl_FragCoord;}
)GLSL";
#ifdef FIREDODO_WATER_FOOTPRINT_46591
    fragmentSource.insert(fragmentSource.find("void main(){"),R"GLSL(
uniform sampler2D mipOracle;
uniform vec4 sharedFootprint46591[6];
)GLSL");
    fragmentSource.insert(fragmentSource.find("void main(){")+std::strlen("void main(){"),R"GLSL(
if(mode>=16 && mode<19){vec2 q=mode==16?p0.xy:(mode==17?p0.zw:p1);
    value=vec4(textureQueryLod(mipOracle,q),texture(mipOracle,q).x*8,
        textureGrad(mipOracle,q,dFdxFine(q),dFdyFine(q)).x*8);return;}
if(mode>=19 && mode<25){vec4 g=sharedFootprint46591[mode-19];
    value=textureGrad(mipOracle,vec2(.375,.625),g.xy,g.zw);return;}
)GLSL");
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
    fragmentSource.insert(fragmentSource.find("void main(){")+std::strlen("void main(){"),R"GLSL(
if(mode>=31 && mode<37){int wave=(mode-31)%3;vec2 q=wave==0?p0.xy:(wave==1?p0.zw:p1);
    vec3 normal=mode<34?texture(mipOracle,q).xyz:textureGrad(mipOracle,q,dFdxFine(q),dFdyFine(q)).xyz;
    value=vec4(normal*2-1,1);return;}
)GLSL");
#endif
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
    // Constant dyadic mip contents: isolate gradient/LOD policy, NOT original normals.
    const std::string queryDeclarations=R"GLSL(
uniform sampler2D mipOracle;
vec4 literalGradient(int wave, bool nativeInput) {
    if(wave==0)return nativeInput?vec4(-0.00060717761516571045,-0.00045514106750488281,0.00002740323543548584,-0.0032954216003417969):vec4(-0.00060717761516571045,-0.00045514106750488281,0.000027395784854888916,-0.0032956600189208984);
    if(wave==1)return nativeInput?vec4(-0.0068302154541015625,-0.0102386474609375,0.00030517578125,-0.07415008544921875):vec4(-0.0068302154541015625,-0.0102386474609375,0.000308990478515625,-0.07415771484375);
    return nativeInput?vec4(-0.00151824951171875,-0.0022754669189453125,0.00006866455078125,-0.016477584838867188):vec4(-0.00151824951171875,-0.0022735595703125,0.000068902969360351562,-0.016481399536132812);
}
)GLSL";
    const auto mainAt=fragmentSource.find("void main(){"); require(mainAt!=std::string::npos,"GL exact query insertion anchor");
    fragmentSource.insert(mainAt,queryDeclarations);
    const auto bodyAt=fragmentSource.find("void main(){")+std::strlen("void main(){");
    fragmentSource.insert(bodyAt,R"GLSL(
if(mode>=16 && mode<19){vec2 q=mode==16?p0.xy:(mode==17?p0.zw:p1);
    value=vec4(textureQueryLod(mipOracle,q),texture(mipOracle,q).x*8,
        textureGrad(mipOracle,q,dFdxFine(q),dFdyFine(q)).x*8);return;}
if(mode>=19 && mode<25){vec4 g=literalGradient((mode-19)%3,mode>=22);
    value=textureGrad(mipOracle,vec2(.375,.625),g.xy,g.zw);return;}
)GLSL");
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
    // The candidate shader must not even contain the earlier per-pixel gradient oracle.
    const auto literalAt=fragmentSource.find("vec4 literalGradient("),literalEnd=fragmentSource.find("void main(){",literalAt);
    require(literalAt!=std::string::npos && literalEnd!=std::string::npos,"GL remove unused captured-gradient declaration");
    fragmentSource.erase(literalAt,literalEnd-literalAt);
    const auto literalBranch=fragmentSource.find("if(mode>=19 && mode<25){vec4 g=literalGradient(");
    const auto literalBranchEnd=fragmentSource.find("return;}",literalBranch);
    require(literalBranch!=std::string::npos && literalBranchEnd!=std::string::npos,"GL remove captured-gradient branch");
    fragmentSource.erase(literalBranch,literalBranchEnd+std::strlen("return;}")-literalBranch);
    fragmentSource.insert(fragmentSource.find("void main(){"),commonShader(false));
    fragmentSource.insert(fragmentSource.find("void main(){")+std::strlen("void main(){"),R"GLSL(
if(mode>=19 && mode<22){value=commonGradient(mode-19,gl_FragCoord.xy);return;}
if(mode>=22 && mode<25){int wave=mode-22;vec4 g=commonGradient(wave,gl_FragCoord.xy);
    value=textureGrad(mipOracle,commonUV(wave,gl_FragCoord.xy),g.xy,g.zw);return;}
if(mode==25){value=vec4(commonUV(0,gl_FragCoord.xy),commonUV(1,gl_FragCoord.xy));return;}
if(mode==26){value=vec4(commonUV(2,gl_FragCoord.xy),commonScalar(6,gl_FragCoord.xy),1);return;}
)GLSL");
#endif
#endif
#ifdef FIREDODO_WATER_EXPLICIT_QUOTIENT_TEST
    selectExplicitQuotient(fragmentSource);
#endif
    const auto ps=api.shader(GL_FRAGMENT_SHADER,fragmentSource);
    const GLuint program=api.glCreateProgram(); api.glAttachShader(program,vs); api.glAttachShader(program,ps);
    const char* feedbackNames[]={"gl_Position","n0","n1","basis"};
    api.glTransformFeedbackVaryings(program,4,feedbackNames,GL_INTERLEAVED_ATTRIBS);
    api.glBindFragDataLocation(program,0,"value"); api.glLinkProgram(program);
    GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked); require(linked!=0,"literal GL link");
    GLuint fbo=0,texture=0,vao=0,buffer=0,feedback=0,feedbackBuffer=0,feedbackQuery=0;
    api.glGenTransformFeedbacks(1,&feedback); api.glGenBuffers(1,&feedbackBuffer); api.glGenQueries(1,&feedbackQuery);
    api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,feedback); api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,feedbackBuffer);
    api.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,3*15*sizeof(float),nullptr,GL_STREAM_READ);
    api.glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,feedbackBuffer);
    api.glGenFramebuffers(1,&fbo); glGenTextures(1,&texture);
    api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,height,0,GL_RGBA,GL_FLOAT,nullptr);
    api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"literal GL FP32 target");
    api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(1,&buffer); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
    for(unsigned a=0;a<4;++a) { api.glEnableVertexAttribArray(a); api.glVertexAttribPointer(a,a==3?1:(a==2?2:4),GL_FLOAT,GL_FALSE,
        sizeof(Vertex),reinterpret_cast<void*>(a==3?40:SIZE_T(a)*16)); }
    api.glUseProgram(program); glViewport(0,0,width,height); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND); glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glEnable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glClearColor(0,0,0,0);
    const GLint mode=api.glGetUniformLocation(program,"mode"); require(mode>=0,"literal GL plane selector");
    const GLint setup=api.glGetUniformLocation(program,"setup"); require(setup>=0,"literal GL projection selector");
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
    GLuint mipTexture=0; glGenTextures(1,&mipTexture); api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,mipTexture);
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
    require(samePassTexture46591 && samePassTexture46591->mips.size()==6,"admitted original six-mip texture owner");
    for(unsigned level=0;level<samePassTexture46591->mips.size();++level){
        const auto& mip=samePassTexture46591->mips[level];
        glTexImage2D(GL_TEXTURE_2D,GLint(level),GL_RGBA8,mip.width,mip.height,0,GL_RGBA,GL_UNSIGNED_BYTE,mip.bytes.data());
        std::vector<std::uint8_t> bytes(mip.bytes.size());glGetTexImage(GL_TEXTURE_2D,GLint(level),GL_RGBA,GL_UNSIGNED_BYTE,bytes.data());
        require(bytes==mip.bytes,"same-pass GL all original mip bytes exact");
    }
#else
    for(unsigned level=0,size=256;size;size/=2,++level) {
        std::vector<float> mip(std::size_t(size)*size*4,0.f);
        for(std::size_t at=0;at<mip.size();at+=4) { mip[at]=float(level)/8; mip[at+3]=1; }
        glTexImage2D(GL_TEXTURE_2D,GLint(level),GL_RGBA32F,size,size,0,GL_RGBA,GL_FLOAT,mip.data());
    }
#endif
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,GLint(samePassTexture46591->mips.size()-1));
#else
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,8);
#endif
    api.glUniform1i(api.glGetUniformLocation(program,"mipOracle"),1); api.glActiveTexture(GL_TEXTURE0);
#ifdef FIREDODO_WATER_FOOTPRINT_46591
    api.glUniform4fv(api.glGetUniformLocation(program,"sharedFootprint46591[0]"),6,footprintGradients46591[0].data());
#endif
#endif
    for(const auto& fixture:fixtures) for(unsigned variant=0;variant<variants;++variant) {
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME46591
        if(&fixture!=fixtures.data() || variant>=4) continue;
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        if(variant>=4) continue;
#else
#ifdef FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
        if(&fixture!=fixtures.data() || (variant>=4 && (variant<24 || variant>=28))) continue;
#else
        if(&fixture!=fixtures.data() || variant>=4) continue;
#endif
#endif
#endif
        if(variant>=commonVariants) continue; // Native-only GS diagnostics.
        if(!validVariant(fixture,variant)) continue;
        const auto data=vertices(fixture,variant,false);
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        const auto commonCoefficients=commonPlane(data);
        api.glUniform4fv(api.glGetUniformLocation(program,"commonPlanes[0]"),7,commonCoefficients.gpu.data());
        api.glUniform4fv(api.glGetUniformLocation(program,"commonOrigin"),1,commonCoefficients.gpu.data()+28);
#endif
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(data),data.data(),GL_STATIC_DRAW);
        const unsigned selected=effectiveSetup(data,variant,false);
        api.glUniform1i(setup,selected);
        if(variant/4==8) std::cout<<"WaterLiteralPrimitiveGate region="<<fixture.region<<" combination="<<variant%4
            <<" api=GL selectedSetup="<<selected<<" vertices=3 fixtureTagUsedForDecision=0"<<std::endl;
        glScissor(fixture.x,fixture.y,1,1); Packet packet{};
        for(unsigned plane=0;plane<5;++plane) {
            glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,plane); glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(fixture.x,fixture.y,1,1,GL_RGBA,GL_FLOAT,packet[plane].data());
        }
        require(glGetError()==GL_NO_ERROR,"literal GL draw/readback"); report(fixture,variant,"GL",packet);
        result[&fixture-fixtures.data()][variant]=packet;
        auto& detail=glDetails[&fixture-fixtures.data()][variant];
        glScissor(fixture.x&~1u,fixture.y&~1u,2,2);
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
        for(unsigned plane=0;plane<6;++plane){
            glClear(GL_COLOR_BUFFER_BIT);api.glUniform1i(mode,31+plane);glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(fixture.x,fixture.y,1,1,GL_RGBA,GL_FLOAT,detail.normals[plane].data());
        }
        require(glGetError()==GL_NO_ERROR,"same-pass original GL normal readback");
#endif
        for(unsigned plane=0;plane<derivativePlanes;++plane) {
            glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,7+plane); glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(fixture.x,fixture.y,1,1,GL_RGBA,GL_FLOAT,detail.derivative[plane].data());
        }
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
        for(unsigned plane=0;plane<9;++plane) {
            glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,16+plane); glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(fixture.x,fixture.y,1,1,GL_RGBA,GL_FLOAT,detail.mip[plane].data());
        }
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        for(unsigned plane=0;plane<8;++plane) {
            glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,19+plane); glDrawArrays(GL_TRIANGLES,0,3);
            for(unsigned corner=0;corner<4;++corner)
                glReadPixels((fixture.x&~1u)+(corner&1u),(fixture.y&~1u)+corner/2,1,1,GL_RGBA,GL_FLOAT,
                    detail.commonQuad[corner][plane].data());
        }
#endif
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
        for(unsigned plane=0;plane<5;++plane) {
            glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,plane); glDrawArrays(GL_TRIANGLES,0,3);
            for(unsigned corner=0;corner<4;++corner) {
                const unsigned x=(fixture.x&~1u)+(corner&1u),y=(fixture.y&~1u)+(corner/2);
                glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,detail.quad[corner][plane].data());
            }
        }
#if !defined(FIREDODO_WATER_COMMON_GRADIENT_TEST) && !defined(FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE)
        for(const auto& pixel:detail.quad) require(pixel[4][3]>0,"GL full quad covered, not cleared agreement");
#endif
        require(detail.quad[(fixture.x&1u)+2*(fixture.y&1u)]==packet,"GL selected pixel exact under full-quad scissor");
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
        if(exportVertexPlanes){
            glClear(GL_COLOR_BUFFER_BIT);api.glUniform1i(mode,5);glDrawArrays(GL_TRIANGLES,0,3);
            for(unsigned corner=0;corner<4;++corner)glReadPixels((fixture.x&~1u)+(corner&1u),(fixture.y&~1u)+corner/2,
                1,1,GL_RGBA,GL_FLOAT,planeGLBasis[&fixture-fixtures.data()][variant][corner].data());
        }
#endif
        glScissor(capturedPixelX,capturedPixelY,1,1);
        for(unsigned plane=0;plane<5;++plane) {
            glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,plane); glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(capturedPixelX,capturedPixelY,1,1,GL_RGBA,GL_FLOAT,detail.selectedCapturePixel[plane].data());
        }
#endif
        glScissor(fixture.x,fixture.y,1,1);
        if(&fixture==fixtures.data() && variant==0) {
            glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,6); glDrawArrays(GL_TRIANGLES,0,3);
            std::array<float,4> ties{}; glReadPixels(fixture.x,fixture.y,1,1,GL_RGBA,GL_FLOAT,ties.data());
            require(ties==std::array<float,4>{{0,2,0,-2}},"GL runtime positive/negative even/odd round ties");
            std::cout<<"WaterLiteralGpuTieOracle api=GL pass=1 source=fragment-pixel-center"<<std::endl;
        }
        Basis basis{};
        for(unsigned point=0;point<3;++point) {
            const int sx=int(fixture.x)+(point==1?fixture.basisDx:0),sy=int(fixture.y)+(point==2?fixture.basisDy:0);
            require(sx>=0 && sy>=0 && sx<int(width) && sy<int(height),"bounded literal basis point");
            const unsigned x=unsigned(sx),y=unsigned(sy);
            glScissor(x,y,1,1); glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,5); glDrawArrays(GL_TRIANGLES,0,3);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,basis[point].data());
            if(point>0) {
                for(unsigned plane=0;plane<5;++plane) {
                    glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,plane); glDrawArrays(GL_TRIANGLES,0,3);
                    glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,detail.neighbor[point-1][plane].data());
                }
#ifndef FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
                require(detail.neighbor[point-1][4][3]>0,"neighbor packet is covered, not cleared agreement");
#endif
            }
        }
        const auto inferred=reportBasis(fixture,variant,"GL",basis);
        const unsigned negativeX=fixture.clipped?width-1:0,negativeY=fixture.clipped?height-1:0;
        glScissor(negativeX,negativeY,1,1); glClear(GL_COLOR_BUFFER_BIT); api.glUniform1i(mode,4); glDrawArrays(GL_TRIANGLES,0,3);
        std::array<float,4> uncovered{}; glReadPixels(negativeX,negativeY,1,1,GL_RGBA,GL_FLOAT,uncovered.data());
        require(uncovered==std::array<float,4>{},"literal GL uncovered point remains cleared");
        glEnable(GL_RASTERIZER_DISCARD); api.glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,feedbackQuery);
        api.glBeginTransformFeedback(GL_TRIANGLES); glDrawArrays(GL_TRIANGLES,0,3); api.glEndTransformFeedback();
        api.glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN); glDisable(GL_RASTERIZER_DISCARD);
        GLuint written=0; api.glGetQueryObjectuiv(feedbackQuery,GL_QUERY_RESULT,&written);
        require(written==1,"literal GL feedback contains exactly one complete triangle");
        std::array<std::array<float,15>,3> emitted{};
        api.glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,sizeof(emitted),emitted.data());
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
        planeGLPayload[&fixture-fixtures.data()][variant]=emitted;
#endif
        for(unsigned i=0;i<3;++i) {
            std::array<float,4> clip{}; std::copy_n(emitted[i].begin(),4,clip.begin());
            reportVertex(fixture,variant,"GL",i,clip,inferred[i]);
        }
    }
    glDisable(GL_SCISSOR_TEST); api.glUseProgram(0); api.glBindVertexArray(0); api.glBindBuffer(GL_ARRAY_BUFFER,0);
    api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glDeleteBuffers(1,&buffer); api.glDeleteVertexArrays(1,&vao);
    api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&texture); api.glDeleteProgram(program);
    api.glDeleteShader(vs); api.glDeleteShader(ps); require(glGetError()==GL_NO_ERROR,"literal GL cleanup");
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
    glDeleteTextures(1,&mipTexture);
#endif
    api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,0); api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,0);
    api.glDeleteTransformFeedbacks(1,&feedback); api.glDeleteBuffers(1,&feedbackBuffer); api.glDeleteQueries(1,&feedbackQuery);
    require(glGetError()==GL_NO_ERROR,"literal GL feedback cleanup");
    return result;
}
#ifdef FIREDODO_WATER_UV_PLANE_CONTROL_TEST
} // namespace firedodo_literal_test
#include "firedodo_water_uv_plane_gpu_test.h"
namespace firedodo_literal_test {
#endif
static Results runNative()
{
    using namespace firedodo_native; Results result{};
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
    Com<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"captured triangle debug layer");
    debug->EnableDebugLayer();
#endif
    Com<IDXGIFactory1> factory; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"literal DXGI factory");
    Com<ID3D12Device> device; SIZE_T memory=0; DXGI_ADAPTER_DESC1 chosen{};
    for(UINT i=0;;++i) {
        Com<IDXGIAdapter1> adapter; const HRESULT hr=factory->EnumAdapters1(i,&adapter);
        if(hr==DXGI_ERROR_NOT_FOUND) break; require(SUCCEEDED(hr),"literal adapter enumeration");
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"literal adapter identity");
        if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE || (device && desc.DedicatedVideoMemory<=memory)) continue;
        Com<ID3D12Device> candidate;
        if(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&candidate)))) {
            device=std::move(candidate); chosen=desc; memory=desc.DedicatedVideoMemory;
        }
    }
    require(device!=nullptr,"literal hardware D3D12 adapter");
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
    Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info)),"captured triangle debug info queue");
#endif
    std::wcout<<L"WaterLiteralAdapter "<<chosen.Description<<std::endl;
    D3D12_COMMAND_QUEUE_DESC q{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"literal queue");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device.Get(),queue.Get())),"literal fenced owner");
    D3D12_ROOT_PARAMETER parameter{}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameter.Constants.Num32BitValues=2; parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rootDesc{}; rootDesc.NumParameters=1; rootDesc.pParameters=&parameter;
    rootDesc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
    D3D12_DESCRIPTOR_RANGE mipRange{}; mipRange.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV; mipRange.NumDescriptors=1;
    std::array<D3D12_ROOT_PARAMETER,2> parameters{{parameter,{}}};
    parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable={1,&mipRange}; parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.MaxLOD=FLT_MAX; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    rootDesc.NumParameters=2; rootDesc.pParameters=parameters.data(); rootDesc.NumStaticSamplers=1; rootDesc.pStaticSamplers=&sampler;
#ifdef FIREDODO_WATER_FOOTPRINT_46591
    std::array<D3D12_ROOT_PARAMETER,3> footprintParameters{{parameters[0],parameters[1],{}}};
    footprintParameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    footprintParameters[2].Constants.ShaderRegister=1;footprintParameters[2].Constants.Num32BitValues=24;
    footprintParameters[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    rootDesc.NumParameters=3;rootDesc.pParameters=footprintParameters.data();
#endif
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
    std::array<D3D12_ROOT_PARAMETER,3> commonParameters{{parameters[0],parameters[1],{}}};
    commonParameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    commonParameters[2].Constants.ShaderRegister=1; commonParameters[2].Constants.Num32BitValues=32;
    commonParameters[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    rootDesc.NumParameters=3; rootDesc.pParameters=commonParameters.data();
#endif
#endif
    Com<ID3DBlob> serialized,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)),"literal root serialize");
    require(SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"literal root");
    std::string source=R"HLSL(
cbuffer Mode:register(b0){uint mode;uint setup;}
struct In {float4 clip:POSITION;float4 uv:TEXCOORD0;float2 tail:TEXCOORD1;float sourceW:TEXCOORD4;uint id:SV_VertexID;};
struct Out {float4 position:SV_Position;float4 p0:TEXCOORD0;float2 p1:TEXCOORD1;
noperspective float4 n0:TEXCOORD2;noperspective float4 n1:TEXCOORD3;noperspective float3 basis:TEXCOORD4;};
Out vs(In v){Out o;o.position=v.clip;
if(setup==4)o.position=float4(v.clip.xyz/v.clip.w,1);
if(setup==5)o.position=float4(v.clip.xyz*(1/v.clip.w),1);
if(setup==6 || setup==7){
    precise float2 ndc=v.clip.xy/v.clip.w;
    precise float2 product=ndc*float2(1920.5,989);
    precise float2 window=product+float2(1920.5,989);
    precise float2 snapped=round(window*256)/256;
    precise float2 recovered=snapped/float2(1920.5,989)-float2(1,1);
    if(setup==6)o.position.xy=recovered*v.clip.w;
    else o.position=float4(recovered,v.clip.z/v.clip.w,1);
}
o.p0=v.uv;o.p1=v.tail;o.n0=v.uv/v.sourceW;o.n1=float4(v.tail,1,0)/v.sourceW;
o.basis=v.id==0?float3(1,0,0):(v.id==1?float3(0,1,0):float3(0,0,1));return o;}
float4 ps(Out v):SV_Target {if(mode==0)return (setup==0 || setup==6)?v.p0:v.n0/v.n1.z;if(mode==1)return float4((setup==0 || setup==6)?v.p1:v.n1.xy/v.n1.z,v.n1.z,1/v.position.w);
if(mode==2)return v.n0;if(mode==3)return float4(v.n1.xy,0,0);if(mode==5)return float4(v.basis,1);
if(mode==6){float q=frac(v.position.x);return round(float4(q,q+1,-q,-q-1));}
if(mode>=7){float4 a=(setup==0 || setup==6)?v.p0:v.n0/v.n1.z;float2 b=(setup==0 || setup==6)?v.p1:v.n1.xy/v.n1.z;
if(mode<10)return mode==7?ddx(a):(mode==8?-ddy(a):float4(ddx(b),-ddy(b)));
if(mode<13)return mode==10?ddx_fine(a):(mode==11?-ddy_fine(a):float4(ddx_fine(b),-ddy_fine(b)));
return mode==13?ddx_coarse(a):(mode==14?-ddy_coarse(a):float4(ddx_coarse(b),-ddy_coarse(b)));}return v.position;}
)HLSL";
#ifdef FIREDODO_WATER_FOOTPRINT_46591
    source.insert(source.find("float4 ps("),R"HLSL(
Texture2D<float4> mipOracle:register(t0);SamplerState mipSampler:register(s0);
cbuffer Footprints:register(b1){float4 sharedFootprint46591[6];}
)HLSL");
    source.insert(source.find("float4 ps(Out v):SV_Target {")+std::strlen("float4 ps(Out v):SV_Target {"),R"HLSL(
if(mode>=16 && mode<19){float2 q=mode==16?v.p0.xy:(mode==17?v.p0.zw:v.p1);
    return float4(mipOracle.CalculateLevelOfDetail(mipSampler,q),mipOracle.CalculateLevelOfDetailUnclamped(mipSampler,q),
        mipOracle.Sample(mipSampler,q).x*8,mipOracle.SampleGrad(mipSampler,q,ddx_fine(q),ddy_fine(q)).x*8);}
if(mode>=19 && mode<25){float4 g=sharedFootprint46591[mode-19];
    return mipOracle.SampleGrad(mipSampler,float2(.375,.625),g.xy,-g.zw);}
)HLSL");
#ifdef FIREDODO_WATER_QUAD_REPHASE_46591
    source.insert(source.find("float4 ps("),waterOfflineQuadGradientShader());
    const std::array<const char*,5> rephaseWInputs{{"1/v.position.w","v.position.w","0","-1","asfloat(0x7fc00000u)"}};
    require(rephaseWControl46591<rephaseWInputs.size(),"bounded private W controls");
    source.insert(source.find("float4 ps(Out v):SV_Target {")+std::strlen("float4 ps(Out v):SV_Target {"),
        "\nif(mode>=25 && mode<31){uint wave=(mode-25)%3;float2 q=wave==0?v.p0.xy:(wave==1?v.p0.zw:v.p1);"
        "WaterQuadGradient g=waterQuadGradient(q,"+std::string(rephaseWInputs[rephaseWControl46591])+",v.position.xy,"+std::to_string(rephaseExtent46591)+
        ");if(mode<28)return g.value;return float4(mipOracle.SampleGrad(mipSampler,q,g.value.xy,-g.value.zw).x*8,g.valid,0,1);}\n");
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
    source.insert(source.find("float4 ps(Out v):SV_Target {")+std::strlen("float4 ps(Out v):SV_Target {"),
        "\nif(mode>=31 && mode<40){uint wave=(mode-31)%3;float2 q=wave==0?v.p0.xy:(wave==1?v.p0.zw:v.p1);"
        "WaterQuadGradient g=waterQuadGradient(q,"+std::string(rephaseWInputs[rephaseWControl46591])+",v.position.xy,"+std::to_string(rephaseExtent46591)+
        ");float3 normal;if(mode<34)normal=mipOracle.Sample(mipSampler,q).xyz;"
        "else if(mode<37)normal=mipOracle.SampleGrad(mipSampler,q,ddx_fine(q),ddy_fine(q)).xyz;"
        "else normal=mipOracle.SampleGrad(mipSampler,q,g.value.xy,-g.value.zw).xyz;return float4(normal*2-1,1);}\n");
#endif
#endif
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
    const auto psAt=source.find("float4 ps("); require(psAt!=std::string::npos,"HLSL exact query insertion anchor");
    source.insert(psAt,R"HLSL(
Texture2D<float4> mipOracle:register(t0); SamplerState mipSampler:register(s0);
float4 literalGradient(uint wave, bool nativeInput) {
    if(wave==0)return nativeInput?float4(-0.00060717761516571045,-0.00045514106750488281,0.00002740323543548584,-0.0032954216003417969):float4(-0.00060717761516571045,-0.00045514106750488281,0.000027395784854888916,-0.0032956600189208984);
    if(wave==1)return nativeInput?float4(-0.0068302154541015625,-0.0102386474609375,0.00030517578125,-0.07415008544921875):float4(-0.0068302154541015625,-0.0102386474609375,0.000308990478515625,-0.07415771484375);
    return nativeInput?float4(-0.00151824951171875,-0.0022754669189453125,0.00006866455078125,-0.016477584838867188):float4(-0.00151824951171875,-0.0022735595703125,0.000068902969360351562,-0.016481399536132812);
}
)HLSL");
    const auto psBody=source.find("float4 ps(Out v):SV_Target {")+std::strlen("float4 ps(Out v):SV_Target {");
    source.insert(psBody,R"HLSL(
if(mode>=16 && mode<19){float2 q=mode==16?v.p0.xy:(mode==17?v.p0.zw:v.p1);
    return float4(mipOracle.CalculateLevelOfDetail(mipSampler,q),mipOracle.CalculateLevelOfDetailUnclamped(mipSampler,q),
        mipOracle.Sample(mipSampler,q).x*8,mipOracle.SampleGrad(mipSampler,q,ddx_fine(q),ddy_fine(q)).x*8);}
if(mode>=19 && mode<25){float4 g=literalGradient((mode-19)%3,mode>=22);
    return mipOracle.SampleGrad(mipSampler,float2(.375,.625),g.xy,-g.zw);}
)HLSL");
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
    const auto literalAt=source.find("float4 literalGradient("),literalEnd=source.find("float4 ps(",literalAt);
    require(literalAt!=std::string::npos && literalEnd!=std::string::npos,"HLSL remove unused captured-gradient declaration");
    source.erase(literalAt,literalEnd-literalAt);
    const auto literalBranch=source.find("if(mode>=19 && mode<25){float4 g=literalGradient(");
    const auto literalBranchEnd=source.find('}',literalBranch);
    require(literalBranch!=std::string::npos && literalBranchEnd!=std::string::npos,"HLSL remove captured-gradient branch");
    source.erase(literalBranch,literalBranchEnd+1-literalBranch);
    source.insert(source.find("float4 ps("),commonShader(true));
    source.insert(source.find("float4 ps(Out v):SV_Target {")+std::strlen("float4 ps(Out v):SV_Target {"),R"HLSL(
float2 commonPixel=float2(v.position.x,1978-v.position.y);
if(mode>=19 && mode<22)return commonGradient(int(mode)-19,commonPixel);
if(mode>=22 && mode<25){int wave=int(mode)-22;float4 g=commonGradient(wave,commonPixel);
    return mipOracle.SampleGrad(mipSampler,commonUV(wave,commonPixel),g.xy,-g.zw);}
if(mode==25)return float4(commonUV(0,commonPixel),commonUV(1,commonPixel));
if(mode==26)return float4(commonUV(2,commonPixel),commonScalar(6,commonPixel),1);
)HLSL");
#endif
#endif
#ifdef FIREDODO_WATER_EXPLICIT_QUOTIENT_TEST
    selectExplicitQuotient(source);
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
    const std::string oldScale="1920.5,989",newScale="1170.5,926";
    std::size_t scaleAt=0;unsigned scaleCount=0;
    while((scaleAt=source.find(oldScale,scaleAt))!=std::string::npos){
        source.replace(scaleAt,oldScale.size(),newScale);scaleAt+=newScale.size();++scaleCount;}
    require(scaleCount==3,"three native viewport-control extent constants");
#endif
    Com<ID3DBlob> vs,ps;
    const auto compile=[&](const char* entryPoint,const char* profile,Com<ID3DBlob>& blob) {
        const HRESULT hr=D3DCompile(source.c_str(),source.size(),nullptr,nullptr,nullptr,entryPoint,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&error);
        if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
        require(SUCCEEDED(hr),"literal HLSL compile");
    };
    compile("vs","vs_5_0",vs); compile("ps","ps_5_0",ps);
    const D3D12_INPUT_ELEMENT_DESC input[]={{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",4,DXGI_FORMAT_R32_FLOAT,0,40,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{}; state.pRootSignature=root.Get(); state.InputLayout={input,4};
    state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    state.SampleMask=UINT_MAX; state.SampleDesc.Count=1; state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; state.RasterizerState.DepthClipEnable=TRUE;
    state.NumRenderTargets=1; state.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
    state.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    Com<ID3D12PipelineState> pipeline; require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline))),"literal PSO");
    auto feedbackState=state; feedbackState.PS={}; feedbackState.NumRenderTargets=0;
    feedbackState.RTVFormats[0]=DXGI_FORMAT_UNKNOWN;
    const D3D12_SO_DECLARATION_ENTRY outputEntries[]={{0,"SV_Position",0,0,4,0},
        {0,"TEXCOORD",2,0,4,0},{0,"TEXCOORD",3,0,4,0},{0,"TEXCOORD",4,0,1,0}};
    const UINT outputStride=sizeof(NativeWaterVertexOutput);
    // Reuse the existing fenced 13-float/count/query owner for raw storage only;
    // this fixture's latter nine fields are NOT production water semantics.
    feedbackState.StreamOutput={outputEntries,4,&outputStride,1,D3D12_SO_NO_RASTERIZED_STREAM};
    Com<ID3D12PipelineState> feedbackPipeline;
    require(SUCCEEDED(device->CreateGraphicsPipelineState(&feedbackState,IID_PPV_ARGS(&feedbackPipeline))),"literal retained-VS stream-output companion");
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
    Com<ID3D12PipelineState> planeBasisFeedback;
    if(exportVertexPlanes){
        // Second raw 13-float export: position4, unmodified UV6, one-hot basis3.
        const D3D12_SO_DECLARATION_ENTRY basisEntries[]={{0,"SV_Position",0,0,4,0},
            {0,"TEXCOORD",0,0,4,0},{0,"TEXCOORD",1,0,2,0},{0,"TEXCOORD",4,0,3,0}};
        auto basisState=feedbackState;basisState.StreamOutput.pSODeclaration=basisEntries;
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&basisState,IID_PPV_ARGS(&planeBasisFeedback))),"same-VS raw UV/basis SO companion");
    }
#endif
    // Compile ONLY the inserted stage independently. Both companion PSOs
    // retain the exact baseline VS and PS blobs; no VS/source specialization.
    const char* geometrySource=R"HLSL(
struct Out {float4 position:SV_Position;float4 p0:TEXCOORD0;float2 p1:TEXCOORD1;
noperspective float4 n0:TEXCOORD2;noperspective float4 n1:TEXCOORD3;noperspective float3 basis:TEXCOORD4;};
struct GSOut {float4 position:SV_Position;float4 p0:TEXCOORD0;float2 p1:TEXCOORD1;
noperspective float4 n0:TEXCOORD2;noperspective float4 n1:TEXCOORD3;noperspective float3 basis:TEXCOORD4;
nointerpolation float owner:TEXCOORD5;};
GSOut exportOutput(Out v,uint primitive){GSOut o;o.position=v.position;o.p0=v.p0;o.p1=v.p1;
    o.n0=v.n0;o.n1=v.n1;o.basis=v.basis;o.owner=float(primitive+1);return o;}
[maxvertexcount(3)] void passThrough(triangle Out input[3],uint primitive:SV_PrimitiveID,inout TriangleStream<GSOut> stream){
    [unroll] for(uint i=0;i<3;++i) stream.Append(exportOutput(input[i],primitive)); stream.RestartStrip();
}
[maxvertexcount(3)] void gated(triangle Out input[3],uint primitive:SV_PrimitiveID,inout TriangleStream<GSOut> stream){
    bool admitted=true;
    [unroll] for(uint i=0;i<3;++i){float4 p=input[i].position;
        admitted=admitted && all(isfinite(p)) && p.w>0 && abs(p.x)<p.w && abs(p.y)<p.w && p.z>0 && p.z<p.w;
    }
    [unroll] for(uint j=0;j<3;++j){Out o=input[j];
        if(admitted){
            precise float2 ndc=o.position.xy/o.position.w;
            precise float2 product=ndc*float2(1920.5,989);
            precise float2 window=product+float2(1920.5,989);
            precise float2 snapped=round(window*256)/256;
            precise float2 recovered=snapped/float2(1920.5,989)-float2(1,1);
            o.position.xy=recovered*o.position.w;
        }
        // Previously unused linear padding; SO exports it at float offset11.
        // It does not enter any PS packet or derivative expression.
        o.n1.w=admitted?1:0;
        stream.Append(exportOutput(o,primitive));
    }
    stream.RestartStrip();
}
)HLSL";
    std::array<Com<ID3D12PipelineState>,2> geometryPipeline,geometryFeedback;
    std::array<Com<ID3DBlob>,2> geometryBlob;
    const D3D12_SO_DECLARATION_ENTRY geometryEntries[]={{0,"SV_Position",0,0,4,0},
        {0,"TEXCOORD",2,0,4,0},{0,"TEXCOORD",3,0,4,0},{0,"TEXCOORD",5,0,1,0}};
    for(unsigned stage=0;stage<2;++stage) {
        error.Reset();
        const HRESULT hr=D3DCompile(geometrySource,std::strlen(geometrySource),nullptr,nullptr,nullptr,
            stage?"gated":"passThrough","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&geometryBlob[stage],&error);
        if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
        require(SUCCEEDED(hr),"literal independent geometry-stage compile");
        auto gsState=state; gsState.GS={geometryBlob[stage]->GetBufferPointer(),geometryBlob[stage]->GetBufferSize()};
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&gsState,IID_PPV_ARGS(&geometryPipeline[stage]))),"literal GS raster companion");
        auto gsFeedback=feedbackState; gsFeedback.GS=gsState.GS;
        gsFeedback.StreamOutput.pSODeclaration=geometryEntries;
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&gsFeedback,IID_PPV_ARGS(&geometryFeedback[stage]))),"literal GS stream-output companion");
    }
    D3D12_RESOURCE_DESC texture{}; texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; texture.Width=width;
    unsigned nativePhase=0;
#ifdef FIREDODO_WATER_FOOTPRINT_46591
    nativePhase=nativeFootprintRowPhase46591;
    require(nativePhase<=1,"bounded private native row phase");
#endif
    const unsigned nativeRasterHeight=height+nativePhase;
    texture.Height=nativeRasterHeight; texture.DepthOrArraySize=texture.MipLevels=1; texture.Format=state.RTVFormats[0]; texture.SampleDesc.Count=1;
    texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT; Com<ID3D12Resource> target;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&texture,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target))),"literal native FP32 target");
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> descriptors; require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&descriptors))),"literal RTV heap");
    const auto rtv=descriptors->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,rtv);
    D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=6*sizeof(Vertex);
    buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    heap.Type=D3D12_HEAP_TYPE_UPLOAD; Com<ID3D12Resource> upload;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload))),"literal vertex upload");
    const D3D12_VERTEX_BUFFER_VIEW vb={upload->GetGPUVirtualAddress(),UINT(buffer.Width),sizeof(Vertex)};
    const D3D12_VIEWPORT viewport={0,float(nativePhase),float(width),float(height),0,1}; const float clear[4]={};
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
    auto mipDesc=texture; mipDesc.Width=mipDesc.Height=256; mipDesc.MipLevels=9; mipDesc.Flags=D3D12_RESOURCE_FLAG_NONE;
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
    require(samePassTexture46591 && samePassTexture46591->mips.size()==6,"admitted original native six-mip texture owner");
    mipDesc.Width=samePassTexture46591->mips[0].width;mipDesc.Height=samePassTexture46591->mips[0].height;
    mipDesc.MipLevels=static_cast<UINT16>(samePassTexture46591->mips.size());mipDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
#endif
    heap.Type=D3D12_HEAP_TYPE_DEFAULT; Com<ID3D12Resource> mipTexture,mipUpload;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&mipDesc,D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,IID_PPV_ARGS(&mipTexture))),"synthetic dyadic mip texture");
    std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT,9> footprints{}; UINT64 mipBytes=0;
    device->GetCopyableFootprints(&mipDesc,0,mipDesc.MipLevels,0,footprints.data(),nullptr,nullptr,&mipBytes);
    auto mipBuffer=buffer; mipBuffer.Width=mipBytes; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&mipBuffer,D3D12_RESOURCE_STATE_GENERIC_READ,
        nullptr,IID_PPV_ARGS(&mipUpload))),"synthetic mip upload");
    void* mipMapped=nullptr; require(SUCCEEDED(mipUpload->Map(0,nullptr,&mipMapped)),"synthetic mip map");
    for(unsigned level=0;level<mipDesc.MipLevels;++level) for(unsigned y=0;y<footprints[level].Footprint.Height;++y) {
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
        const auto& mip=samePassTexture46591->mips[level];
        std::memcpy(static_cast<unsigned char*>(mipMapped)+footprints[level].Offset+std::size_t(y)*footprints[level].Footprint.RowPitch,
            mip.bytes.data()+std::size_t(y)*mip.width*4,std::size_t(mip.width)*4);
#else
        auto* line=reinterpret_cast<float*>(static_cast<unsigned char*>(mipMapped)+footprints[level].Offset+
            std::size_t(y)*footprints[level].Footprint.RowPitch);
        for(unsigned x=0;x<footprints[level].Footprint.Width;++x) {
            line[4*x]=float(level)/8; line[4*x+1]=line[4*x+2]=0; line[4*x+3]=1;
        }
#endif
    }
    mipUpload->Unmap(0,nullptr); require(SUCCEEDED(commands.begin(pipeline.Get())),"synthetic mip upload begin");
    for(unsigned level=0;level<mipDesc.MipLevels;++level) {
        D3D12_TEXTURE_COPY_LOCATION from{}; from.pResource=mipUpload.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint=footprints[level]; D3D12_TEXTURE_COPY_LOCATION to{}; to.pResource=mipTexture.Get();
        to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; to.SubresourceIndex=level;
        commands.list()->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    }
    D3D12_RESOURCE_BARRIER mipBarrier{}; mipBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    mipBarrier.Transition={mipTexture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    commands.list()->ResourceBarrier(1,&mipBarrier);
    require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"synthetic mips retired before draws");
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
    Com<ID3D12Resource> originalMipReadback;heap.Type=D3D12_HEAP_TYPE_READBACK;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&mipBuffer,D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,IID_PPV_ARGS(&originalMipReadback))),"same-pass original mip byte readback owner");
    require(SUCCEEDED(commands.begin(pipeline.Get())),"same-pass mip roundtrip begin");
    mipBarrier.Transition.StateBefore=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;mipBarrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
    commands.list()->ResourceBarrier(1,&mipBarrier);
    for(unsigned level=0;level<mipDesc.MipLevels;++level){
        D3D12_TEXTURE_COPY_LOCATION from{};from.pResource=mipTexture.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;from.SubresourceIndex=level;
        D3D12_TEXTURE_COPY_LOCATION to{};to.pResource=originalMipReadback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprints[level];
        commands.list()->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    }
    std::swap(mipBarrier.Transition.StateBefore,mipBarrier.Transition.StateAfter);commands.list()->ResourceBarrier(1,&mipBarrier);
    require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"same-pass mip roundtrip retired");
    void* originalBytes=nullptr;require(SUCCEEDED(originalMipReadback->Map(0,nullptr,&originalBytes)),"same-pass mip roundtrip map");
    for(unsigned level=0;level<mipDesc.MipLevels;++level){const auto& mip=samePassTexture46591->mips[level];
        for(unsigned rowIndex=0;rowIndex<mip.height;++rowIndex)require(std::memcmp(mip.bytes.data()+std::size_t(rowIndex)*mip.width*4,
            static_cast<const unsigned char*>(originalBytes)+footprints[level].Offset+std::size_t(rowIndex)*footprints[level].Footprint.RowPitch,
            std::size_t(mip.width)*4)==0,"same-pass native all original mip bytes exact");}
    originalMipReadback->Unmap(0,nullptr);
#endif
    D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc{}; srvHeapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeapDesc.NumDescriptors=1; srvHeapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; Com<ID3D12DescriptorHeap> mipHeap;
    require(SUCCEEDED(device->CreateDescriptorHeap(&srvHeapDesc,IID_PPV_ARGS(&mipHeap))),"synthetic mip SRV heap");
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format=mipDesc.Format; srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srv.Texture2D.MipLevels=mipDesc.MipLevels;
    device->CreateShaderResourceView(mipTexture.Get(),&srv,mipHeap->GetCPUDescriptorHandleForHeapStart());
#endif
    for(const auto& fixture:fixtures) for(unsigned variant=0;variant<variants;++variant) {
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME46591
        if(&fixture!=fixtures.data() || variant>=4) continue;
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        if(variant>=4) continue;
#else
#ifdef FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
        if(&fixture!=fixtures.data() || (variant>=4 && (variant<24 || variant>=28))) continue;
#else
        if(&fixture!=fixtures.data() || variant>=4) continue;
#endif
#endif
#endif
        if(!validVariant(fixture,variant)) continue;
        require(commands.ready()==S_OK,"literal resources only reused after retirement");
        const auto data=vertices(fixture,variant,true); void* mapped=nullptr; const D3D12_RANGE empty={0,0};
        require(SUCCEEDED(upload->Map(0,&empty,&mapped)),"literal upload map"); std::memcpy(mapped,data.data(),sizeof(data)); upload->Unmap(0,nullptr);
        WaterSparseReadback readback; require(SUCCEEDED(readback.create(device.Get(),sparsePoints)),"literal sparse readback fresh owner");
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
        WaterSparseReadback planeBasisReadback;NativeWaterVertexOutputBuffer basisEmitted;
        if(exportVertexPlanes){require(SUCCEEDED(planeBasisReadback.create(device.Get(),4)),"bounded four-corner basis readback");
            require(SUCCEEDED(basisEmitted.create(device.Get(),3)),"fresh same-VS basis SO owner");}
#endif
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        WaterSparseReadback commonReadback;
        require(SUCCEEDED(commonReadback.create(device.Get(),8)),"bounded common gradient quad owner");
#endif
#ifdef FIREDODO_WATER_QUAD_REPHASE_46591
        WaterSparseReadback rephaseReadback;
        require(SUCCEEDED(rephaseReadback.create(device.Get(),2)),"bounded private rephase owner");
#endif
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
        WaterSparseReadback normalReadback;require(SUCCEEDED(normalReadback.create(device.Get(),2)),"same-pass bounded normal owner");
#endif
        const bool geometry=variant>=commonVariants; const unsigned geometryStage=geometry?variant/4-9:0;
        require(SUCCEEDED(commands.begin(geometry?geometryPipeline[geometryStage].Get():pipeline.Get())),"literal begin"); auto* list=commands.list();
        list->SetGraphicsRootSignature(root.Get()); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->IASetVertexBuffers(0,1,&vb);
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
        ID3D12DescriptorHeap* boundHeaps[]={mipHeap.Get()}; list->SetDescriptorHeaps(1,boundHeaps);
        list->SetGraphicsRootDescriptorTable(1,mipHeap->GetGPUDescriptorHandleForHeapStart());
#ifdef FIREDODO_WATER_FOOTPRINT_46591
        list->SetGraphicsRoot32BitConstants(2,24,footprintGradients46591[0].data(),0);
#endif
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        const auto commonCoefficients=commonPlane(data); list->SetGraphicsRoot32BitConstants(2,32,commonCoefficients.gpu.data(),0);
#endif
#endif
        const unsigned selected=effectiveSetup(data,variant,true);
        list->SetGraphicsRoot32BitConstant(0,selected,1);
        if(variant/4==8) std::cout<<"WaterLiteralPrimitiveGate region="<<fixture.region<<" combination="<<variant%4
            <<" api=D3D12 selectedSetup="<<selected<<" vertices=3 fixtureTagUsedForDecision=0"<<std::endl;
        list->RSSetViewports(1,&viewport);
        const LONG row=LONG(nativeRasterHeight-1-fixture.y); const D3D12_RECT pixel={LONG(fixture.x),row,LONG(fixture.x+1),row+1}; list->RSSetScissorRects(1,&pixel);
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        for(unsigned plane=0;plane<5;++plane) {
            list->ClearRenderTargetView(rtv,clear,1,&pixel); list->SetGraphicsRoot32BitConstant(0,plane,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&barrier);
            require(SUCCEEDED(readback.record(list,target.Get(),0,plane,fixture.x,fixture.y)),"literal one-pixel native export");
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); list->ResourceBarrier(1,&barrier);
        }
        const LONG qx=LONG(fixture.x&~1u),qy=row&~1L; const D3D12_RECT quad={qx,qy,qx+2,qy+2};
        list->RSSetScissorRects(1,&quad);
        for(unsigned plane=0;plane<derivativePlanes;++plane) {
            list->ClearRenderTargetView(rtv,clear,1,&quad); list->SetGraphicsRoot32BitConstant(0,7+plane,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER derivativeBarrier{}; derivativeBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            derivativeBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&derivativeBarrier);
            require(SUCCEEDED(readback.record(list,target.Get(),7+plane/3,plane%3,fixture.x,fixture.y)),"native derivative export from aligned full quad");
            std::swap(derivativeBarrier.Transition.StateBefore,derivativeBarrier.Transition.StateAfter); list->ResourceBarrier(1,&derivativeBarrier);
        }
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
        for(unsigned plane=0;plane<9;++plane) {
            list->ClearRenderTargetView(rtv,clear,1,&quad); list->SetGraphicsRoot32BitConstant(0,16+plane,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER sampleBarrier{}; sampleBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            sampleBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&sampleBarrier);
            require(SUCCEEDED(readback.record(list,target.Get(),15+plane/5,plane%5,fixture.x,fixture.y)),"native synthetic mip query/shared-gradient copy");
            std::swap(sampleBarrier.Transition.StateBefore,sampleBarrier.Transition.StateAfter); list->ResourceBarrier(1,&sampleBarrier);
        }
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        for(unsigned plane=0;plane<8;++plane) {
            list->ClearRenderTargetView(rtv,clear,1,&quad); list->SetGraphicsRoot32BitConstant(0,19+plane,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&barrier);
            for(unsigned corner=0;corner<4;++corner)
                require(SUCCEEDED(commonReadback.record(list,target.Get(),2*corner+plane/5,plane%5,
                    (fixture.x&~1u)+(corner&1u),(fixture.y&~1u)+corner/2)),"common gradient full quad export");
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); list->ResourceBarrier(1,&barrier);
        }
#endif
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
        for(unsigned plane=0;plane<9;++plane){
            list->ClearRenderTargetView(rtv,clear,1,&quad);list->SetGraphicsRoot32BitConstant(0,31+plane,0);list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);
            require(SUCCEEDED(normalReadback.record(list,target.Get(),plane/5,plane%5,fixture.x,fixture.y)),"same-pass native normal export");
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);
        }
#endif
#ifdef FIREDODO_WATER_QUAD_REPHASE_46591
        for(unsigned plane=0;plane<6;++plane) {
            list->ClearRenderTargetView(rtv,clear,1,&quad); list->SetGraphicsRoot32BitConstant(0,25+plane,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&barrier);
            require(SUCCEEDED(rephaseReadback.record(list,target.Get(),plane/5,plane%5,fixture.x,fixture.y)),"native rephase gradient/sample export");
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); list->ResourceBarrier(1,&barrier);
        }
#endif
        for(unsigned plane=0;plane<5;++plane) {
            list->ClearRenderTargetView(rtv,clear,1,&quad); list->SetGraphicsRoot32BitConstant(0,plane,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER quadBarrier{}; quadBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            quadBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&quadBarrier);
            for(unsigned corner=0;corner<4;++corner) {
                const unsigned x=(fixture.x&~1u)+(corner&1u),y=(fixture.y&~1u)+(corner/2);
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME46591
                // Odd-height capture: top-left hardware quad is a different
                // logical bottom-left row pair. Never read outside its scissor.
                const unsigned actualY=nativeRasterHeight-1-unsigned(qy+1)+corner/2;
                (void)y;
                require(SUCCEEDED(readback.record(list,target.Get(),10+corner,plane,x,actualY)),"native odd-height hardware quad export");
#else
                require(SUCCEEDED(readback.record(list,target.Get(),10+corner,plane,x,y)),"native full aligned quad pixel export");
#endif
            }
            std::swap(quadBarrier.Transition.StateBefore,quadBarrier.Transition.StateAfter); list->ResourceBarrier(1,&quadBarrier);
        }
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
        if(exportVertexPlanes){
            list->ClearRenderTargetView(rtv,clear,1,&quad);list->SetGraphicsRoot32BitConstant(0,5,0);list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER basisBarrier{};basisBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            basisBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&basisBarrier);
            for(unsigned corner=0;corner<4;++corner) require(SUCCEEDED(planeBasisReadback.record(list,target.Get(),corner,0,
                (fixture.x&~1u)+(corner&1u),(fixture.y&~1u)+corner/2)),"four-corner raw basis export");
            std::swap(basisBarrier.Transition.StateBefore,basisBarrier.Transition.StateAfter);list->ResourceBarrier(1,&basisBarrier);
        }
#endif
        const D3D12_RECT selectedCapturePixel={LONG(capturedPixelX),LONG(nativeRasterHeight-1-capturedPixelY),
            LONG(capturedPixelX+1),LONG(nativeRasterHeight-capturedPixelY)};
        list->RSSetScissorRects(1,&selectedCapturePixel);
        for(unsigned plane=0;plane<5;++plane) {
            list->ClearRenderTargetView(rtv,clear,1,&selectedCapturePixel); list->SetGraphicsRoot32BitConstant(0,plane,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER selectedBarrier{}; selectedBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            selectedBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&selectedBarrier);
            require(SUCCEEDED(readback.record(list,target.Get(),14,plane,capturedPixelX,capturedPixelY)),"capture-selected coverage diagnostic, not agreement");
            std::swap(selectedBarrier.Transition.StateBefore,selectedBarrier.Transition.StateAfter); list->ResourceBarrier(1,&selectedBarrier);
        }
#endif
        list->RSSetScissorRects(1,&pixel);
        if(&fixture==fixtures.data() && variant==0) {
            list->ClearRenderTargetView(rtv,clear,1,&pixel); list->SetGraphicsRoot32BitConstant(0,6,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER tieBarrier{}; tieBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            tieBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&tieBarrier);
            require(SUCCEEDED(readback.record(list,target.Get(),1,0,fixture.x,fixture.y)),"native runtime round tie export");
            std::swap(tieBarrier.Transition.StateBefore,tieBarrier.Transition.StateAfter); list->ResourceBarrier(1,&tieBarrier);
        }
        for(unsigned point=0;point<3;++point) {
            const int sx=int(fixture.x)+(point==1?fixture.basisDx:0),sy=int(fixture.y)+(point==2?fixture.basisDy:0);
            require(sx>=0 && sy>=0 && sx<int(width) && sy<int(height),"bounded literal basis point");
            const unsigned x=unsigned(sx),y=unsigned(sy);
            const LONG basisRow=LONG(nativeRasterHeight-1-y); const D3D12_RECT sample={LONG(x),basisRow,LONG(x+1),basisRow+1};
            list->RSSetScissorRects(1,&sample); list->ClearRenderTargetView(rtv,clear,1,&sample);
            list->SetGraphicsRoot32BitConstant(0,5,0); list->DrawInstanced(3,1,0,0);
            D3D12_RESOURCE_BARRIER basisBarrier{}; basisBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            basisBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&basisBarrier);
            require(SUCCEEDED(readback.record(list,target.Get(),point+2,0,x,y)),"literal neighbor basis export");
            std::swap(basisBarrier.Transition.StateBefore,basisBarrier.Transition.StateAfter); list->ResourceBarrier(1,&basisBarrier);
            if(point>0) {
                for(unsigned plane=0;plane<5;++plane) {
                    list->ClearRenderTargetView(rtv,clear,1,&sample); list->SetGraphicsRoot32BitConstant(0,plane,0); list->DrawInstanced(3,1,0,0);
                    D3D12_RESOURCE_BARRIER neighborBarrier{}; neighborBarrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    neighborBarrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&neighborBarrier);
                    require(SUCCEEDED(readback.record(list,target.Get(),point+4,plane,x,y)),"native independent neighbor packet export");
                    std::swap(neighborBarrier.Transition.StateBefore,neighborBarrier.Transition.StateAfter); list->ResourceBarrier(1,&neighborBarrier);
                }
            }
        }
        const unsigned negativeX=fixture.clipped?width-1:0,negativeY=fixture.clipped?height-1:0;
        const LONG negativeRow=LONG(nativeRasterHeight-1-negativeY);
        const D3D12_RECT outside={LONG(negativeX),negativeRow,LONG(negativeX+1),negativeRow+1};
        list->RSSetScissorRects(1,&outside); list->ClearRenderTargetView(rtv,clear,1,&outside);
        list->SetGraphicsRoot32BitConstant(0,4,0); list->DrawInstanced(3,1,0,0);
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE}; list->ResourceBarrier(1,&barrier);
        require(SUCCEEDED(readback.record(list,target.Get(),1,4,negativeX,negativeY)),"literal negative coverage export");
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); list->ResourceBarrier(1,&barrier);
        NativeWaterVertexOutputBuffer emitted;
        require(SUCCEEDED(emitted.create(device.Get(),3)),"literal fresh stream-output owner");
        list->OMSetRenderTargets(0,nullptr,FALSE,nullptr); list->SetPipelineState(geometry?geometryFeedback[geometryStage].Get():feedbackPipeline.Get());
        emitted.begin(list); list->DrawInstanced(3,1,0,0); emitted.end(list);
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
        if(exportVertexPlanes){list->SetPipelineState(planeBasisFeedback.Get());
            basisEmitted.begin(list);list->DrawInstanced(3,1,0,0);basisEmitted.end(list);}
#endif
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"literal complete before readback/resource release");
        Packet packet{}; for(unsigned plane=0;plane<5;++plane) require(SUCCEEDED(readback.copy(0,plane,packet[plane])),"literal retired readback");
        report(fixture,variant,"D3D12",packet);
        result[&fixture-fixtures.data()][variant]=packet;
        auto& detail=nativeDetails[&fixture-fixtures.data()][variant];
#ifdef FIREDODO_WATER_SAME_PASS_NORMAL_46591
        for(unsigned plane=0;plane<9;++plane)require(SUCCEEDED(normalReadback.copy(plane/5,plane%5,detail.normals[plane])),"same-pass retired native normal readback");
#endif
#ifdef FIREDODO_WATER_QUAD_REPHASE_46591
        for(unsigned plane=0;plane<6;++plane) require(SUCCEEDED(rephaseReadback.copy(plane/5,plane%5,detail.rephase[plane])),"retired native rephase readback");
#endif
        for(unsigned plane=0;plane<derivativePlanes;++plane) require(SUCCEEDED(readback.copy(7+plane/3,plane%3,detail.derivative[plane])),"retired native derivative export");
#if defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME34667) || defined(FIREDODO_WATER_FOOTPRINT_46591)
        for(unsigned plane=0;plane<9;++plane) require(SUCCEEDED(readback.copy(15+plane/5,plane%5,detail.mip[plane])),"retired synthetic mip controls");
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
        for(unsigned corner=0;corner<4;++corner) for(unsigned plane=0;plane<8;++plane)
            require(SUCCEEDED(commonReadback.copy(2*corner+plane/5,plane%5,detail.commonQuad[corner][plane])),"retired common gradient quad");
#endif
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
        for(unsigned corner=0;corner<4;++corner) for(unsigned plane=0;plane<5;++plane)
            require(SUCCEEDED(readback.copy(10+corner,plane,detail.quad[corner][plane])),"retired native quad pixel");
#if !defined(FIREDODO_WATER_COMMON_GRADIENT_TEST) && !defined(FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE)
        for(const auto& quadPixel:detail.quad) require(quadPixel[4][3]>0,"native full quad covered, not cleared agreement");
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME46591
        require(detail.quad[(fixture.x&1u)+2*((unsigned(row)&1u)^1u)]==packet,"native odd-height selected pixel exact under hardware quad scissor");
#else
        require(detail.quad[(fixture.x&1u)+2*(fixture.y&1u)]==packet,"native selected pixel exact under full-quad scissor");
#endif
        for(unsigned plane=0;plane<5;++plane) require(SUCCEEDED(readback.copy(14,plane,detail.selectedCapturePixel[plane])),"retired captured selected coverage diagnostic");
#endif
        for(unsigned point=0;point<2;++point) {
            for(unsigned plane=0;plane<5;++plane) require(SUCCEEDED(readback.copy(point+5,plane,detail.neighbor[point][plane])),"retired neighbor packet export");
#ifndef FIREDODO_WATER_LOD_TRIANGLE_THIN_SMALL_CAPTURE
            require(detail.neighbor[point][4][3]>0,"native neighbor packet is covered, not cleared agreement");
#endif
        }
        if(&fixture==fixtures.data() && variant==0) {
            std::array<float,4> ties{}; require(SUCCEEDED(readback.copy(1,0,ties)) &&
                ties==std::array<float,4>{{0,2,0,-2}},"native runtime positive/negative even/odd round ties");
            std::cout<<"WaterLiteralGpuTieOracle api=D3D12 pass=1 source=fragment-pixel-center"<<std::endl;
        }
        Basis basis{};
        for(unsigned point=0;point<3;++point) require(SUCCEEDED(readback.copy(point+2,0,basis[point])),"retired native basis readback");
        const auto inferred=reportBasis(fixture,variant,"D3D12",basis);
        std::array<float,4> uncovered{}; require(SUCCEEDED(readback.copy(1,4,uncovered)) &&
            uncovered==std::array<float,4>{},"literal native uncovered point remains cleared");
        std::vector<NativeWaterVertexOutput> output;
        require(SUCCEEDED(emitted.copy(output)) && output.size()==3,"literal SO count/counter/order admission");
        for(unsigned i=0;i<3;++i) std::memcpy(nativePayload[&fixture-fixtures.data()][variant][i].data(),&output[i],sizeof(output[i]));
#ifdef FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
        if(exportVertexPlanes){
            for(unsigned corner=0;corner<4;++corner) require(SUCCEEDED(planeBasisReadback.copy(corner,0,
                planeNativeBasis[&fixture-fixtures.data()][variant][corner])),"retired raw quad basis");
            std::vector<NativeWaterVertexOutput> companion;
            require(SUCCEEDED(basisEmitted.copy(companion)) && companion.size()==3,"same-VS companion SO count and fence");
            for(unsigned v=0;v<3;++v) std::memcpy(planeNativeBasisPayload[&fixture-fixtures.data()][variant][v].data(),&companion[v],sizeof(companion[v]));
        }
#endif
        if(geometry) {
            const float expected=geometryStage && primitiveInside(data,true)?1.f:0.f;
            for(const auto& vertex:output) require(vertex.littleWave[2]==expected,
                "observed GPU primitive-wide decision agrees at every emitted corner");
            for(const auto& vertex:output) require(vertex.littleWave[3]==1,
                "observed GS input primitive ID has three ordered corners");
            std::cout<<"WaterLiteralGpuPrimitiveGate region="<<fixture.region<<" combination="<<variant%4
                <<" geometryStage="<<geometryStage<<" observedDecision="<<output[0].littleWave[2]
                <<" corners=3 VSBytecodeUnchanged=1 PSBytecodeUnchanged=1 CPUDecisionNotBound=1 hiddenClipVerticesUnobserved=1"<<std::endl;
        }
        for(unsigned i=0;i<3;++i) reportVertex(fixture,variant,"D3D12",i,output[i].clip,inferred[i]);
    }
#ifdef FIREDODO_WATER_UV_PLANE_CONTROL_TEST
    firedodo_uv_plane_test::run(device.Get(),queue.Get(),state);
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
    for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"captured triangle debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl;
            require(false,"captured triangle no D3D12 debug errors");
        }
    }
    return result; // No mixed-stage matrix was executed in this focused run.
#endif
    // One indexed draw contains BOTH classes. Fixed cyclic index remapping and
    // both primitive orders check actual GPU decisions/order without CPU splits.
    const std::array<std::uint32_t,6> indices{{2,0,1,5,3,4}};
    Com<ID3D12Resource> indexUpload; auto indexDesc=buffer; indexDesc.Width=sizeof(indices);
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&indexDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&indexUpload))),"literal batch index upload");
    void* indexMapped=nullptr; const D3D12_RANGE emptyIndex={0,0};
    require(SUCCEEDED(indexUpload->Map(0,&emptyIndex,&indexMapped)),"batch index map");
    std::memcpy(indexMapped,indices.data(),sizeof(indices)); indexUpload->Unmap(0,nullptr);
    const D3D12_INDEX_BUFFER_VIEW ib={indexUpload->GetGPUVirtualAddress(),sizeof(indices),DXGI_FORMAT_R32_UINT};
    unsigned batchCases=0;
    for(unsigned c=0;c<4;++c) for(unsigned stage=0;stage<2;++stage) for(bool reverse:{false,true}) {
        require(commands.ready()==S_OK,"mixed batch uploads reused only after retirement");
        const std::array<unsigned,2> selected{{reverse?5u:0u,reverse?0u:5u}};
        std::array<Vertex,6> data{};
        for(unsigned p=0;p<2;++p) {
            const auto triangle=vertices(fixtures[selected[p]],c,true);
            std::copy(triangle.begin(),triangle.end(),data.begin()+3*p);
        }
        void* mapped=nullptr; const D3D12_RANGE empty={0,0};
        require(SUCCEEDED(upload->Map(0,&empty,&mapped)),"batch vertex map");
        std::memcpy(mapped,data.data(),sizeof(data)); upload->Unmap(0,nullptr);
        NativeWaterVertexOutputBuffer emitted; require(SUCCEEDED(emitted.create(device.Get(),6)),"batch fresh bounded SO owner");
        require(SUCCEEDED(commands.begin(geometryFeedback[stage].Get())),"mixed indexed GS batch begin");
        auto* list=commands.list(); list->SetGraphicsRootSignature(root.Get());
        list->SetGraphicsRoot32BitConstant(0,0,0); list->SetGraphicsRoot32BitConstant(0,0,1);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->IASetVertexBuffers(0,1,&vb);
        list->IASetIndexBuffer(&ib); list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
        emitted.begin(list); list->DrawIndexedInstanced(6,1,0,0,0); emitted.end(list);
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"mixed batch retired before all reads/releases");
        std::vector<NativeWaterVertexOutput> output;
        require(SUCCEEDED(emitted.copy(output)) && output.size()==6,"batch exact two-primitive count/counter/query");
        for(unsigned p=0;p<2;++p) for(unsigned corner=0;corner<3;++corner) {
            std::array<float,13> observed{};
            std::memcpy(observed.data(),&output[3*p+corner],sizeof(output[0]));
            const unsigned sourceCorner=indices[3*p+corner]-3*p;
            require(sourceCorner<3,"bounded remapped index corner");
            const auto& reference=nativePayload[selected[p]][36+4*stage+c][sourceCorner];
            require(std::equal(observed.begin(),observed.begin()+12,reference.begin()),
                "mixed batch exact ordered clip/linear payload/gate matches independent single-primitive stage control");
            require(observed[12]==float(p+1),"mixed batch GPU primitive IDs follow index order at all three corners");
        }
        ++batchCases;
        std::cout<<"WaterLiteralGpuMixedBatch combination="<<c<<" geometryStage="<<stage<<" reversed="<<reverse
            <<" indexedDraws=1 emittedPrimitives=2 emittedCorners=6 exactOrderedPayload=1 GPUPrimitiveIdsObserved=1"
            <<" CPUDecisionNotBound=1 CPUPrimitiveDrawSplits=0 rasterOwnershipUnobserved=1 performanceUnmeasured=1"<<std::endl;
    }
    require(batchCases==16,"complete mixed indexed batch matrix");
    std::cout<<"[PASS] Native GPU mixed indexed batches: 16 one-draw controls, both primitive classes/orders, cyclic indices, exact SO clip/payload/decision/order; pixel ownership and performance NOT certified"<<std::endl;
    return result;
}
static void compareCandidate(const Fixture& fixture,unsigned setup,unsigned combination,const char* relation,
    const Packet& candidate,const Packet& original)
{
    double uvDelta=0,numeratorDelta=0; unsigned exactUV=0;
    for(unsigned c=0;c<6;++c) {
        const float uv=c<4?candidate[0][c]:candidate[1][c-4];
        const float reference=c<4?original[0][c]:original[1][c-4];
        if(uv==reference) ++exactUV;
        uvDelta=std::max(uvDelta,std::abs(double(uv)-reference));
        numeratorDelta=std::max(numeratorDelta,std::abs(double(c<4?candidate[2][c]:candidate[3][c-4])-
            double(c<4?original[2][c]:original[3][c-4])));
    }
    std::cout<<"WaterLiteralCompensation region="<<fixture.region<<" setup="<<setup<<" combination="<<combination
        <<" relation="<<relation<<" exactUV="<<exactUV<<" of=6 maxUVDelta="<<uvDelta
        <<" maxNumeratorDelta="<<numeratorDelta<<" denominatorDelta="<<double(candidate[1][2])-original[1][2]
        <<" hardwareReciprocalDelta="<<double(candidate[1][3])-original[1][3]
        <<" depthDelta="<<double(candidate[4][2])-original[4][2]
        <<" productionCandidateAccepted=0 clippedInput="<<fixture.clipped
        <<" derivativesObserved=1 hiddenClipVerticesUnobserved=1 fullWaterParityCertified=0"<<std::endl;
}
static double uvDistance(const Packet& a,const Packet& b)
{
    double result=0;
    for(unsigned c=0;c<6;++c) result=std::max(result,std::abs(double(c<4?a[0][c]:a[1][c-4])-
        double(c<4?b[0][c]:b[1][c-4])));
    return result;
}
static void compareDetail(const Fixture& fixture,unsigned combination,const char* relation,const Detail& a,const Detail& b)
{
    for(const auto* detail:{&a,&b}) for(const auto& neighbor:detail->neighbor) for(const auto& plane:neighbor)
        for(float value:plane) require(std::isfinite(value),"finite independently covered neighbor packet");
    double delta=0,fineDelta=0; unsigned exact=0,fineExact=0;
    for(unsigned p=0;p<6;++p) for(unsigned c=0;c<4;++c) {
        require(std::isfinite(a.derivative[p][c]) && std::isfinite(b.derivative[p][c]),"finite observed hardware derivatives");
        const double difference=std::abs(double(a.derivative[p][c])-b.derivative[p][c]);
        if(p<3) { if(a.derivative[p][c]==b.derivative[p][c]) ++exact; delta=std::max(delta,difference); }
        else { if(a.derivative[p][c]==b.derivative[p][c]) ++fineExact; fineDelta=std::max(fineDelta,difference); }
    }
    std::cout<<"WaterLiteralDetail region="<<fixture.region<<" combination="<<combination<<" relation="<<relation
        <<" exactDerivatives="<<exact<<" of=12 maxDerivativeDelta="<<delta
        <<" exactFineDerivatives="<<fineExact<<" ofFine=12 maxFineDerivativeDelta="<<fineDelta
        <<" exactNeighborPackets="<<(unsigned(a.neighbor[0]==b.neighbor[0])+unsigned(a.neighbor[1]==b.neighbor[1]))
        <<" ofNeighbors=2 maxNeighborUVDelta="<<std::max(uvDistance(a.neighbor[0],b.neighbor[0]),uvDistance(a.neighbor[1],b.neighbor[1]))
        <<" derivativeYRemapped=1 uniformModeFullAlignedQuad=1 fullWaterParityCertified=0"<<std::endl;
}
static void run(Api& api) {
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
    fixtures[7]=fixtures[0]; // Preserve all seven historical frame17224 triangles.
#endif
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
    {
    // Test-only captured vertex clone/SO values, never fitted to a fragment.
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
    // Actual private fragment owner23098/draw8/local58 agrees across APIs.
    // Keep the original selected pixel, including its hardware XY clipping.
    fixtures[0]={-2,3526,1255,{{
        {{{22.2806587f,-1.51239777f,20.4328003f,20.6287842f}},{{22.2806587f,-1.51239777f,20.5307922f,20.6287842f}},{{-0.080644905567169189f,3.6856141090393066f,-32.289096832275391f,105.83612823486328f,-2.6465880870819092f,22.992027282714844f}},{{-0.080644905567169189f,3.6856141090393066f,-32.289096832275391f,105.83612823486328f,-2.6465880870819092f,22.992027282714844f}}},
        {{{39.2605438f,18.165947f,43.5137939f,43.7052612f}},{{39.2605438f,18.165947f,43.6095276f,43.7052612f}},{{0.013024524785578251f,2.4056141376495361f,-31.235317230224609f,77.0361328125f,-2.4124143123626709f,16.592025756835938f}},{{0.013024524785578251f,2.4056141376495361f,-31.235317230224609f,77.0361328125f,-2.4124143123626709f,16.592025756835938f}}},
        {{{-0.661876678f,13.0516434f,37.515152f,37.7077942f}},{{-0.661876678f,13.0516434f,37.6114807f,37.7077942f}},{{1.252949595451355f,3.6856141090393066f,-17.286161422729492f,105.83612823486328f,0.68739837408065796f,22.992027282714844f}},{{1.252949595451355f,3.6856141090393066f,-17.286161422729492f,105.83612823486328f,0.68739837408065796f,22.992027282714844f}}}
    }},4,1,true};
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME37938)
    // Captured point708,1629 is retained as a separate coverage observation.
    // This a-priori two-row interior control is NOT a replacement observation
    // of its UV/normal/LOD/color. Never fit or perturb any captured vertex.
    fixtures[0]={12,708,1631,{{
        {{{-92.9083252f,72.6438446f,116.040604f,116.217926f}},{{-92.9083252f,72.6438446f,116.129265f,116.217926f}},{{6.3882641792297363f,3.6794881820678711f,40.352104187011719f,105.79613494873047f,13.515243530273438f,22.980888366699219f}},{{6.3882641792297363f,3.6794881820678711f,40.352104187011719f,105.79613494873047f,13.515243530273438f,22.980888366699219f}}},
        {{{-75.0899811f,91.5067749f,138.546692f,138.719635f}},{{-75.0899811f,91.5067673f,138.633163f,138.719635f}},{{6.48193359375f,2.3994884490966797f,41.405887603759766f,76.996147155761719f,13.749417304992676f,16.580888748168945f}},{{6.48193359375f,2.3994879722595215f,41.405887603759766f,76.996139526367188f,13.749417304992676f,16.580886840820312f}}},
        {{{-115.205933f,87.7174835f,134.025543f,134.199371f}},{{-115.205933f,87.7174835f,134.112457f,134.199371f}},{{7.6146697998046875f,3.6794881820678711f,54.149169921875f,105.79613494873047f,16.581256866455078f,22.980888366699219f}},{{7.6146697998046875f,3.6794881820678711f,54.149169921875f,105.79613494873047f,16.581256866455078f,22.980888366699219f}}}
    }}};
#else
    fixtures[0]={9,1713,1477,{{
        {{{18.6656952f,27.2709045f,62.2685623f,62.4563751f}},{{18.6656933f,27.2709045f,62.3624649f,62.4563751f}},{{1.8375406265258789f,2.2092456817626953f,-15.005711555480957f,75.75421142578125f,1.8141571283340454f,16.234992980957031f}},{{1.8375406265258789f,2.2092456817626953f,-15.005711555480957f,75.75421142578125f,1.8141571283340454f,16.234992980957031f}}},
        {{{-2.29980469f,42.9134369f,82.0194702f,82.2034302f}},{{-2.29980469f,42.9134369f,82.1114426f,82.2034302f}},{{2.8218593597412109f,2.2092456817626953f,-3.932126522064209f,75.75421142578125f,4.2749538421630859f,16.234992980957031f}},{{2.8218593597412109f,2.2092456817626953f,-3.932126522064209f,75.75421142578125f,4.2749538421630859f,16.234992980957031f}}},
        {{{-21.6679306f,25.9807892f,60.6396179f,60.8277435f}},{{-21.6679306f,25.9807892f,60.7336807f,60.8277435f}},{{2.7281897068023682f,3.4892454147338867f,-4.9859094619750977f,104.55420684814453f,4.0407800674438477f,22.634992599487305f}},{{2.7281897068023682f,3.4892454147338867f,-4.9859094619750977f,104.55420684814453f,4.0407800674438477f,22.634992599487305f}}}
    }}};
#endif
    require(height%2==0,"captured even-height cross-API derivative quad alignment");
    std::cout<<"WaterLodTriangleGLAdapter "<<glGetString(GL_RENDERER)<<std::endl;
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
    // Retain the older harness assertions, but emit only this suite's own records.
    // Failures remain visible on stderr; no partial logs are archived as complete.
    std::ostringstream auxiliary;
    auto* previousOutput=std::cout.rdbuf(auxiliary.rdbuf());
#endif
    const auto gl=runGL(api),native=runNative();
#ifdef FIREDODO_WATER_COMMON_GRADIENT_TEST
    std::cout.rdbuf(previousOutput);
    commonReport(gl,native);
    return;
#endif
    const auto print=[](const char* name,const std::array<float,4>& value) {
        std::cout<<' '<<name<<'=';
        for(unsigned c=0;c<4;++c) std::cout<<(c?",":"")<<value[c];
    };
    for(unsigned combination=0;combination<4;++combination) {
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
        const auto& gs=glDetails[0][combination].selectedCapturePixel;
        const auto& ns=nativeDetails[0][combination].selectedCapturePixel;
        for(bool nativeAPI:{false,true}) {
            const auto uploaded=vertices(fixtures[0],combination,nativeAPI);
            const auto& clips=nativeAPI?nativeClips[0][combination]:glClips[0][combination];
            for(unsigned corner=0;corner<3;++corner)
                require(clips[corner]==uploaded[corner].clip,"literal VS leaves captured uploaded clip exact");
        }
        for(const auto* selected:{&gs,&ns}) for(const auto& plane:*selected) for(float component:plane)
            require(std::isfinite(component),"finite selected coverage observations");
        const bool glCovered=gs[4][3]>0,nativeCovered=ns[4][3]>0;
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
        require(glCovered && nativeCovered && gs==gl[0][combination] && ns==native[0][combination],
            "original selected pixel covered and unchanged under full quad in both APIs");
        std::cout<<"WaterLodTriangleSelectedCoverage frame="<<capturedLodFrame<<" combination="<<combination
            <<" pixel=3526,1255 glCovered="<<glCovered<<" nativeCovered="<<nativeCovered
            <<" bothCovered=1 selectedDerivativeMeasured=1 capturedVerticesUnchanged=1 emittedClipsExact=1"
            <<" actualPrivateOwner=23098 draw=8 local=58 originalGLVertexValuesUnobserved=1"
            <<" originalNativeRasterPSOUnobserved=1 productionAccepted=0"<<std::endl;
#else
        std::cout<<"WaterLodTriangleSelectedCoverage frame="<<capturedLodFrame<<" combination="<<combination
            <<" pixel=708,1629 glCovered="<<glCovered<<" nativeCovered="<<nativeCovered
            <<" bothCovered="<<(glCovered && nativeCovered)<<" selectedDerivativeMeasured=0"
            <<" separateInteriorPixel=708,1631 capturedVerticesUnchanged=1 emittedClipsExact=1 failedCoverageIsNotAgreement=1"
            <<" originalGLVertexValuesUnobserved=1 originalNativeRasterPSOUnobserved=1 productionAccepted=0"<<std::endl;
#endif
        print("glSelectedUV",gs[0]);print("nativeSelectedUV",ns[0]);std::cout<<std::endl;
#endif
        compareDetail(fixtures[0],combination,"captured-same-input",nativeDetails[0][combination],glDetails[0][combination]);
        for(unsigned wave=0;wave<3;++wave) {
            const auto derivatives=[&](const Detail& d,unsigned base) {
                const unsigned pair=wave==1?2:0;
                return wave==2?d.derivative[base+2]:std::array<float,4>{{
                    d.derivative[base][pair],d.derivative[base][pair+1],
                    d.derivative[base+1][pair],d.derivative[base+1][pair+1]}};
            };
            const auto gd=derivatives(glDetails[0][combination],0),nd=derivatives(nativeDetails[0][combination],0);
            const auto gf=derivatives(glDetails[0][combination],3),nf=derivatives(nativeDetails[0][combination],3);
            std::cout<<std::setprecision(17)<<"WaterLodTriangleDerivative frame="<<capturedLodFrame<<" combination="<<combination<<" wave="<<wave;
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
    #ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
            std::cout<<" pixel=3526,1255 selectedCapturePixel=1";
    #else
            std::cout<<" pixel=708,1631 selectedCapturePixel=0";
    #endif
#endif
            print("glDefault",gd); print("nativeDefault",nd); print("glFine",gf); print("nativeFine",nf);
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
            const auto gc=derivatives(glDetails[0][combination],6),nc=derivatives(nativeDetails[0][combination],6);
            print("glCoarse",gc); print("nativeCoarse",nc);
            std::cout<<" glDefaultEqualsCoarse="<<(gd==gc)<<" nativeDefaultEqualsCoarse="<<(nd==nc)
                <<" glDefaultEqualsFine="<<(gd==gf)<<" nativeDefaultEqualsFine="<<(nd==nf);
#endif
            std::cout<<" exactFine="<<(gf==nf)<<" exactDefault="<<(gd==nd)
                <<" derivativeOrigin=bottom-left originalShaderUnobserved=1 productionAccepted=0"<<std::endl;
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
            const auto& glMip=glDetails[0][combination].mip;
            const auto& nativeMip=nativeDetails[0][combination].mip;
            for(const auto* value:{&glMip[wave],&nativeMip[wave]}) for(float component:*value)
                require(std::isfinite(component),"finite synthetic own-gradient query/sample controls");
            std::cout<<"WaterLodTriangleMipQuery frame=34667 combination="<<combination<<" wave="<<wave<<" pixel=3526,1255";
            print("glClampedUnclampedImplicitFineLod",glMip[wave]);
            print("nativeClampedUnclampedImplicitFineLod",nativeMip[wave]);
            std::cout<<" syntheticConstantDyadicMips=1 textureExtent=256,256 levels=9 format=RGBA32F"
                <<" originalNormalTextureNotReplayed=1 productionAccepted=0"<<std::endl;
            for(unsigned gradientSource=0;gradientSource<2;++gradientSource) {
                const auto& g=glMip[3+3*gradientSource+wave]; const auto& n=nativeMip[3+3*gradientSource+wave];
                for(const auto* value:{&g,&n}) {
                    for(float component:*value) require(std::isfinite(component),"finite shared literal gradient samples");
                    require((*value)[0]>=0 && (*value)[0]<=1 && (*value)[1]==0 && (*value)[2]==0 && (*value)[3]==1,
                        "shared gradient samples have original synthetic mip channels and alpha");
                }
                std::cout<<"WaterLodTriangleSharedGradient frame=34667 combination="<<combination<<" wave="<<wave
                    <<" source="<<(gradientSource?"native":"GL")<<" pixel=3526,1255";
                print("glRGBA",g);print("nativeRGBA",n);
                std::cout<<" exactSharedGradientRGBA="<<(g==n)<<" sharedUV=.375,.625 derivativeOrigin=bottom-left"
                    <<" nativeDySignRemapped=1 syntheticConstantDyadicMips=1 originalNormalTextureNotReplayed=1"
                    <<" productionAccepted=0"<<std::endl;
            }
#endif
        }
#ifdef FIREDODO_WATER_LOD_TRIANGLE_CAPTURED_QUAD
        for(unsigned apiIndex=0;apiIndex<2;++apiIndex) {
            const auto& detail=apiIndex?nativeDetails[0][combination]:glDetails[0][combination];
            for(unsigned corner=0;corner<4;++corner) {
                const auto& pixel=detail.quad[corner];
                for(const auto& plane:pixel) for(float component:plane)
                    require(std::isfinite(component),"finite independently covered quad packets");
                std::cout<<"WaterLodTriangleQuad frame="<<capturedLodFrame<<" combination="<<combination
                    <<" api="<<(apiIndex?"D3D12":"GL")<<" corner="<<corner
                    <<" pixel="<<(fixtures[0].x&~1u)+(corner&1u)<<','<<(fixtures[0].y&~1u)+(corner/2)
                    <<" uv=";
                for(unsigned c=0;c<6;++c) std::cout<<(c?",":"")<<(c<4?pixel[0][c]:pixel[1][c-4]);
                std::cout<<" covered=1 sameInteriorPixelExact=1 originalShaderUnobserved=1 productionAccepted=0"<<std::endl;
            }
            for(unsigned wave=0;wave<3;++wave) {
                const auto value=[&](unsigned corner,unsigned component) {
                    return wave==2?detail.quad[corner][1][component]:detail.quad[corner][0][2*wave+component];
                };
                const unsigned selectedRow=fixtures[0].y&1u,selectedColumn=fixtures[0].x&1u;
                // Rows use GL bottom-left throughout. D3D coarse top row is GL row1.
                const unsigned coarseRow=apiIndex?1u:0u;
                std::array<float,4> quadFine{},quadCoarse{};
                for(unsigned c=0;c<2;++c) {
                    quadFine[c]=value(2*selectedRow+1,c)-value(2*selectedRow,c);
                    quadFine[c+2]=value(2+selectedColumn,c)-value(selectedColumn,c);
                    quadCoarse[c]=value(2*coarseRow+1,c)-value(2*coarseRow,c);
                    quadCoarse[c+2]=value(2,c)-value(0,c);
                }
                const auto measured=[&](unsigned base) {
                    const unsigned pair=wave==1?2:0;
                    return wave==2?detail.derivative[base+2]:std::array<float,4>{{
                        detail.derivative[base][pair],detail.derivative[base][pair+1],
                        detail.derivative[base+1][pair],detail.derivative[base+1][pair+1]}};
                };
                const auto error=[](const auto& a,const auto& b) {
                    double maximum=0;
                    for(unsigned c=0;c<4;++c) maximum=std::max(maximum,std::abs(double(a[c])-b[c]));
                    return maximum;
                };
                std::cout<<"WaterLodTriangleQuadDerivative frame="<<capturedLodFrame<<" combination="<<combination
                    <<" api="<<(apiIndex?"D3D12":"GL")<<" wave="<<wave
                    <<" selectedBottomLeftRow="<<selectedRow<<" coarseBottomLeftRow="<<coarseRow;
                print("quadFine",quadFine);print("quadCoarse",quadCoarse);
                std::cout<<" measuredFineVsQuad="<<error(measured(3),quadFine)
                    <<" measuredCoarseVsOwnRowQuad="<<error(measured(6),quadCoarse)
                    <<" measuredDefaultVsFineQuad="<<error(measured(0),quadFine)
                    <<" coveredPixels=4 quadPixelStorageNotDerivativeOracle=1 productionAccepted=0"<<std::endl;
            }
        }
#endif
        std::cout<<"WaterLodTriangleUV frame="<<capturedLodFrame<<" combination="<<combination
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
            <<" pixel=3526,1255 selectedCapturePixel=1"
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME37938)
            <<" pixel=708,1631 selectedCapturePixel=0"
#endif
            <<" maxUvDelta="<<uvDistance(gl[0][combination],native[0][combination])
            <<" originalShaderUnobserved=1 productionAccepted=0"<<std::endl;
    }
    std::cout<<"[PASS] Captured"<<capturedLodFrame<<" independent same-input triangle: four clip/UV combinations, default/fine derivatives, covered neighbors, actual retirement; no texture or production parity claim"<<std::endl;
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FRAME34667
    std::cout<<"[PASS] Selected3526,1255 covered in both APIs; four complete same-owner clipped quads, no pixel relocation; no D3D12 debug-layer errors"<<std::endl;
#elif defined(FIREDODO_WATER_LOD_TRIANGLE_FRAME37938)
    std::cout<<"[PASS] Selected708,1629 coverage recorded separately; derivatives use interior708,1631 only; no D3D12 debug-layer errors"<<std::endl;
#endif
    return;
    }
#endif
    setupStats={}; fixtureSetupStats={};
    glDetails={}; nativeDetails={};
    glClips={}; nativeClips={};
    nativePayload={};
    require(height%2==0,"GL/native derivative quad alignment requires even fixture height");
    require(std::fegetround()==FE_TONEAREST,"literal CPU hypotheses require round-to-nearest host arithmetic");
    require(even8(1.0/512)==0 && even8(3.0/512)==1.0/128 &&
        even8(-1.0/512)==0 && even8(-3.0/512)==-1.0/128,
        "independent even/odd half-subpixel tie and negative-coordinate oracle");
    std::cout<<"WaterLiteralGLAdapter "<<glGetString(GL_RENDERER)<<std::endl;
    // Primitive admission negatives, independent of fixture tags and GPU goldens.
    for(bool nativeAPI:{false,true}) {
        auto triangle=vertices(fixtures[0],0,nativeAPI);
        require(primitiveInside(triangle,nativeAPI),"interior primitive admitted");
        for(unsigned corner=0;corner<3;++corner) for(unsigned component=0;component<4;++component) {
            for(float bad:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
                auto changed=triangle; changed[corner].clip[component]=bad;
                require(!primitiveInside(changed,nativeAPI),"any nonfinite corner rejects whole primitive");
            }
        }
        for(unsigned corner=0;corner<3;++corner) {
            for(unsigned axis=0;axis<2;++axis) for(float sign:{-1.f,1.f}) for(float extent:{1.f,2.f}) {
                auto changed=triangle; changed[corner].clip[axis]=sign*extent*changed[corner].clip[3];
                require(!primitiveInside(changed,nativeAPI),"any XY boundary or outside corner rejects whole primitive");
            }
            for(float badW:{0.f,-1.f}) {
                auto changed=triangle; changed[corner].clip[3]=badW;
                require(!primitiveInside(changed,nativeAPI),"any nonpositive W rejects whole primitive");
            }
            for(bool farPlane:{false,true}) {
                auto changed=triangle;
                changed[corner].clip[2]=farPlane?changed[corner].clip[3]:(nativeAPI?0:-changed[corner].clip[3]);
                require(!primitiveInside(changed,nativeAPI),"any Z boundary corner rejects whole primitive");
            }
            for(float outsideZ:{-2.f,2.f}) {
                auto changed=triangle; changed[corner].clip[2]=outsideZ*changed[corner].clip[3];
                require(!primitiveInside(changed,nativeAPI),"any outside Z corner rejects whole primitive");
            }
        }
    }
    std::cout<<"[PASS] Primitive admission CPU controls: both depth conventions, each corner, finite interior; NaN/infinity, nonpositive W, exact boundary and outside XY/Z rejected"<<std::endl;
    const auto gl=runGL(api),native=runNative();
    for(unsigned f=0;f<fixtureCount;++f) for(unsigned c=0;c<4;++c) {
        for(bool nativeAPI:{false,true}) {
            const auto data=vertices(fixtures[f],32+c,nativeAPI);
            const unsigned selected=effectiveSetup(data,32+c,nativeAPI);
            require((selected==0)==fixtures[f].clipped,"actual primitive classification agrees with declared clipping evidence");
            const unsigned control=4*selected+c;
            const auto& packets=nativeAPI?native:gl; const auto& details=nativeAPI?nativeDetails:glDetails;
            const auto& emitted=nativeAPI?nativeClips:glClips;
            require(emitted[f][32+c]==emitted[f][control],"whole-primitive gate preserves every selected pre-clipping VS output");
            require(packets[f][32+c]==packets[f][control],"whole-primitive fallback or correction exactly preserves selected center control");
            require(details[f][32+c].derivative==details[f][control].derivative &&
                details[f][32+c].neighbor==details[f][control].neighbor,
                "whole-primitive gate exactly preserves selected derivatives and covered neighbors");
        }
    }
    std::cout<<"[PASS] Whole-primitive test gate: 40 interior corrections and 16 clipped unchanged fallbacks, exact selected pre-clipping outputs/packets/derivatives/neighbors; not a production implementation"<<std::endl;
    unsigned passChanged=0,gpuGateChanged=0;
    for(unsigned f=0;f<fixtureCount;++f) for(unsigned c=0;c<4;++c) {
        const unsigned control=4*effectiveSetup(vertices(fixtures[f],32+c,true),32+c,true)+c;
        for(unsigned stage=0;stage<2;++stage) {
            const unsigned variant=36+4*stage+c,reference=stage?control:c;
            const auto& a=nativeDetails[f][variant]; const auto& b=nativeDetails[f][reference];
            const bool exactClip=nativeClips[f][variant]==nativeClips[f][reference];
            const bool exactPacket=native[f][variant]==native[f][reference];
            const bool exactDetail=a.derivative==b.derivative && a.neighbor==b.neighbor;
            if(!(exactClip && exactPacket && exactDetail)) { if(stage) ++gpuGateChanged; else ++passChanged; }
            std::cout<<"WaterLiteralGpuStageComparison region="<<fixtures[f].region<<" combination="<<c
                <<" geometryStage="<<stage<<" referenceVariant="<<reference<<" exactEmittedClip="<<exactClip
                <<" exactPacket="<<exactPacket<<" exactDetail="<<exactDetail
                <<" fullWaterParityCertified=0"<<std::endl;
            compareCandidate(fixtures[f],9+stage,c,stage?"GPU-gate-vs-CPU-selected-native-control":"GPU-pass-through-vs-original-native",
                native[f][variant],native[f][reference]);
            compareDetail(fixtures[f],c,stage?"GPU-gate-vs-CPU-selected-native-control":"GPU-pass-through-vs-original-native",a,b);
        }
    }
    std::cout<<"WaterLiteralGpuStageAdmission casesPerStage="<<fixtureCount*4<<" passThroughChanged="<<passChanged
        <<" gatedSelectedControlChanged="<<gpuGateChanged<<" controlledStageAccepted="<<(passChanged==0 && gpuGateChanged==0)
        <<" productionAccepted=0 mixedIndexOrderObserved=1 rasterOwnershipUnobserved=1 performanceUnmeasured=1"<<std::endl;
    require(passChanged==0 && gpuGateChanged==0,
        "inserted native stage must preserve every observed pass-through or selected-control field exactly");
    for(unsigned f=0;f<fixtureCount;++f) for(unsigned c=0;c<4;++c) {
        compareDetail(fixtures[f],c,"GL-candidate-vs-original",glDetails[f][24+c],glDetails[f][c]);
        compareDetail(fixtures[f],c,"native-candidate-vs-original-native",nativeDetails[f][24+c],nativeDetails[f][c]);
        compareDetail(fixtures[f],c,"native-original-vs-original-GL",nativeDetails[f][c],glDetails[f][c]);
        compareDetail(fixtures[f],c,"native-candidate-vs-original-GL",nativeDetails[f][24+c],glDetails[f][c]);
    }
    for(unsigned f=0;f<fixtures.size();++f) for(unsigned v=0;v<commonVariants;++v) {
        if(!validVariant(fixtures[f],v)) continue;
        double delta=0;
        for(unsigned c=0;c<6;++c) delta=std::max(delta,std::abs(double(c<4?native[f][v][0][c]:native[f][v][1][c-4])-
            double(c<4?gl[f][v][0][c]:gl[f][v][1][c-4])));
        double numeratorDelta=0;
        for(unsigned c=0;c<6;++c) numeratorDelta=std::max(numeratorDelta,std::abs(double(c<4?native[f][v][2][c]:native[f][v][3][c-4])-
            double(c<4?gl[f][v][2][c]:gl[f][v][3][c-4])));
        std::cout<<"WaterLiteralSameInput region="<<fixtures[f].region<<" variant="<<v<<" setup="<<v/4<<" maxUVDelta="<<delta
            <<" maxNumeratorDelta="<<numeratorDelta
            <<" denominatorDelta="<<double(native[f][v][1][2])-gl[f][v][1][2]<<" parityCertified=0"<<std::endl;
    }
    for(unsigned f=0;f<fixtureCount;++f) for(unsigned setup=6;setup<=7;++setup) {
        if(!validVariant(fixtures[f],4*setup)) continue;
        for(unsigned combination=0;combination<4;++combination) {
            const unsigned variant=4*setup+combination;
            compareCandidate(fixtures[f],setup,combination,"GL-compensated-vs-original-same-input",gl[f][variant],gl[f][combination]);
            compareCandidate(fixtures[f],setup,combination,"native-compensated-vs-original-GL-same-input",native[f][variant],gl[f][combination]);
        }
        compareCandidate(fixtures[f],setup,1,"native-own-input-vs-original-GL-own-input",native[f][4*setup+1],gl[f][0]);
        compareCandidate(fixtures[f],setup,1,"native-own-input-vs-original-native-own-input",native[f][4*setup+1],native[f][1]);
    }
    for(unsigned f=0;f<unclippedCount;++f) {
        for(unsigned combination=0;combination<4;++combination) {
            // Same-run self-consistency assertions, not toleranced GPU goldens.
            // The W-preserving candidate must not alter any observed GL field.
            require(gl[f][24+combination]==gl[f][combination],
                "W-preserving viewport candidate leaves every original GL packet field exact");
            require(glDetails[f][24+combination].derivative==glDetails[f][combination].derivative &&
                glDetails[f][24+combination].neighbor==glDetails[f][combination].neighbor,
                "original unclipped GL derivatives and neighbor packets remain exact");
            if(f>=2) require(native[f][24+combination]==native[f][combination],
                "W-preserving viewport candidate leaves every non-target native packet field exact");
            if(f>=2) require(nativeDetails[f][24+combination].derivative==nativeDetails[f][combination].derivative &&
                nativeDetails[f][24+combination].neighbor==nativeDetails[f][combination].neighbor,
                "non-target unclipped native derivatives and neighbor packets remain exact");
            require(uvDistance(native[f][24+combination],gl[f][combination])<=
                uvDistance(native[f][combination],gl[f][combination]),
                "W-preserving candidate must not increase same-input UV error");
        }
        require(uvDistance(native[f][25],gl[f][0])<=uvDistance(native[f][1],gl[f][0]),
            "W-preserving candidate must not increase own-input UV error");
    }
    std::cout<<"[PASS] W-preserving viewport candidate: original GL packet exact at all 20 cases; non-target native packet exact at all 12 cases; original-frame UV error never increased; NOT full water parity"<<std::endl;
    unsigned clippedGLChanged=0,clippedNativeChanged=0,clippedDetailsChanged=0;
    for(unsigned f=unclippedCount;f<fixtureCount;++f) for(unsigned c=0;c<4;++c) {
        require(fixtures[f].clipped,"clipped evidence excluded from unclipped acceptance population");
        if(gl[f][24+c]!=gl[f][c]) ++clippedGLChanged;
        if(native[f][24+c]!=native[f][c]) ++clippedNativeChanged;
        for(const auto* details:{&glDetails,&nativeDetails}) {
            const auto& a=(*details)[f][24+c]; const auto& b=(*details)[f][c];
            if(a.derivative!=b.derivative || a.neighbor!=b.neighbor) ++clippedDetailsChanged;
        }
    }
    // Reporting a preservation failure is a successful diagnostic, NOT a
    // successful candidate. Never promote this general transform from PASS.
    std::cout<<"WaterLiteralClippedCandidateAdmission clippedCases="<<(fixtureCount-unclippedCount)*4
        <<" changedGLPackets="<<clippedGLChanged<<" changedNativePackets="<<clippedNativeChanged
        <<" changedDetailCases="<<clippedDetailsChanged<<" ofDetailCases="<<(fixtureCount-unclippedCount)*8
        <<" clippedInputsAdmitted=0 generalProductionCandidateAccepted=0 hiddenClipVerticesUnobserved=1"<<std::endl;
    for(unsigned f=0;f<unclippedCount;++f) {
        const auto& stats=fixtureSetupStats[f];
        require(stats.count==2*(modelVariants-4)*3,"complete per-fixture normalized setup observations");
        std::cout<<"WaterLiteralFixtureSetupModel region="<<fixtures[f].region<<" normalizedVertices="<<stats.count
            <<" separateMaxAffineResidual="<<stats.separateMax<<" separateOutsideHalfSubpixel="<<stats.separateOutsideHalf
            <<" fusedMaxAffineResidual="<<stats.fusedMax<<" fusedOutsideHalfSubpixel="<<stats.fusedOutsideHalf
            <<" hiddenViewportArithmeticUnobserved=1 parityCertified=0"<<std::endl;
    }
    require(setupStats.count==unclippedCount*2*(modelVariants-4)*3,"complete aggregate normalized setup observations");
    std::cout<<"WaterLiteralSetupModelSummary fixtures="<<unclippedCount<<" totalFixtures="<<fixtureCount<<" normalizedVertices="<<setupStats.count
        <<" separateMaxAffineResidual="<<setupStats.separateMax<<" separateOutsideHalfSubpixel="<<setupStats.separateOutsideHalf
        <<" fusedMaxAffineResidual="<<setupStats.fusedMax<<" fusedOutsideHalfSubpixel="<<setupStats.fusedOutsideHalf
        <<" hiddenViewportArithmeticUnobserved=1 parityCertified=0"<<std::endl;
    std::cout<<"[PASS] Literal frame-17224 diagnostic: five unclipped and two hardware-clipped fixtures, both APIs, independent native GS stage controls, derivatives/covered neighbors, bounded sparse readback; production and full water parity NOT certified"<<std::endl;
}
} // namespace firedodo_literal_test
