// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace firedodo_native
{
enum class SsrTextureWrap { Repeat, Mirror, Clamp };

inline std::array<float,16> ssrIdentityMatrix()
{
    return {{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
}

// Literal stock screenSpaceReflUtil.glsl Poisson uniform initializer.
// Copyright (C) 2007 Linden Research, Inc.; LGPL version 2.1 only.
// Runtime admission captures the linked values, so these defaults do not
// override a modified source program or an explicit test packet.
inline std::array<std::array<float,3>,128> ssrDefaultPoisson()
{
    return {{
        {{0.5433144f, 0.1122154f, 0.2501391f}},
        {{0.6575254f, 0.721409f, 0.16286f}},
        {{0.02888453f, 0.05170321f, 0.7573566f}},
        {{0.06635678f, 0.8286457f, 0.07157445f}},
        {{0.8957489f, 0.4005505f, 0.7916042f}},
        {{0.3423355f, 0.5053263f, 0.9193521f}},
        {{0.9694794f, 0.9461077f, 0.5406441f}},
        {{0.9975473f, 0.02789414f, 0.7320132f}},
        {{0.07781899f, 0.3862341f, 0.918594f}},
        {{0.4439073f, 0.9686955f, 0.4055861f}},
        {{0.9657035f, 0.6624081f, 0.7082613f}},
        {{0.7712346f, 0.07273269f, 0.3292839f}},
        {{0.2489169f, 0.2550394f, 0.1950516f}},
        {{0.7249326f, 0.9328285f, 0.3352458f}},
        {{0.6028461f, 0.4424961f, 0.5393377f}},
        {{0.2879795f, 0.7427881f, 0.6619173f}},
        {{0.3193627f, 0.0486145f, 0.08109283f}},
        {{0.1233155f, 0.602641f, 0.4378719f}},
        {{0.9800708f, 0.211729f, 0.6771586f}},
        {{0.4894537f, 0.3319927f, 0.8087631f}},
        {{0.4802743f, 0.6358885f, 0.814935f}},
        {{0.2692913f, 0.9911493f, 0.9934899f}},
        {{0.5648789f, 0.8553897f, 0.7784553f}},
        {{0.8497344f, 0.7870212f, 0.02065313f}},
        {{0.7503014f, 0.2826185f, 0.05412734f}},
        {{0.8045461f, 0.6167251f, 0.9532926f}},
        {{0.04225039f, 0.2141281f, 0.8678675f}},
        {{0.07116079f, 0.9971236f, 0.3396397f}},
        {{0.464099f, 0.480959f, 0.2775862f}},
        {{0.6346927f, 0.31871f, 0.6588384f}},
        {{0.449012f, 0.8189669f, 0.2736875f}},
        {{0.452929f, 0.2119148f, 0.672004f}},
        {{0.01506042f, 0.7102436f, 0.9800494f}},
        {{0.1970513f, 0.4713539f, 0.4644522f}},
        {{0.13715f, 0.7253224f, 0.5056525f}},
        {{0.9006432f, 0.5335414f, 0.02206874f}},
        {{0.9960898f, 0.7961011f, 0.01468861f}},
        {{0.3386469f, 0.6337739f, 0.9310676f}},
        {{0.1745718f, 0.9114985f, 0.1728188f}},
        {{0.6342545f, 0.5721557f, 0.4553517f}},
        {{0.1347412f, 0.1137158f, 0.7793725f}},
        {{0.3574478f, 0.3448052f, 0.08741581f}},
        {{0.7283059f, 0.4753885f, 0.2240275f}},
        {{0.8293507f, 0.9971212f, 0.2747005f}},
        {{0.6501846f, 0.000688076f, 0.7795712f}},
        {{0.01149416f, 0.4930083f, 0.792608f}},
        {{0.666189f, 0.1875442f, 0.7256873f}},
        {{0.8538797f, 0.2107637f, 0.1547532f}},
        {{0.5826825f, 0.9750752f, 0.9105834f}},
        {{0.8914346f, 0.08266425f, 0.5484225f}},
        {{0.4374518f, 0.02987111f, 0.7810078f}},
        {{0.2287418f, 0.1443802f, 0.1176908f}},
        {{0.2671157f, 0.8929081f, 0.8989366f}},
        {{0.5425819f, 0.5524959f, 0.6963879f}},
        {{0.3515188f, 0.8304397f, 0.0502702f}},
        {{0.3354864f, 0.2130747f, 0.141169f}},
        {{0.9729427f, 0.3509927f, 0.6098799f}},
        {{0.7585629f, 0.7115368f, 0.9099342f}},
        {{0.0140543f, 0.6072157f, 0.9436461f}},
        {{0.9190664f, 0.8497264f, 0.1643751f}},
        {{0.1538157f, 0.3219983f, 0.2984214f}},
        {{0.8854713f, 0.2968667f, 0.8511457f}},
        {{0.1910622f, 0.03047311f, 0.3571215f}},
        {{0.2456353f, 0.5568692f, 0.3530164f}},
        {{0.6927255f, 0.8073994f, 0.5808484f}},
        {{0.8089353f, 0.8969175f, 0.3427134f}},
        {{0.194477f, 0.7985603f, 0.8712182f}},
        {{0.7256182f, 0.5653068f, 0.3985921f}},
        {{0.9889427f, 0.4584851f, 0.8363391f}},
        {{0.5718582f, 0.2127113f, 0.2950557f}},
        {{0.5480209f, 0.0193435f, 0.2992659f}},
        {{0.6598953f, 0.09478426f, 0.92187f}},
        {{0.1385615f, 0.2193868f, 0.205245f}},
        {{0.7623423f, 0.1790726f, 0.1508465f}},
        {{0.7569032f, 0.3773386f, 0.4393887f}},
        {{0.5842971f, 0.6538072f, 0.5224424f}},
        {{0.9954313f, 0.5763943f, 0.9169143f}},
        {{0.001311183f, 0.340363f, 0.1488652f}},
        {{0.8167927f, 0.4947158f, 0.4454727f}},
        {{0.3978434f, 0.7106082f, 0.002727509f}},
        {{0.5459411f, 0.7473233f, 0.7062873f}},
        {{0.4151598f, 0.5614617f, 0.4748358f}},
        {{0.4440694f, 0.1195122f, 0.9624678f}},
        {{0.1081301f, 0.4813806f, 0.07047641f}},
        {{0.2402785f, 0.3633997f, 0.3898734f}},
        {{0.2317942f, 0.6488295f, 0.4221864f}},
        {{0.01145542f, 0.9304277f, 0.4105759f}},
        {{0.3563728f, 0.9228861f, 0.3282344f}},
        {{0.855314f, 0.6949819f, 0.3175117f}},
        {{0.730832f, 0.01478493f, 0.5728671f}},
        {{0.9304829f, 0.02653277f, 0.712552f}},
        {{0.4132186f, 0.4127623f, 0.6084146f}},
        {{0.7517329f, 0.9978395f, 0.1330464f}},
        {{0.5210338f, 0.4318751f, 0.9721575f}},
        {{0.02953994f, 0.1375937f, 0.9458942f}},
        {{0.1835506f, 0.9896691f, 0.7919457f}},
        {{0.3857062f, 0.2682322f, 0.1264563f}},
        {{0.6319699f, 0.8735335f, 0.04390657f}},
        {{0.5630485f, 0.3339024f, 0.993995f}},
        {{0.90701f, 0.1512893f, 0.8970422f}},
        {{0.3027443f, 0.1144253f, 0.1488708f}},
        {{0.9149003f, 0.7382028f, 0.7914025f}},
        {{0.07979286f, 0.6892691f, 0.2866171f}},
        {{0.7743186f, 0.8046008f, 0.4399814f}},
        {{0.3128662f, 0.4362317f, 0.6030678f}},
        {{0.1133721f, 0.01605821f, 0.391872f}},
        {{0.5185481f, 0.9210006f, 0.7889017f}},
        {{0.8217013f, 0.325305f, 0.1668191f}},
        {{0.8358996f, 0.1449739f, 0.3668382f}},
        {{0.1778213f, 0.5599256f, 0.1327691f}},
        {{0.06690693f, 0.5508637f, 0.07212365f}},
        {{0.9750564f, 0.284066f, 0.5727578f}},
        {{0.4350255f, 0.8949825f, 0.03574753f}},
        {{0.8931149f, 0.9177974f, 0.8123496f}},
        {{0.9055127f, 0.989903f, 0.813235f}},
        {{0.2897243f, 0.3123978f, 0.5083504f}},
        {{0.1519223f, 0.3958645f, 0.2640327f}},
        {{0.6840154f, 0.6463035f, 0.2346607f}},
        {{0.986473f, 0.8714055f, 0.3960275f}},
        {{0.6819352f, 0.4169535f, 0.8379834f}},
        {{0.9147297f, 0.6144146f, 0.7313942f}},
        {{0.6554981f, 0.5014008f, 0.9748477f}},
        {{0.9805915f, 0.1318207f, 0.2371372f}},
        {{0.5980836f, 0.06796348f, 0.9941338f}},
        {{0.6836596f, 0.9917196f, 0.2319056f}},
        {{0.5276511f, 0.2745509f, 0.5422578f}},
        {{0.829482f, 0.03758276f, 0.1240466f}},
        {{0.2698198f, 0.0002266169f, 0.3449324f}}
    }};
}

inline bool ssrMatrixValid(const std::array<float,16>& matrix)
{
    double rows[4][4]{};
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
    {
        const float value=matrix[row*4+column];
        if(!std::isfinite(value)) return false;
        rows[row][column]=value;
    }
    // An affine delta and a perspective projection can have very different
    // scales. Pivoting rejects singular matrices without an arbitrary epsilon.
    for(unsigned column=0;column<4;++column)
    {
        unsigned pivot=column;
        for(unsigned row=column+1;row<4;++row)
            if(std::fabs(rows[row][column])>std::fabs(rows[pivot][column])) pivot=row;
        if(rows[pivot][column]==0 || !std::isfinite(rows[pivot][column])) return false;
        if(pivot!=column) for(unsigned at=column;at<4;++at)
            std::swap(rows[column][at],rows[pivot][at]);
        for(unsigned row=column+1;row<4;++row)
        {
            const double factor=rows[row][column]/rows[column][column];
            for(unsigned at=column;at<4;++at) rows[row][at]-=factor*rows[column][at];
        }
    }
    return true;
}

struct SsrParameters
{
    Id frame=0;
    Extent extent;
    float iterationCount=25.f,rayStep=.1f,distanceBias=.015f,depthRejectBias=.001f;
    float glossySampleCount=4.f,adaptiveStepMultiplier=1.6f;
    // Row-vector matrices. Original GL column-major bytes are stored directly
    // for projection/delta: HLSL row-major sees the transpose and mul(eyeRow,
    // matrix) matches GL column multiplication. Projection xy/w remains GL-compatible; the
    // inverse consumes native direct depth [0,1]. Delta maps current eye to
    // the actual retained native history eye frame, including nonconsecutive
    // previews, rather than the viewer's last OpenGL frame.
    std::array<float,16> projection=ssrIdentityMatrix();
    std::array<float,16> inverseProjection=ssrIdentityMatrix();
    std::array<float,16> inverseModelViewDelta=ssrIdentityMatrix();
    std::array<std::array<float,3>,128> poisson=ssrDefaultPoisson();
    SsrTextureWrap colorWrapU=SsrTextureWrap::Mirror,colorWrapV=SsrTextureWrap::Mirror;
    SsrTextureWrap depthWrapU=SsrTextureWrap::Repeat,depthWrapV=SsrTextureWrap::Repeat;
    bool colorLinear=true,depthLinear=false;

    bool controlsValid() const
    {
        const auto integral=[](float value,float maximum)
        { return std::isfinite(value) && value>=1 && value<=maximum && std::floor(value)==value; };
        const auto wrap=[](SsrTextureWrap value)
        { return value==SsrTextureWrap::Repeat || value==SsrTextureWrap::Mirror || value==SsrTextureWrap::Clamp; };
        if(!integral(iterationCount,1024) || !integral(glossySampleCount,128) ||
           !std::isfinite(rayStep) || rayStep<0 || rayStep>1 ||
           !std::isfinite(distanceBias) || distanceBias<0 || distanceBias>1024 ||
           !std::isfinite(depthRejectBias) || depthRejectBias<0 || depthRejectBias>1000000 ||
           !std::isfinite(adaptiveStepMultiplier) || adaptiveStepMultiplier<0 || adaptiveStepMultiplier>16 ||
           !wrap(colorWrapU) || !wrap(colorWrapV) || !wrap(depthWrapU) || !wrap(depthWrapV)) return false;
        // SM5's original projector/PBR/legacy bank leaves one sampler slot.
        // Linear history depth can share that hardware color sampler only
        // with identical filter/address policy. Nearest depth is explicitly
        // addressed below and supports independent wrap metadata unchanged.
        if(depthLinear && (!colorLinear || depthWrapU!=colorWrapU || depthWrapV!=colorWrapV)) return false;
        for(const auto& sample:poisson) for(float value:sample)
            if(!std::isfinite(value) || value<0 || value>1) return false;
        return true;
    }
    bool valid() const
    {
        return frame && frame!=invalidCompletion && extent.valid() && controlsValid() &&
            ssrMatrixValid(projection) && ssrMatrixValid(inverseProjection) &&
            ssrMatrixValid(inverseModelViewDelta);
    }
};
}
