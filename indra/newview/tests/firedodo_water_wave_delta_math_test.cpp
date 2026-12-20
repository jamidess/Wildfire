// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iomanip>
struct Point { double x,y; };
using Triple=std::array<double,3>;
static Triple weights(const std::array<Point,3>& t,Point p){
    const double ax=t[0].x-t[2].x,ay=t[0].y-t[2].y,bx=t[1].x-t[2].x,by=t[1].y-t[2].y;
    const double area=ax*by-ay*bx,px=p.x-t[2].x,py=p.y-t[2].y;
    const double a=(px*by-py*bx)/area,b=(ax*py-ay*px)/area;return {a,b,1-a-b};
}
static double reference(const Triple& b,const Triple& w,const Triple& uv){
    double n=0,q=0;for(unsigned k=0;k<3;++k){n+=b[k]*uv[k]/w[k];q+=b[k]/w[k];}return n/q;
}
// Independent double-precision query oracle, versus the small per-vertex
// displacement formula used by the GPU. No GL driver or live RGB claim.
int main(){
    unsigned count=0,improved=0;double worstDelta=0,worstAbsolute=0;
    const std::array<Point,3> gl={Point{2,3},Point{47,9},Point{13,38}};
    const std::array<Point,3> native={Point{2,3+1.0/256},Point{47,9-1.0/256},Point{13,38+1.0/256}};
    const double ax=gl[0].x-gl[2].x,ay=gl[0].y-gl[2].y,bx=gl[1].x-gl[2].x,by=gl[1].y-gl[2].y;
    const double area=ax*by-ay*bx;
    for(const auto& w:{Triple{1,1,1},Triple{1,7,40},Triple{.125,3,19}})
    for(double origin:{0.,256.,16384.,-16384.}){
        const Triple uv={origin+.25,origin+1.75,origin+.875};
        std::array<float,3> dn{},dq{},q{};
        std::array<double,3> exactDn{},exactDq{},exactQ{};
        for(unsigned k=0;k<3;++k){
            const double sx=native[k].x-gl[k].x,sy=native[k].y-gl[k].y;
            const double a=(sx*by-sy*bx)/area,b=(ax*sy-ay*sx)/area;
            const Triple d={a/w[0],b/w[1],(-a-b)/w[2]};
            exactDq[k]=d[0]+d[1]+d[2];exactQ[k]=1/w[k]+exactDq[k];
            exactDn[k]=d[0]*(uv[0]-uv[2])+d[1]*(uv[1]-uv[2]);
            const float fa=(float(sx)*float(by)-float(sy)*float(bx))/float(area);
            const float fb=(float(ax)*float(sy)-float(ay)*float(sx))/float(area);
            const float d0=fa/float(w[0]),d1=fb/float(w[1]),d2=(-fa-fb)/float(w[2]);
            dq[k]=d0+d1+d2;q[k]=1/float(w[k])+dq[k];
            dn[k]=d0*float(uv[0]-uv[2])+d1*float(uv[1]-uv[2]);
        }
        for(unsigned y=1;y<16;++y)for(unsigned x=1;x+y<17;++x){
            const Triple b={double(x)/17,double(y)/17,1-double(x+y)/17};Point p{};
            for(unsigned k=0;k<3;++k){p.x+=b[k]*native[k].x;p.y+=b[k]*native[k].y;}
            const auto g=weights(gl,p);const double base=reference(b,w,uv),wanted=reference(g,w,uv);
            double en=0,ed=0,eq=0;float n=0,d=0,den=0;
            for(unsigned k=0;k<3;++k){en+=b[k]*exactDn[k];ed+=b[k]*exactDq[k];eq+=b[k]*exactQ[k];
                n+=float(b[k])*dn[k];d+=float(b[k])*dq[k];den+=float(b[k])*q[k];}
            if(std::abs((base+(en-(base-uv[2])*ed)/eq)-wanted)>1e-10){std::cerr<<"FAIL delta algebra\n";return 1;}
            const float hardware=float(base),candidate=hardware+(n-(hardware-float(uv[2]))*d)/den;
            float originalN=0,originalQ=0;
            for(unsigned k=0;k<3;++k){originalN+=float(g[k])*float(uv[k])/float(w[k]);originalQ+=float(g[k])/float(w[k]);}
            const double deltaError=std::abs(double(candidate)-wanted),absoluteError=std::abs(double(originalN/originalQ)-wanted);
            const double ulp=double(std::nextafter(float(wanted),INFINITY))-float(wanted);
            if(!std::isfinite(candidate) || deltaError>std::max(2e-7,ulp*2)){std::cerr<<"FAIL delta float32 bound\n";return 1;}
            worstDelta=std::max(worstDelta,deltaError);worstAbsolute=std::max(worstAbsolute,absoluteError);
            improved+=deltaError<absoluteError;++count;
        }
    }
    if(!improved){std::cerr<<"FAIL vacuous precision fixture\n";return 1;}
    std::cout<<std::setprecision(17)<<"[PASS] AnchoredWaveDelta algebraSamples="<<count<<" float32Improved="<<improved
        <<" maximumDeltaError="<<worstDelta<<" maximumAbsoluteError="<<worstAbsolute
        <<" syntheticOnly=1 productionAccepted=0\n";
}
