// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_grass_orientation.h"
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool value,const char* reason) { ++checks;if(!value)throw std::runtime_error(reason); }
float scalar(std::uint32_t word) { float value=0;std::memcpy(&value,&word,sizeof(value));return value; }
std::uint32_t bits(float value) { std::uint32_t word=0;std::memcpy(&word,&value,sizeof(word));return word; }
bool same(const std::array<float,16>& a,const std::array<float,16>& b) { return std::memcmp(a.data(),b.data(),sizeof(a))==0; }
void modesAndPlanes()
{
    for(const auto mode:{TexturedMeshMode::GrassMask,TexturedMeshMode::OpaqueSimple,TexturedMeshMode::AlphaMask}) {
        check(validTexturedMeshMode(mode),"the original three mesh modes remain valid");
        check(grassNativeMirroredRaster(mode)==(mode==TexturedMeshMode::AlphaMask),"only ordinary AlphaMask changes numerical raster direction");
        check(grassRasterFrontCounterClockwise(grassNativeMirroredRaster(mode))==(mode!=TexturedMeshMode::AlphaMask),"front-face parity follows the actual selected raster direction");
    }
    for(const int raw:{-1,3,17,(std::numeric_limits<int>::max)()}) {
        const auto invalid=static_cast<TexturedMeshMode>(raw);
        check(!validTexturedMeshMode(invalid)&&!grassNativeMirroredRaster(invalid),"invalid enums gain no reflected raster admission");
    }
    check(grassRasterFrontCounterClockwise(false)&&!grassRasterFrontCounterClockwise(true),"reflection reverses front winding exactly once");
    const std::array<unsigned,5> four{{0,1,2,4,3}};
    for(unsigned reg=0;reg<four.size();++reg)check(grassOrientationSourcePlane(4,reg)==four[reg],"four MRT registers retain depth at t3 and emissive at t4");
    for(unsigned reg=0;reg<4;++reg)check(grassOrientationSourcePlane(3,reg)==reg,"three MRT source has depth immediately after normal");
    const auto missing=(std::numeric_limits<unsigned>::max)();
    for(const unsigned colors:{0u,1u,2u,5u,missing})for(const unsigned reg:{0u,3u,4u,missing})
        check(grassOrientationSourcePlane(colors,reg)==missing,"malformed color-plane census cannot alias a real source plane");
    check(grassOrientationSourcePlane(3,4)==missing&&grassOrientationSourcePlane(4,5)==missing&&grassOrientationSourcePlane(4,missing)==missing,"out-of-range shader registers cannot read another plane");
    for(const unsigned colors:{3u,4u}) {
        std::vector<bool> seen(colors+1,false);
        for(unsigned reg=0;reg<=colors;++reg) {
            const auto plane=grassOrientationSourcePlane(colors,reg);
            check(plane<=colors&&!seen[plane],"every real plane is selected exactly once");seen[plane]=true;
        }
        for(bool visited:seen)check(visited,"no diffuse/specular/normal/depth/emissive plane is omitted");
    }
}
void projectionBits()
{
    const std::array<std::uint32_t,16> words{{0x3f800000u,0x80000000u,0x00000001u,0x7fc12345u,
        0x00000000u,0x80000000u,0x00800000u,0xff7fffffu,0x3e800000u,0xbf000000u,0x7f7fffffu,0x80000001u,
        0x00000000u,0x3f800000u,0xbf800000u,0x7fc54321u}};
    std::array<float,16> matrix{};for(unsigned at=0;at<words.size();++at)matrix[at]=scalar(words[at]);
    const auto original=matrix,identity=grassRasterProjection(matrix,false),reflected=grassRasterProjection(matrix,true);
    check(same(matrix,original)&&same(identity,original),"non-reflected projection and borrowed source preserve every float word");
    for(unsigned at=0;at<words.size();++at)check(bits(reflected[at])==(at>=4&&at<8?(words[at]^0x80000000u):words[at]),"reflection changes only clip-Y row sign bits including both signed zeros");
    check(same(grassRasterProjection(reflected,true),original),"projection reflection is an exact word involution");
    check(!std::signbit(reflected[5])&&std::signbit(reflected[4]),"negative and positive zero keep their mathematically reflected signs");
    GrassDrawMatrices rejected;rejected.modelViewProjection=matrix;
    check(!rejected.valid(),"payload preservation does not admit a non-finite matrix to an actual frame");
    rejected.modelViewProjection.fill(0);rejected.modelViewProjection[5]=(std::numeric_limits<float>::infinity)();
    check(!rejected.valid(),"infinite clip coordinates remain rejected by actual producer input validation");
}
using Point=std::array<double,4>;
Point transform(const std::array<float,16>& matrix,const Point& point)
{
    Point result{};for(unsigned row=0;row<4;++row)for(unsigned lane=0;lane<4;++lane)result[row]+=static_cast<double>(matrix[row*4+lane])*point[lane];return result;
}
double area(const std::array<Point,3>& point)
{
    const double ax=point[0][0]/point[0][3],ay=point[0][1]/point[0][3],bx=point[1][0]/point[1][3],by=point[1][1]/point[1][3],cx=point[2][0]/point[2][3],cy=point[2][1]/point[2][3];
    return (bx-ax)*(cy-ay)-(by-ay)*(cx-ax);
}
void homogeneousGeometry()
{
    const std::array<float,16> matrix{{1,.5f,0,.25f, .25f,2,.5f,-.25f, 0,.125f,1,.5f, 0,0,.25f,1}};
    const std::array<Point,3> input{{{{-.5,-.5,0,1}},{{.5,-.5,.25,1}},{{0,.5,-.25,1}}}};
    std::array<Point,3> canonical{},raster{};const auto reflected=grassRasterProjection(matrix,true);
    for(unsigned at=0;at<input.size();++at) {
        canonical[at]=transform(matrix,input[at]);raster[at]=transform(reflected,input[at]);
        check(canonical[at][3]>0&&raster[at][0]==canonical[at][0]&&raster[at][2]==canonical[at][2]&&raster[at][3]==canonical[at][3]&&raster[at][1]==-canonical[at][1],"projective reflection preserves clip X/Z/W and reverses clip Y before division");
    }
    const auto before=area(canonical),after=area(raster);
    check(before>0&&after==-before,"unequal-W triangle keeps projected area magnitude while reversing orientation");
    check((before>0)==grassRasterFrontCounterClockwise(false)&&(after>0)==grassRasterFrontCounterClockwise(true),"adjusted front-face convention keeps the same visible triangle");
    check(same(grassRasterProjection(matrix,false),matrix),"ordinary SIMPLE and GrassMask projection can retain the original exact upload");
}
void rows()
{
    for(const unsigned height:{1u,2u,3u,7u,16u,255u,4095u,4096u}) {
        std::vector<bool> visited(height,false);
        for(unsigned row=0;row<height;++row) {
            unsigned source=0x12345678u,recovered=0x87654321u;
            check(grassCanonicalSourceRow(height,row,source)&&source<height&&!visited[source],"each valid canonical row selects one distinct owned source row");visited[source]=true;
            check(grassCanonicalSourceRow(height,source,recovered)&&recovered==row,"row normalization is an involution for odd/even and maximum extents");
            if(row==0)check(source==height-1,"canonical top reads private raster bottom");
            if(row==height-1)check(source==0,"canonical bottom reads private raster top");
            if(height%2&&row==height/2)check(source==row,"odd-height center row remains owned exactly once");
        }
        for(bool seen:visited)check(seen,"canonical normalization cannot omit a source row");
        unsigned unchanged=0x87654321u;
        check(!grassCanonicalSourceRow(height,height,unchanged)&&unchanged==0x87654321u,"first row outside the extent fails without mutating output");
    }
    const auto maximum=(std::numeric_limits<unsigned>::max)();
    for(const unsigned height:{0u,4097u,maximum})for(const unsigned row:{0u,1u,4096u,maximum}) {
        unsigned unchanged=0x12345678u;
        check(!grassCanonicalSourceRow(height,row,unchanged)&&unchanged==0x12345678u,"malformed extent or overflow-sized row cannot wrap into a source pixel");
    }
    GrassFrameView view;view.width=view.height=4096;view.matrices.resize(1);
    check(view.valid(1),"row-helper maximum matches the real producer frame bound");
    view.height=4097;check(!view.valid(1),"producer rejects height beyond the same normalization bound");
    view.height=0;check(!view.valid(1),"zero-height producer cannot authorize row normalization");
}
}
int main()
{
    try {modesAndPlanes();projectionBits();homogeneousGeometry();rows();std::cout<<"[PASS] Native grass orientation contract CPU="<<checks<<" devices=0 GLContexts=0\n";return 0;}
    catch(const std::exception& error){std::cerr<<"[FAIL] "<<error.what()<<'\n';return 1;}
}
