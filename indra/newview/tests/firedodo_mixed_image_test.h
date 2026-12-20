// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Offline image regression. Reuses the component harness's runtime HLSL/PSO/SRVs.
// CPU readback/upload deliberately isolates image correctness from interop scheduling.
#pragma once
#include <GL/gl.h>
#include <GL/glext.h>
#include <wrl/client.h>
#include <array>
#include <fstream>
#include <iterator>
#include "../firedodo_bridge_testable.h"
#include "../firedodo_common_return.h"
#include "../firedodo_gl_viewport.h"
#include "../firedodo_composite_bounds.h"
#include "../firedodo_gl_composite_scissor.h"
#include <optional>
#include "../firedodo_gl_normal_capture.h"
#include "../firedodo_gl_sky_texture_capture.h"
#include "../firedodo_gl_alpha_readback.h"
#include "firedodo_native_cloud_image_test.h"
#include "firedodo_native_sky_haze_image_test.h"
#include "firedodo_native_sky_star_image_test.h"

namespace firedodo_mixed_test
{
using Microsoft::WRL::ComPtr;
constexpr int storageWidth = 160, storageHeight = 120;
inline unsigned boundedImageDraws=0, reducedImageDraws=0;
struct Face
{
    float left, bottom, right, top, z;
    std::array<float, 4> color;
    bool compatible = true;
    bool back = false;
    bool lit = false;
    std::array<float, 3> normal = {0,0,1};
    std::array<float, 3> normalScale = {1,1,1};
    bool customGeometry = false;
    // Four corners in triangle-strip order, in the fixture's clip/eye space.
    std::array<std::array<float, 3>, 4> corners = {};
    bool normalMapped = false;
    bool specularMapped = false;
    bool diffuseTextureAlpha = false;
    bool circularAlphaFixture = false;
    std::array<float,4> diffuseUV = {1,1,0,0};
    std::array<float,4> specularUV = {1,1,0,0};
    std::array<float,4> specularColor = {.7f,.4f,.2f,.6f};
    float environment = .7f;
    std::array<float,4> tangent = {1,0,0,1};
    std::array<float,4> normalUV = {1,1,0,0}; // baked repeat/offset, including mirrors
    float normalAnisotropy = 0.f; // zero: original magnification-only fixture
};
using Pixels = std::vector<unsigned char>;
struct Raster
{
    std::array<Pixels, 5> planes; // albedo, material, float depth, normal, RG32F source UV
    int width = 0, height = 0;
    float u = 1.f, v = 1.f;
};

inline void check(HRESULT hr) { require(SUCCEEDED(hr), "mixed image D3D12 operation failed"); }

class PrivateRaster
{
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12DescriptorHeap> rtv;
    ComPtr<ID3D12Resource> targets[5], readback, vertices;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[5] = {};
    D3D12_CPU_DESCRIPTOR_HANDLE handles[5] = {};
    D3D12_VERTEX_BUFFER_VIEW view = {};
    HANDLE event = nullptr;
    UINT64 sequence = 0, readbackSize = 0;
    float vertexData[6][20] = {};
    float resultU = 1.f, resultV = 1.f;
    ID3D12CommandQueue* queue;
    ID3D12RootSignature* root;
    ID3D12PipelineState* pso;
    ID3D12PipelineState* straightPso;
    ID3D12DescriptorHeap* srv;
    const int storageWidth, storageHeight;
public:
    PrivateRaster(ID3D12Device* device, ID3D12CommandQueue* q, ID3D12RootSignature* r,
                  ID3D12PipelineState* p, ID3D12DescriptorHeap* s,
                  int allocationWidth = firedodo_mixed_test::storageWidth,
                  int allocationHeight = firedodo_mixed_test::storageHeight, ID3D12PipelineState* straight = nullptr)
        : queue(q), root(r), pso(p), straightPso(straight), srv(s), storageWidth(allocationWidth), storageHeight(allocationHeight)
    {
        check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
        check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), pso, IID_PPV_ARGS(&list)));
        check(list->Close());
        check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        require(event != nullptr, "create mixed image fence event");
        D3D12_DESCRIPTOR_HEAP_DESC hd = {};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 5;
        check(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtv)));
        D3D12_HEAP_PROPERTIES heap = {}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC td = {};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = storageWidth; td.Height = storageHeight;
        td.DepthOrArraySize = td.MipLevels = 1; td.SampleDesc.Count = 1;
        td.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        const UINT step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (UINT i = 0; i < 5; ++i)
        {
            td.Format = i == 3 ? DXGI_FORMAT_R32G32_FLOAT : (i == 4 ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM);
            check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &td,
                D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&targets[i])));
            handles[i] = rtv->GetCPUDescriptorHandleForHeapStart(); handles[i].ptr += SIZE_T(i) * step;
            device->CreateRenderTargetView(targets[i].Get(), nullptr, handles[i]);
            UINT64 bytes = 0;
            device->GetCopyableFootprints(&td, 0, 1, readbackSize, &footprints[i], nullptr, nullptr, &bytes);
            readbackSize += bytes;
            readbackSize = (readbackSize + 511) & ~UINT64(511);
        }
        D3D12_RESOURCE_DESC bd = {};
        bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = readbackSize;
        bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1; bd.SampleDesc.Count = 1;
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)));
        // A CCW unit rectangle. The runtime shader samples the known (128,128,128)
        // texel in the component fixture; its sRGB decode is independently computed by GL.
        auto& v = vertexData;
        const float xy[6][2] = {{-1,-1},{1,-1},{1,1},{-1,-1},{1,1},{-1,1}};
        for (int i = 0; i < 6; ++i)
        {
            v[i][0] = xy[i][0]; v[i][1] = xy[i][1];
            for (int j = 3; j < 9; ++j) v[i][j] = 8.5f / 16.f;
            v[i][11] = 1.f;
            for (int j = 12; j < 16; ++j) v[i][j] = 1.f;
        }
        bd.Width = sizeof(v); heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&vertices)));
        void* mapped = nullptr; check(vertices->Map(0, nullptr, &mapped));
        memcpy(mapped, v, sizeof(v)); vertices->Unmap(0, nullptr);
        view = { vertices->GetGPUVirtualAddress(), sizeof(v), sizeof(v[0]) };
    }
    ~PrivateRaster() { CloseHandle(event); }
    Raster draw(const Face& face, int width, int height, float logicalAspect = 1.f,
                bool exactReplacement = true, bool deferSubmission = false)
    {
        const int cornerIndices[6] = {0,1,3,0,3,2};
        const float unitCorners[4][3] = {{-1,-1,0},{1,-1,0},{-1,1,0},{1,1,0}};
        for (int index=0;index<6;++index)
        {
            auto& vertex = vertexData[index];
            for (int axis=0;axis<3;++axis)
                vertex[axis] = face.customGeometry ? face.corners[cornerIndices[index]][axis] :
                                                    unitCorners[cornerIndices[index]][axis];
            for (int i=0;i<3;++i) vertex[9+i]=face.normal[i];
            for (int i=0;i<4;++i) vertex[12+i]=face.color[i];
            for (int i=0;i<4;++i) vertex[16+i]=face.tangent[i];
            const int corner=cornerIndices[index];
            if(face.diffuseTextureAlpha)
            {
                vertex[3]=(corner&1 ? 1.f : 0.f)*face.diffuseUV[0]+face.diffuseUV[2];
                vertex[4]=(corner&2 ? 1.f : 0.f)*face.diffuseUV[1]+face.diffuseUV[3];
            }
            else vertex[3]=vertex[4]=8.5f/16.f;
            vertex[5]=(corner&1 ? 1.f : 0.f)*face.normalUV[0]+face.normalUV[2];
            vertex[6]=(corner&2 ? 1.f : 0.f)*face.normalUV[1]+face.normalUV[3];
            vertex[7]=(corner&1 ? 1.f : 0.f)*face.specularUV[0]+face.specularUV[2];
            vertex[8]=(corner&2 ? 1.f : 0.f)*face.specularUV[1]+face.specularUV[3];
        }
        void* vertexMapping = nullptr; check(vertices->Map(0,nullptr,&vertexMapping));
        memcpy(vertexMapping,vertexData,sizeof(vertexData)); vertices->Unmap(0,nullptr);
        check(allocator->Reset()); check(list->Reset(allocator.Get(), face.specularMapped ? straightPso : pso));
        const float clear[4] = {}, depthClear[4] = {1,0,0,0};
        for (UINT i = 0; i < 5; ++i) list->ClearRenderTargetView(handles[i], i == 4 ? depthClear : clear, 0, nullptr);
        list->SetGraphicsRootSignature(root);
        ID3D12DescriptorHeap* heaps[] = {srv}; list->SetDescriptorHeaps(1, heaps);
        auto descriptor=srv->GetGPUDescriptorHandleForHeapStart();
        if(face.normalMapped || face.specularMapped)
        {
            ComPtr<ID3D12Device> device;
            check(srv->GetDevice(IID_PPV_ARGS(&device)));
            descriptor.ptr+=4*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        list->SetGraphicsRootDescriptorTable(1, descriptor);
        list->OMSetRenderTargets(5, handles, FALSE, nullptr);
        float viewportScale[2];
        firedodo_bridge::liveGBufferViewportScale(exactReplacement, logicalAspect,
            static_cast<uint32_t>(width), static_cast<uint32_t>(height), viewportScale);
        const D3D12_VIEWPORT vp = {0,0,width*viewportScale[0],height*viewportScale[1],0,1};
        const D3D12_RECT scissor = {0,0,width,height};
        list->RSSetViewports(1, &vp); list->RSSetScissorRects(1, &scissor);
        float c[63] = {};
        c[0] = (face.right - face.left) * .5f * (face.back ? -1.f : 1.f);
        c[5] = (face.top - face.bottom) * .5f;
        c[10] = c[15] = 1; c[12] = (face.right + face.left) * .5f;
        c[13] = (face.top + face.bottom) * .5f; c[14] = face.z;
        if (face.customGeometry)
        {
            c[0]=c[5]=1.f;
            c[12]=c[13]=c[14]=0.f;
        }
        memcpy(c + 16, face.color.data(), 4 * sizeof(float));
        c[22] = (face.lit ? 1.f : 129.f) / 255.f;
        c[24] = c[25] = c[28] = c[30] = c[31] = 1;
        c[32] = c[37] = c[42] = c[47] = 1;
        if (face.lit)
        {
            c[30]=face.specularMapped ? (face.normalMapped ? 4.f : 5.f) : (face.normalMapped ? 3.f : 2.f);
            if(face.specularMapped) { c[20]=face.specularColor[3]; c[21]=face.environment; }
            c[32]=face.normalScale[0]; c[37]=face.normalScale[1]; c[42]=face.normalScale[2];
        }
        c[60] = vp.Width / storageWidth; c[61] = vp.Height / storageHeight; c[62] = 1;
        list->SetGraphicsRoot32BitConstants(0, 63, c, 0);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->IASetVertexBuffers(0, 1, &view); list->DrawInstanced(6, 1, 0, 0);
        const UINT indices[5] = {0,2,4,1,3};
        for (UINT i : indices)
        {
            D3D12_RESOURCE_BARRIER b = {}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = targets[i].Get(); b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE; list->ResourceBarrier(1, &b);
            D3D12_TEXTURE_COPY_LOCATION src = {}, dst = {};
            src.pResource = targets[i].Get(); src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.pResource = readback.Get(); dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = footprints[i];
            list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
            std::swap(b.Transition.StateBefore, b.Transition.StateAfter); list->ResourceBarrier(1, &b);
        }
        check(list->Close());
        resultU=c[60]; resultV=c[61];
        if (deferSubmission) return {};
        ID3D12CommandList* lists[] = {list.Get()}; queue->ExecuteCommandLists(1, lists);
        return readResult();
    }
    static std::array<Raster,2> drawPair(PrivateRaster& first, PrivateRaster& second,
        const Face& a, const Face& b, int width, int height, bool split = false)
    {
        require(&first != &second && first.queue == second.queue, "pair needs separate slots on one queue");
        first.draw(a,width,height,1.f,true,true);
        second.draw(b,width,height,1.f,true,true);
        ID3D12CommandList* lists[] = {first.list.Get(),second.list.Get()};
        PrivateRaster* slots[] = {&first, &second};
        require(firedodo_bridge::submitLiveRasterBatch(2, split,
            [](unsigned) { return true; },
            [&](unsigned start, unsigned n) { first.queue->ExecuteCommandLists(n,lists+start); return true; },
            [&](unsigned start, unsigned n)
            {
                for (unsigned i=start; i<start+n; ++i)
                    check(first.queue->Signal(slots[i]->fence.Get(),++slots[i]->sequence));
                return true;
            }, [](unsigned) { return true; }), "image pair submission schedule");
        return {first.readResult(),second.readResult()};
    }
private:
    Raster readResult()
    {
        check(queue->Signal(fence.Get(), ++sequence)); check(fence->SetEventOnCompletion(sequence, event));
        require(WaitForSingleObject(event, 5000) == WAIT_OBJECT_0, "mixed image GPU timeout");
        unsigned char* mapped = nullptr;
        D3D12_RANGE range = {0, SIZE_T(readbackSize)};
        check(readback->Map(0, &range, reinterpret_cast<void**>(&mapped)));
        Raster result;
        result.width=storageWidth; result.height=storageHeight;
        result.u=resultU; result.v=resultV;
        const UINT indices[5] = {0,2,4,1,3};
        for (UINT j = 0; j < 5; ++j)
        {
            const int pixelBytes=j==4 ? 8 : 4;
            result.planes[j].resize(storageWidth * storageHeight * pixelBytes);
            for (int y = 0; y < storageHeight; ++y)
                memcpy(result.planes[j].data() + y * storageWidth * pixelBytes,
                       mapped + footprints[indices[j]].Offset + y * footprints[indices[j]].Footprint.RowPitch, storageWidth * pixelBytes);
        }
        const D3D12_RANGE noWrite = {0,0}; readback->Unmap(0, &noWrite);
        return result;
    }
};

// Loaded only while a hidden WGL context is current. Missing capabilities fail
// this test explicitly; they must never silently turn an image test into a pass.
template<class T> T entry(const char* name)
{
    const auto address = wglGetProcAddress(name);
    require(address && address != reinterpret_cast<PROC>(1) && address != reinterpret_cast<PROC>(2) &&
            address != reinterpret_cast<PROC>(3) && address != reinterpret_cast<PROC>(-1), name);
    return reinterpret_cast<T>(address);
}
class HiddenGL
{
    HWND window = nullptr; HDC dc = nullptr; HGLRC context = nullptr;
public:
    HiddenGL()
    {
        WNDCLASSW wc = {}; wc.style = CS_OWNDC; wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"FiredodoMixedImageTest";
        require(RegisterClassW(&wc) != 0, "register mixed image window");
        window = CreateWindowW(wc.lpszClassName, L"", WS_POPUP, 0, 0, 32, 32, nullptr, nullptr, wc.hInstance, nullptr);
        require(window != nullptr, "create hidden image window"); dc = GetDC(window);
        PIXELFORMATDESCRIPTOR pf = {}; pf.nSize = sizeof(pf); pf.nVersion = 1;
        pf.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL; pf.iPixelType = PFD_TYPE_RGBA; pf.cColorBits = 32;
        const int format = ChoosePixelFormat(dc, &pf);
        require(format && SetPixelFormat(dc, format, &pf), "set image pixel format");
        context = wglCreateContext(dc);
        require(context && wglMakeCurrent(dc, context), "activate image context");
    }
    ~HiddenGL()
    {
        wglMakeCurrent(nullptr, nullptr); wglDeleteContext(context); ReleaseDC(window, dc); DestroyWindow(window);
        UnregisterClassW(L"FiredodoMixedImageTest", GetModuleHandleW(nullptr));
    }
};
struct GL
{
#define FIREDODO_GL(TYPE, NAME) TYPE NAME = entry<TYPE>(#NAME)
    FIREDODO_GL(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers);
    FIREDODO_GL(PFNGLDRAWBUFFERSPROC, glDrawBuffers);
    FIREDODO_GL(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer);
    FIREDODO_GL(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D);
    FIREDODO_GL(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus);
    FIREDODO_GL(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers);
    FIREDODO_GL(PFNGLCREATESHADERPROC, glCreateShader);
    FIREDODO_GL(PFNGLSHADERSOURCEPROC, glShaderSource);
    FIREDODO_GL(PFNGLCOMPILESHADERPROC, glCompileShader);
    FIREDODO_GL(PFNGLGETSHADERIVPROC, glGetShaderiv);
    FIREDODO_GL(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog);
    FIREDODO_GL(PFNGLCREATEPROGRAMPROC, glCreateProgram);
    FIREDODO_GL(PFNGLATTACHSHADERPROC, glAttachShader);
    FIREDODO_GL(PFNGLLINKPROGRAMPROC, glLinkProgram);
    FIREDODO_GL(PFNGLGETPROGRAMIVPROC, glGetProgramiv);
    FIREDODO_GL(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog);
    FIREDODO_GL(PFNGLUSEPROGRAMPROC, glUseProgram);
    FIREDODO_GL(PFNGLDELETESHADERPROC, glDeleteShader);
    FIREDODO_GL(PFNGLDELETEPROGRAMPROC, glDeleteProgram);
    FIREDODO_GL(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation);
    FIREDODO_GL(PFNGLUNIFORM1IPROC, glUniform1i);
    FIREDODO_GL(PFNGLUNIFORM1FPROC, glUniform1f);
    FIREDODO_GL(PFNGLUNIFORM2FPROC, glUniform2f);
    FIREDODO_GL(PFNGLUNIFORM4FVPROC, glUniform4fv);
    FIREDODO_GL(PFNGLUNIFORM3FVPROC, glUniform3fv);
    FIREDODO_GL(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv);
    FIREDODO_GL(PFNGLACTIVETEXTUREPROC, glActiveTexture);
    FIREDODO_GL(PFNGLBLENDFUNCSEPARATEPROC, glBlendFuncSeparate);
    FIREDODO_GL(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap);
    FIREDODO_GL(PFNGLGETTEXTUREIMAGEPROC, glGetTextureImage);
    FIREDODO_GL(PFNGLGETTEXTUREPARAMETERIVPROC, glGetTextureParameteriv);
    FIREDODO_GL(PFNGLGETTEXTUREPARAMETERFVPROC, glGetTextureParameterfv);
    FIREDODO_GL(PFNGLGETTEXTURELEVELPARAMETERIVPROC, glGetTextureLevelParameteriv);
    FIREDODO_GL(PFNGLBINDBUFFERPROC, glBindBuffer);
    FIREDODO_GL(PFNGLGENBUFFERSPROC, glGenBuffers);
    FIREDODO_GL(PFNGLDELETEBUFFERSPROC, glDeleteBuffers);
#undef FIREDODO_GL
    GLuint program(const std::string& fragment, const std::string& customVertex = "")
    {
        const std::string vertex = "#version 330 compatibility\n"
            "out vec2 vary_texcoord0; out vec4 vertex_color;\n"
            "void main(){gl_Position=gl_Vertex; vary_texcoord0=gl_MultiTexCoord0.xy; vertex_color=vec4(1);}";
        const std::string sources[2] = {customVertex.empty() ? vertex : "#version 330 compatibility\n" + customVertex,
                                       "#version 330 compatibility\n" + fragment};
        GLuint p = glCreateProgram();
        for (int i = 0; i < 2; ++i)
        {
            GLuint shader = glCreateShader(i == 0 ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
            const char* source = sources[i].c_str(); glShaderSource(shader, 1, &source, nullptr); glCompileShader(shader);
            GLint ok = 0; glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
            if (!ok) { char log[4096] = {}; glGetShaderInfoLog(shader, sizeof(log), nullptr, log); std::cerr << log << '\n'; }
            require(ok != 0, "compile mixed image GLSL"); glAttachShader(p, shader); glDeleteShader(shader);
        }
        glLinkProgram(p); GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) { char log[4096] = {}; glGetProgramInfoLog(p, sizeof(log), nullptr, log); std::cerr << log << '\n'; }
        require(ok != 0, "link mixed image GLSL"); return p;
    }
};

inline GLuint texture(GLint format, int width, int height, GLenum layout, GLenum type, const void* pixels = nullptr)
{
    GLuint id = 0; glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, layout, type, pixels); return id;
}

inline void quad(const Face& f)
{
    glBegin(GL_TRIANGLE_STRIP);
    if (f.customGeometry)
    {
        for (const auto& corner : f.corners) glVertex3fv(corner.data());
    }
    else
    {
        glTexCoord2f(f.normalUV[2],f.normalUV[3]);
        glVertex3f(f.back ? f.right : f.left, f.bottom, f.z);
        glTexCoord2f(f.normalUV[0]+f.normalUV[2],f.normalUV[3]);
        glVertex3f(f.back ? f.left : f.right, f.bottom, f.z);
        glTexCoord2f(f.normalUV[2],f.normalUV[1]+f.normalUV[3]);
        glVertex3f(f.back ? f.right : f.left, f.top, f.z);
        glTexCoord2f(f.normalUV[0]+f.normalUV[2],f.normalUV[1]+f.normalUV[3]);
        glVertex3f(f.back ? f.left : f.right, f.top, f.z);
    }
    glEnd();
}

enum class Fault { None, Viewport, Mirror, DoubleAlpha, Depth, Order, DropFallback, DropPrivate, DropLocalLight, GlareAlpha };

// Controlled environment providers, not a mock of alphaF's lighting equation.
// Both paths execute the production alpha fragment shader, with identical
// deterministic atmosphere/probe/shadow inputs and real point-light evaluation.
inline std::string lightingProviders()
{
    return R"GLSL(
uniform vec4 testEnvironment;
vec3 srgb_to_linear(vec3 c) { return mix(c/12.92, pow((c+0.055)/1.055,vec3(2.4)), step(vec3(0.04045),c)); }
vec3 linear_to_srgb(vec3 c) { return mix(c*12.92,1.055*pow(max(c,vec3(0)),vec3(1.0/2.4))-0.055,step(vec3(0.0031308),c)); }
void mirrorClip(vec3 pos) {}
void waterClip(vec3 pos) {}
void calcAtmosphericVarsLinear(vec3 p, vec3 n, vec3 l, out vec3 sun, out vec3 amb, out vec3 additive, out vec3 atten)
{ sun=vec3(testEnvironment.y); amb=vec3(testEnvironment.x); additive=vec3(0.015,0.02,0.025); atten=vec3(testEnvironment.w); }
void sampleReflectionProbesLegacy(inout vec3 amb,inout vec3 gloss,inout vec3 legacy,vec2 tc,vec3 pos,vec3 norm,float g,float e,bool t,vec3 a)
{ amb += vec3(0.02)*(pos.y+1.0); gloss=vec3(1.2,.8,.5)*(0.7+0.3*norm.z); legacy=vec3(.6,.3,.1)*(0.8+0.2*norm.x); }
// Avoid a discontinuity exactly at the center sample of odd-sized targets:
// tiny float reconstruction differences there are not a lighting regression.
float sampleDirectionalShadow(vec3 pos,vec3 norm,vec2 tc) { return pos.x>0.137?testEnvironment.z:1.0; }
vec4 applySkyAndWaterFog(vec3 pos,vec3 add,vec3 atten,vec4 color) { return vec4(color.rgb*atten+add*(1.0-atten),color.a); }
)GLSL";
}
inline void setLighting(GL& gl, GLuint shader, int scenario)
{
    const float noSpecular[4]={0,0,0,0};
    gl.glUniform4fv(gl.glGetUniformLocation(shader,"specular_color"),1,noSpecular);
    gl.glUniform1f(gl.glGetUniformLocation(shader,"env_intensity"),0);
    gl.glUniform1f(gl.glGetUniformLocation(shader,"emissive_brightness"),0);
    const float identity[16] = {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    gl.glUniformMatrix4fv(gl.glGetUniformLocation(shader,"proj_mat"),1,GL_FALSE,identity);
    gl.glUniformMatrix4fv(gl.glGetUniformLocation(shader,"firedodoInvProjection"),1,GL_FALSE,identity);
    gl.glUniform1f(gl.glGetUniformLocation(shader,"near_clip"),2.f);
    gl.glUniform1f(gl.glGetUniformLocation(shader,"minimum_alpha"),.004f);
    gl.glUniform1i(gl.glGetUniformLocation(shader,"sun_up_factor"),scenario == 1 ? 0 : 1);
    gl.glUniform1i(gl.glGetUniformLocation(shader,"classic_mode"),scenario == 3 ? 1 : 0);
    gl.glUniform1i(gl.glGetUniformLocation(shader,"is_particle"),0);
    const float sun[3]={0,0,1}, moon[3]={.8f,0,.6f};
    gl.glUniform3fv(gl.glGetUniformLocation(shader,"sun_dir"),1,sun);
    gl.glUniform3fv(gl.glGetUniformLocation(shader,"moon_dir"),1,moon);
    const float environments[4][4]={{.15f,.7f,.4f,1},{.03f,.15f,.7f,1},{.04f,0,1,.65f},{.15f,.5f,.4f,.8f}};
    gl.glUniform4fv(gl.glGetUniformLocation(shader,"testEnvironment"),1,environments[scenario]);
    float positions[8][4]={}, directions[8][3]={}, attenuation[8][4]={}, colors[8][3]={};
    for(int i=0;i<8;++i)
    {
        positions[i][2]=2; positions[i][3]=1;
        directions[i][2]=-1;
        attenuation[i][0]=attenuation[i][1]=attenuation[i][2]=1;
    }
    if(scenario==2)
    {
        positions[1][0]=1.5f; positions[1][1]=.5f;
        colors[1][0]=2.f; colors[1][1]=1.f; colors[1][2]=.5f;
    }
    gl.glUniform4fv(gl.glGetUniformLocation(shader,"light_position"),8,positions[0]);
    gl.glUniform3fv(gl.glGetUniformLocation(shader,"light_direction"),8,directions[0]);
    gl.glUniform4fv(gl.glGetUniformLocation(shader,"light_attenuation"),8,attenuation[0]);
    gl.glUniform3fv(gl.glGetUniformLocation(shader,"light_diffuse"),8,colors[0]);
}

inline Pixels diffuseAlphaFixture(bool alpha, bool circular = false)
{
    Pixels p(16*16*4,128);
    for(int y=0;y<16;++y) for(int x=0;x<16;++x)
    {
        const int k=(y*16+x)*4;
        if(alpha)
        {
            p[k]=x<8?30:225; p[k+1]=y<8?190:45; p[k+2]=(x+y)%4<2?220:60;
            p[k+3]=x<6?0:(x<11?static_cast<unsigned char>(y*17):255);
        }
        else p[k+3]=255;
        if (circular)
        {
            const float dx=float(x)+.5f-8.f, dy=float(y)+.5f-8.f;
            const float coverage=std::clamp(6.5f-std::sqrt(dx*dx+dy*dy),0.f,1.f);
            // Red disc with white RGB under transparent texels: deliberately
            // sensitive to filtering/straight-alpha fringes, not a user asset.
            p[k]=220; p[k+1]=coverage>0.f?35:255; p[k+2]=coverage>0.f?12:255;
            p[k+3]=static_cast<unsigned char>(std::round(coverage*255.f));
        }
    }
    return p;
}
inline Pixels specularFixture()
{
    Pixels p(16*16*4);
    for(int y=0;y<16;++y) for(int x=0;x<16;++x)
    {
        const int k=(y*16+x)*4;
        p[k]=x<8?220:40; p[k+1]=y<8?170:60; p[k+2]=110;
        p[k+3]=(x+y)%4<2?60:230;
    }
    return p;
}
inline void setSpecular(GL& gl, GLuint shader, const Face& face)
{
    gl.glUniform1i(gl.glGetUniformLocation(shader,"firedodoSpecularAlpha"),face.specularMapped?1:0);
    gl.glUniform1f(gl.glGetUniformLocation(shader,"firedodoVertexAlpha"),face.color[3]);
    if(face.specularMapped)
    {
        gl.glUniform4fv(gl.glGetUniformLocation(shader,"specular_color"),1,face.specularColor.data());
        gl.glUniform1f(gl.glGetUniformLocation(shader,"env_intensity"),face.environment);
    }
}
inline Pixels image(GL& gl, GLuint direct, GLuint composite, int width, int height,
                    const std::vector<Face>& faces, const std::vector<Raster>& rasters,
                    const std::vector<bool>& admitted, bool mixed, Fault fault,
                    GLuint litComposite = 0, GLuint litDirect = 0, int lightScenario = 0,
                    GLuint normalComposite = 0, GLuint normalDirect = 0, GLuint smoothDirect = 0,
                    bool boundedComposite = false, float backdropAlpha = -1.f)
{
    GLuint framebuffer = 0; gl.glGenFramebuffers(1, &framebuffer); gl.glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    gl.glActiveTexture(GL_TEXTURE0);
    GLuint color = texture(GL_RGBA8, width, height, GL_RGBA, GL_UNSIGNED_BYTE);
    GLuint depth = texture(GL_DEPTH_COMPONENT24, width, height, GL_DEPTH_COMPONENT, GL_FLOAT);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
    require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "mixed image framebuffer complete");
    glViewport(0, 0, width, height); glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);
    glClearColor(.04f,.07f,.10f,1); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.glUseProgram(direct);
    if (backdropAlpha >= 0.f)
    {
        // Same RGB and geometry; vary opacity and matching depth ownership.
        const Face backdrop={-1,-1,1,1,.95f,{.32f,.32f,.32f,backdropAlpha}};
        if (backdropAlpha < 1.f)
        {
            glEnable(GL_BLEND); glDepthMask(GL_FALSE);
            gl.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
        }
        gl.glUniform4fv(gl.glGetUniformLocation(direct,"tint"),1,backdrop.color.data()); quad(backdrop);
        glDisable(GL_BLEND); glDepthMask(GL_TRUE);
    }
    const Face opaque = {-.2f,-.45f,.35f,.55f,-.05f,{.16f,.18f,.20f,1}};
    gl.glUniform4fv(gl.glGetUniformLocation(direct, "tint"), 1, opaque.color.data()); quad(opaque);
    // Snapshot the opaque depth to avoid sampling the framebuffer attachment.
    GLuint sceneDepth = texture(GL_DEPTH_COMPONENT24, width, height, GL_DEPTH_COMPONENT, GL_FLOAT);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
    glDepthMask(GL_FALSE); glEnable(GL_BLEND);
    const float srgb128 = std::pow((128.f / 255.f + .055f) / 1.055f, 2.4f);
    for (size_t ordinal = 0; ordinal < faces.size(); ++ordinal)
    {
        const size_t i = fault == Fault::Order ? faces.size() - 1 - ordinal : ordinal;
        if (mixed && admitted[i] && fault == Fault::DropPrivate) continue;
        GLuint specularMap=0, lightLut=0;
        if (mixed && admitted[i])
        {
            glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
            const bool lit = faces[i].lit;
            const int textureCount = (faces[i].normalMapped || faces[i].specularMapped) ? 5 : (lit ? 4 : 3);
            GLuint textures[5] = {};
            for (int j = 0; j < textureCount; ++j)
            {
                gl.glActiveTexture(GL_TEXTURE0 + j);
                textures[j] = texture(j == 4 ? GL_RG32F : (j == 2 ? GL_R32F : GL_RGBA8), rasters[i].width, rasters[i].height,
                    j == 4 ? GL_RG : (j == 2 ? GL_RED : GL_RGBA), j == 2 || j == 4 ? GL_FLOAT : GL_UNSIGNED_BYTE, rasters[i].planes[j].data());
            }
            gl.glActiveTexture(GL_TEXTURE0+textureCount); glBindTexture(GL_TEXTURE_2D, sceneDepth);
            gl.glActiveTexture(GL_TEXTURE0);
            const GLuint resolve = (faces[i].normalMapped || faces[i].specularMapped) ? normalComposite : (lit ? litComposite : composite);
            gl.glUseProgram(resolve);
            if(faces[i].specularMapped)
            {
                gl.glActiveTexture(GL_TEXTURE6);
                const unsigned char lookup[]={96,96,96,255};
                lightLut=texture(GL_RGBA8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,lookup);
                gl.glUniform1i(gl.glGetUniformLocation(resolve,"lightFunc"),6);
                gl.glActiveTexture(GL_TEXTURE0);
            }
            const float u = rasters[i].u, v = rasters[i].v;
            if (lit)
            {
                setLighting(gl,resolve,lightScenario);
                setSpecular(gl,resolve,faces[i]);
                if(fault==Fault::GlareAlpha) gl.glUniform1f(gl.glGetUniformLocation(resolve,"firedodoVertexAlpha"),1.f);
                if (fault==Fault::DropLocalLight)
                {
                    const float none[24]={};
                    gl.glUniform3fv(gl.glGetUniformLocation(resolve,"light_diffuse"),8,none);
                }
                if(faces[i].normalMapped || faces[i].specularMapped)
                {
                    const float obliqueSun[3]={.2f,.7f,.685565f};
                    gl.glUniform3fv(gl.glGetUniformLocation(resolve,"sun_dir"),1,obliqueSun);
                }
                gl.glUniform1i(gl.glGetUniformLocation(resolve,"firedodoAlbedo"),0);
                gl.glUniform1i(gl.glGetUniformLocation(resolve,"firedodoMaterial"),1);
                gl.glUniform1i(gl.glGetUniformLocation(resolve,"firedodoDepth"),2);
                gl.glUniform1i(gl.glGetUniformLocation(resolve,"firedodoNormal"),3);
                gl.glUniform1i(gl.glGetUniformLocation(resolve,"firedodoSceneDepth"),textureCount);
                if(faces[i].normalMapped || faces[i].specularMapped) gl.glUniform1i(gl.glGetUniformLocation(resolve,"firedodoSourceUV"),4);
                gl.glUniform2f(gl.glGetUniformLocation(resolve,"firedodoUVScale"),u,v);
            }
            else
            {
            gl.glUniform1i(gl.glGetUniformLocation(composite,"diffuseMap"),0);
            gl.glUniform1i(gl.glGetUniformLocation(composite,"materialMap"),1);
            gl.glUniform1i(gl.glGetUniformLocation(composite,"privateDepthMap"),2);
            gl.glUniform1i(gl.glGetUniformLocation(composite,"sceneDepthMap"),3);
            gl.glUniform1i(gl.glGetUniformLocation(composite,"previewMode"),7);
            gl.glUniform2f(gl.glGetUniformLocation(composite,"privateUVScale"),u,v);
            gl.glUniform1f(gl.glGetUniformLocation(composite,"screenCompositeOpacity"),1);
            gl.glUniform1f(gl.glGetUniformLocation(composite,"screenDepthTolerance"),fault == Fault::Depth ? 1.f : .00001f);
            }
            gl.glBlendFuncSeparate(lit || fault == Fault::DoubleAlpha ? GL_SRC_ALPHA : GL_ONE,
                                  GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
            {
                FiredodoScopedGLViewport guard(0,0,width,height);
                const float leftU = fault == Fault::Mirror ? u : 0;
                const float rightU = fault == Fault::Mirror ? 0 : u;
                int rect[4]{};
                float lo[3]={faces[i].left,faces[i].bottom,faces[i].z};
                float hi[3]={faces[i].right,faces[i].top,faces[i].z};
                if(faces[i].customGeometry)
                {
                    for(unsigned axis=0;axis<3;++axis)
                    {
                        lo[axis]=hi[axis]=faces[i].corners[0][axis];
                        for(const auto& corner:faces[i].corners)
                        { lo[axis]=std::min(lo[axis],corner[axis]); hi[axis]=std::max(hi[axis],corner[axis]); }
                    }
                }
                const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
                const bool bounded=boundedComposite && firedodo_bridge::liveCompositeRect(lo,hi,identity,width,height,rect);
                if(bounded) { ++boundedImageDraws; if(rect[2]*rect[3]<width*height) ++reducedImageDraws; }
                std::optional<FiredodoCompositeScissorBox> box;
                if(bounded) { box.emplace(rect); glEnable(GL_SCISSOR_TEST); }
                glBegin(GL_TRIANGLE_STRIP);
                glTexCoord2f(leftU,v); glVertex2f(-1,-1); glTexCoord2f(rightU,v); glVertex2f(1,-1);
                glTexCoord2f(leftU,0); glVertex2f(-1,1); glTexCoord2f(rightU,0); glVertex2f(1,1); glEnd();
                if(bounded) glDisable(GL_SCISSOR_TEST);
            }
            if (fault == Fault::Viewport) glViewport(0,0,storageWidth,storageHeight);
            glDeleteTextures(textureCount,textures); glEnable(GL_DEPTH_TEST); glEnable(GL_CULL_FACE);
        }
        else
        {
            if (mixed && fault == Fault::DropFallback) continue;
            const GLuint surfaceShader = (faces[i].normalMapped || faces[i].specularMapped) ?
                (!faces[i].normalMapped && smoothDirect ? smoothDirect : normalDirect) : (faces[i].lit ? litDirect : direct);
            gl.glUseProgram(surfaceShader);
            auto tint = faces[i].color;
            GLuint diffuse = 0, normalMap = 0;
            if(faces[i].lit)
            {
                setLighting(gl,surfaceShader,lightScenario);
                setSpecular(gl,surfaceShader,faces[i]);
                gl.glUniform4fv(gl.glGetUniformLocation(surfaceShader,"testSpecUV"),1,faces[i].specularUV.data());
                gl.glUniform4fv(gl.glGetUniformLocation(surfaceShader,"testDiffuseUV"),1,faces[i].diffuseUV.data());
                gl.glUniform1i(gl.glGetUniformLocation(surfaceShader,"testDiffuseTexture"),faces[i].diffuseTextureAlpha?1:0);
                const float rect[]={faces[i].left,faces[i].bottom,faces[i].right-faces[i].left,faces[i].top-faces[i].bottom};
                gl.glUniform4fv(gl.glGetUniformLocation(surfaceShader,"testRect"),1,rect);
                if (fault==Fault::DropLocalLight)
                {
                    const float none[24]={};
                    gl.glUniform3fv(gl.glGetUniformLocation(surfaceShader,"light_diffuse"),8,none);
                }
                if(faces[i].normalMapped || faces[i].specularMapped)
                {
                    const float obliqueSun[3]={.2f,.7f,.685565f};
                    gl.glUniform3fv(gl.glGetUniformLocation(surfaceShader,"sun_dir"),1,obliqueSun);
                }
                gl.glUniform4fv(gl.glGetUniformLocation(surfaceShader,"tint"),1,tint.data());
                auto n=faces[i].normal; float length=0;
                for(int j=0;j<3;++j) { n[j]*=faces[i].normalScale[j]; length+=n[j]*n[j]; }
                for(float& value:n) value/=std::sqrt(length);
                gl.glUniform3fv(gl.glGetUniformLocation(surfaceShader,"testNormal"),1,n.data());
                if(faces[i].normalMapped)
                {
                    auto t=faces[i].tangent; float tl=0;
                    for(int j=0;j<3;++j) { t[j]*=faces[i].normalScale[j]; tl+=t[j]*t[j]; }
                    for(int j=0;j<3;++j) t[j]/=std::sqrt(tl);
                    gl.glUniform4fv(gl.glGetUniformLocation(surfaceShader,"testTangent"),1,t.data());
                    Pixels normalPixels(16*16*4);
                    for(int y=0;y<16;++y) for(int x=0;x<16;++x)
                    {
                        const int at=(y*16+x)*4;
                        normalPixels[at]=x<8 ? 218 : 38; normalPixels[at+1]=y<8 ? 192 : 64;
                        normalPixels[at+2]=218; normalPixels[at+3]=faces[i].specularMapped ? (x<8?70:210) : 255;
                    }
                    gl.glActiveTexture(GL_TEXTURE1);
                    normalMap=texture(GL_RGBA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,normalPixels.data());
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
                    if (faces[i].normalAnisotropy > 0.f)
                    {
                        gl.glGenerateMipmap(GL_TEXTURE_2D);
                        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
                        glTexParameterf(GL_TEXTURE_2D,0x84FE,faces[i].normalAnisotropy);
                    }
                    gl.glUniform1i(gl.glGetUniformLocation(surfaceShader,"bumpMap"),1);
                }
                gl.glActiveTexture(GL_TEXTURE0);
                const unsigned char texel[4]={128,128,128,255};
                if(faces[i].diffuseTextureAlpha)
                {
                    const auto pixels=diffuseAlphaFixture(true,faces[i].circularAlphaFixture);
                    diffuse=texture(GL_RGBA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
                    gl.glGenerateMipmap(GL_TEXTURE_2D);
                    glTexParameterf(GL_TEXTURE_2D,0x84FE,std::max(1.f,faces[i].normalAnisotropy));
                }
                else diffuse=texture(GL_RGBA8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,texel);
                gl.glUniform1i(gl.glGetUniformLocation(surfaceShader,"diffuseMap"),0);
                if(faces[i].normalMapped || faces[i].specularMapped)
                {
                    gl.glActiveTexture(GL_TEXTURE2);
                    const auto pixels=specularFixture();
                    specularMap=texture(GL_RGBA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
                    gl.glGenerateMipmap(GL_TEXTURE_2D);
                    glTexParameterf(GL_TEXTURE_2D,0x84FE,std::max(1.f,faces[i].normalAnisotropy));
                    gl.glUniform1i(gl.glGetUniformLocation(surfaceShader,"specularMap"),2);
                    gl.glActiveTexture(GL_TEXTURE6);
                    const unsigned char lookup[]={96,96,96,255};
                    lightLut=texture(GL_RGBA8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,lookup);
                    gl.glUniform1i(gl.glGetUniformLocation(surfaceShader,"lightFunc"),6);
                    gl.glActiveTexture(GL_TEXTURE0);
                }
            }
            else
            {
                for (int j = 0; j < 3; ++j) tint[j] *= srgb128;
                gl.glUniform4fv(gl.glGetUniformLocation(direct,"tint"),1,tint.data());
            }
            gl.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
            quad(faces[i]);
            if(diffuse) glDeleteTextures(1,&diffuse);
            if(normalMap) glDeleteTextures(1,&normalMap);
        }
        if(specularMap) glDeleteTextures(1,&specularMap);
        if(lightLut) glDeleteTextures(1,&lightLut);
    }
    Pixels pixels(size_t(width)*height*4); glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    require(glGetError() == GL_NO_ERROR, "mixed image OpenGL error");
    gl.glUseProgram(0); gl.glBindFramebuffer(GL_FRAMEBUFFER,0);
    glDeleteTextures(1,&sceneDepth); glDeleteTextures(1,&color); glDeleteTextures(1,&depth);
    gl.glDeleteFramebuffers(1,&framebuffer);
    if(mixed && fault==Fault::None && !boundedComposite)
    {
        const auto clipped=image(gl,direct,composite,width,height,faces,rasters,admitted,mixed,fault,
            litComposite,litDirect,lightScenario,normalComposite,normalDirect,smoothDirect,true,backdropAlpha);
        require(pixels==clipped,"bounded composite must equal full-screen image byte-for-byte, including alpha");
    }
    return pixels;
}

inline size_t mismatches(const Pixels& reference, const Pixels& actual, int width, int height)
{
    size_t bad = 0;
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x)
    {
        // Include silhouette-adjacent pixels: a missing alpha layer here exposes
        // the background as a fringe, even when foreground interiors are correct.
        bool different = false;
        for (int c = 0; c < 4; ++c)
        {
            const size_t at = (size_t(y)*width+x)*4+c;
            different |= std::abs(int(reference[at])-int(actual[at])) > 3;
        }
        if (different) ++bad;
    }
    return bad;
}
inline void save(const char* name, const Pixels& pixels, int width, int height)
{
    std::ofstream out(std::string("build-vc170-64/mixed-image-")+name+".ppm",std::ios::binary);
    require(bool(out), "open mixed image diagnostic"); out << "P6\n" << width << ' ' << height << "\n255\n";
    for (int y = height-1; y >= 0; --y) for (int x = 0; x < width; ++x)
        out.write(reinterpret_cast<const char*>(pixels.data()+(size_t(y)*width+x)*4),3);
    require(bool(out), "write mixed image diagnostic");
}
#include "firedodo_common_return_image_test.h"
#include "firedodo_gl_load_test.h"
#include "firedodo_pair_acquire_interop_test.h"
#include "firedodo_three_acquire_test.h"
#include "firedodo_queue_chain_test.h"

inline void run(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12RootSignature* root,
                ID3D12PipelineState* pso, ID3D12DescriptorHeap* srv, ID3D12PipelineState* straightPso,
                const char* skyReplayPath=nullptr,const char* starReplayPath=nullptr)
{
    std::cout << "Running mixed D3D12/OpenGL image regression (CPU transfer, hidden window)..." << std::endl;
    HiddenGL context; GL gl;
    firedodo_native_test::runDxgiPresentConsumer(device,queue);
    firedodo_native_test::runCloudImages(device,queue,gl);
    if(skyReplayPath) {
        firedodo_native_test::runCapturedCloudImages(device,queue,gl,skyReplayPath);
        firedodo_native_test::runCapturedSkyHazeImages(device,queue,gl,skyReplayPath);
    }
    if(starReplayPath) firedodo_native_test::runCapturedSkyStarImages(device,queue,gl,starReplayPath);
    {
        const std::vector<float> expected = {2.f,.25f,.5f,.125f, .1f,3.f,.8f,.75f};
        const GLuint source = texture(GL_RGBA32F,2,1,GL_RGBA,GL_FLOAT,expected.data());
        const std::vector<float> expectedDepth = {.25f,.75f};
        const GLuint depthSource = texture(GL_DEPTH_COMPONENT32F,2,1,GL_DEPTH_COMPONENT,
            GL_FLOAT,expectedDepth.data());
        const std::vector<float> expectedRed = {0.f,1.f};
        const GLuint redSource = texture(GL_R32F,2,1,GL_RED,GL_FLOAT,expectedRed.data());
        GLuint fbos[2]={}; gl.glGenFramebuffers(2,fbos);
        gl.glBindFramebuffer(GL_FRAMEBUFFER,fbos[0]);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,source,0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glReadBuffer(GL_NONE);
        gl.glBindFramebuffer(GL_READ_FRAMEBUFFER,fbos[1]);
        glReadBuffer(GL_NONE);
        glBindTexture(GL_TEXTURE_2D,0);
        GLuint pbo=0; gl.glGenBuffers(1,&pbo); gl.glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo);
        glPixelStorei(GL_PACK_ROW_LENGTH,17); glPixelStorei(GL_PACK_SKIP_PIXELS,3);
        glPixelStorei(GL_PACK_SKIP_ROWS,2); glPixelStorei(GL_PACK_SWAP_BYTES,GL_TRUE);
        for (GLuint sourceId : {source,GLuint(0)})
        {
            int w=2,h=1; std::vector<float> actual;
            require(firedodo_alpha_capture::readRGBA(gl,w,h,sourceId,actual),"alpha diagnostic readback");
            require(actual==expected && w==2 && h==1,"alpha diagnostic preserves HDR RGB and fractional alpha");
            GLint value=0;
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&value); require(GLuint(value)==pbo,"capture restores PBO");
            glGetIntegerv(GL_PACK_ROW_LENGTH,&value); require(value==17,"capture restores row length");
            glGetIntegerv(GL_PACK_SKIP_PIXELS,&value); require(value==3,"capture restores pixel offset");
            glGetIntegerv(GL_PACK_SKIP_ROWS,&value); require(value==2,"capture restores row offset");
            glGetIntegerv(GL_PACK_SWAP_BYTES,&value); require(value==GL_TRUE,"capture restores byte order");
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&value); require(value==0,"capture restores texture binding");
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&value); require(GLuint(value)==fbos[1],"capture restores read FBO");
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&value); require(GLuint(value)==fbos[0],"capture preserves draw FBO");
            glGetIntegerv(GL_READ_BUFFER,&value); require(value==GL_NONE,"capture preserves original read selector");
            gl.glBindFramebuffer(GL_READ_FRAMEBUFFER,fbos[0]);
            glGetIntegerv(GL_READ_BUFFER,&value); require(value==GL_NONE,"capture restores target read selector");
            gl.glBindFramebuffer(GL_READ_FRAMEBUFFER,fbos[1]);
        }
        int depthWidth=2,depthHeight=1; std::vector<float> actualDepth;
        require(firedodo_alpha_capture::readDepth(gl,depthWidth,depthHeight,depthSource,actualDepth)
            && actualDepth==expectedDepth && depthWidth==2 && depthHeight==1,
            "depth diagnostic preserves normalized float samples");
        GLint depthState=0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&depthState); require(GLuint(depthState)==pbo,"depth capture restores PBO");
        glGetIntegerv(GL_PACK_ROW_LENGTH,&depthState); require(depthState==17,"depth capture restores row length");
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&depthState); require(depthState==0,"depth capture restores texture binding");
        require(!firedodo_alpha_capture::readDepth(gl,depthWidth,depthHeight,0,actualDepth)
            && actualDepth.empty(),"depth capture requires an identified texture attachment");
        int redWidth=2,redHeight=1; std::vector<float> actualRed;
        require(firedodo_alpha_capture::readRed(gl,redWidth,redHeight,redSource,actualRed) &&
            actualRed==expectedRed && redWidth==2 && redHeight==1,
            "single-channel diagnostic preserves normalized mask samples");
        int w=16777217,h=1; std::vector<float> rejected;
        require(!firedodo_alpha_capture::readRGBA(gl,w,h,0,rejected) && rejected.empty(),"capture rejects oversized allocation");
        glPixelStorei(GL_PACK_ROW_LENGTH,0); glPixelStorei(GL_PACK_SKIP_PIXELS,0);
        glPixelStorei(GL_PACK_SKIP_ROWS,0); glPixelStorei(GL_PACK_SWAP_BYTES,GL_FALSE);
        gl.glBindBuffer(GL_PIXEL_PACK_BUFFER,0); gl.glDeleteBuffers(1,&pbo);
        gl.glBindFramebuffer(GL_FRAMEBUFFER,0); gl.glDeleteFramebuffers(2,fbos);
        glDeleteTextures(1,&source);
        glDeleteTextures(1,&depthSource);
        glDeleteTextures(1,&redSource);
        require(glGetError()==GL_NO_ERROR,"alpha readback must not introduce GL errors");
        std::cout << "[PASS] Alpha/depth/mask capture: HDR/alpha, normalized depth and single-channel preservation, pack/PBO/texture/FBO restoration and size guard" << std::endl;
    }
    testDelayedReturnQueueChain(device,queue);
    testPairAcquireInterop(device,queue);
    testThreeAcquireInterop(device,queue);
    // Warm up both object topologies, then repeat ABBA with identical work.
    for (int topology : {0,1,0,1,1,0,0,1,1,0})
        testPairAcquireInterop(device,queue,false,false,false,topology);
    // Same workload: A submits D3D before independent GL load, B after it.
    // First A/B are warmup; then two ABBA blocks. No runtime viewer change.
    for (int order : {0,1,0,1,1,0,0,1,1,0})
        testPairAcquireInterop(device,queue,false,false,false,0,order);
    // Warmup A/B then ABBA: same load/order/format/ownership, different size.
    for (bool fullSize : {false,true,false,true,true,false})
        testPairAcquireInterop(device,queue,false,false,false,0,1,
            fullSize ? 2228u : 128u, fullSize ? 1147u : 128u, true);
    testPairAcquireInterop(device,queue,true);
    testPairAcquireInterop(device,queue,true,true);
    testPairAcquireInterop(device,queue,true,false,true);
    testPairAcquireInterop(device,queue,true,true,true);
    {
        // Real external-semaphore round trip. Unlike the image fixtures below,
        // this exercises GL/D3D12 shared-fence ordering without CPU pixel copies.
        const auto generate=reinterpret_cast<PFNGLGENSEMAPHORESEXTPROC>(wglGetProcAddress("glGenSemaphoresEXT"));
        const auto remove=reinterpret_cast<PFNGLDELETESEMAPHORESEXTPROC>(wglGetProcAddress("glDeleteSemaphoresEXT"));
        const auto importFence=reinterpret_cast<PFNGLIMPORTSEMAPHOREWIN32HANDLEEXTPROC>(wglGetProcAddress("glImportSemaphoreWin32HandleEXT"));
        const auto setValue=reinterpret_cast<PFNGLSEMAPHOREPARAMETERUI64VEXTPROC>(wglGetProcAddress("glSemaphoreParameterui64vEXT"));
        const auto wait=reinterpret_cast<PFNGLWAITSEMAPHOREEXTPROC>(wglGetProcAddress("glWaitSemaphoreEXT"));
        const auto signal=reinterpret_cast<PFNGLSIGNALSEMAPHOREEXTPROC>(wglGetProcAddress("glSignalSemaphoreEXT"));
        require(generate && remove && importFence && setValue && wait && signal,
                "external semaphore entry points for three-slot round trip");
        std::array<ComPtr<ID3D12Fence>,3> shared;
        GLuint semaphores[3]={}; generate(3,semaphores);
        for (unsigned slot=0; slot<3; ++slot)
        {
            require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&shared[slot]))),
                    "create shared GL/D3D12 test fence");
            HANDLE handle=nullptr;
            require(SUCCEEDED(device->CreateSharedHandle(shared[slot].Get(),nullptr,GENERIC_ALL,nullptr,&handle)),
                    "export GL/D3D12 test fence");
            importFence(semaphores[slot],GL_HANDLE_TYPE_D3D12_FENCE_EXT,handle);
            CloseHandle(handle);
            require(glGetError()==GL_NO_ERROR,"import GL/D3D12 test fence");
        }
        ComPtr<ID3D12Fence> completed;
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&completed))),
                "create round-trip completion fence");
        for (unsigned cycle=0; cycle<8; ++cycle)
        {
            for (unsigned slot=0; slot<3; ++slot)
            {
                const GLuint64 previousRelease=2*cycle, ready=previousRelease+1, release=ready+1;
                if (previousRelease)
                    require(SUCCEEDED(queue->Wait(shared[slot].Get(),previousRelease)),"queue wait for prior GL release");
                require(SUCCEEDED(queue->Signal(shared[slot].Get(),ready)),"D3D12 ready signal");
                setValue(semaphores[slot],GL_D3D12_FENCE_VALUE_EXT,&ready);
                wait(semaphores[slot],0,nullptr,0,nullptr,nullptr);
                glClear(GL_COLOR_BUFFER_BIT);
                setValue(semaphores[slot],GL_D3D12_FENCE_VALUE_EXT,&release);
                signal(semaphores[slot],0,nullptr,0,nullptr,nullptr);
                // SignalSemaphoreEXT implicitly flushes. Deliberately no
                // glFlush/glFinish/SwapBuffers or blocking GL readback here.
                require(glGetError()==GL_NO_ERROR,"GL semaphore round trip");
                require(SUCCEEDED(queue->Wait(shared[slot].Get(),release)),"D3D12 wait for GL consumer");
            }
            require(SUCCEEDED(queue->Signal(completed.Get(),cycle+1)),"round-trip completion signal");
            const ULONGLONG start=GetTickCount64();
            while (completed->GetCompletedValue()<cycle+1 && GetTickCount64()-start<5000) Sleep(1);
            require(completed->GetCompletedValue()==cycle+1,"GL release did not reach D3D12 without extra flush");
            for (const auto& fence:shared)
                require(fence->GetCompletedValue()==2*(cycle+1),"shared fence release sequence mismatch");
        }
        remove(3,semaphores);
        require(glGetError()==GL_NO_ERROR,"external semaphore cleanup");
        std::cout << "[PASS] Three-slot D3D12/GL shared-fence round trip: 8 cycles, implicit signal flush, no extra GL drain" << std::endl;
    }
    {
        const auto counter=reinterpret_cast<PFNGLQUERYCOUNTERPROC>(wglGetProcAddress("glQueryCounter"));
        const auto generate=reinterpret_cast<PFNGLGENQUERIESPROC>(wglGetProcAddress("glGenQueries"));
        const auto remove=reinterpret_cast<PFNGLDELETEQUERIESPROC>(wglGetProcAddress("glDeleteQueries"));
        const auto available=reinterpret_cast<PFNGLGETQUERYOBJECTIVPROC>(wglGetProcAddress("glGetQueryObjectiv"));
        const auto result=reinterpret_cast<PFNGLGETQUERYOBJECTUI64VPROC>(wglGetProcAddress("glGetQueryObjectui64v"));
        require(counter && generate && remove && available && result,"GL timestamp entry points");
        GLuint queries[2]={}; generate(2,queries);
        counter(queries[0],GL_TIMESTAMP); glClear(GL_COLOR_BUFFER_BIT); counter(queries[1],GL_TIMESTAMP);
        glFlush();
        GLint done=0; const ULONGLONG start=GetTickCount64();
        do { available(queries[1],GL_QUERY_RESULT_AVAILABLE,&done); if(!done) Sleep(1); }
        while(!done && GetTickCount64()-start<5000);
        require(done!=0,"GL timestamp asynchronous completion");
        GLuint64 first=0,last=0; result(queries[0],GL_QUERY_RESULT,&first); result(queries[1],GL_QUERY_RESULT,&last);
        require(last>=first && glGetError()==GL_NO_ERROR,"ordered GL GPU timestamps");
        remove(2,queries);
        std::cout<<"[PASS] OpenGL timestamp availability and completed-only retrieval"<<std::endl;
    }
    std::cout << "  GL renderer: " << glGetString(GL_RENDERER) << std::endl;
    std::ifstream file("indra/newview/app_settings/shaders/class1/interface/firedodo_gbuffer_previewF.glsl");
    require(bool(file), "read runtime composite shader (run from repository root)");
    const std::string source((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const GLuint composite = gl.program(source);
    const GLuint direct = gl.program("uniform vec4 tint; out vec4 frag_color; void main(){frag_color=tint;}");
    std::ifstream litFile("indra/newview/app_settings/shaders/class2/deferred/alphaF.glsl");
    require(bool(litFile),"read production alpha lighting shader");
    const std::string alphaSource((std::istreambuf_iterator<char>(litFile)),std::istreambuf_iterator<char>());
    const std::string litReferenceVertex=R"GLSL(
uniform vec4 tint; uniform vec3 testNormal; uniform float near_clip;
out vec3 vary_fragcoord; out vec3 vary_position; out vec2 vary_texcoord0; out vec3 vary_norm; out vec4 vertex_color;
void main() { gl_Position=gl_Vertex; vary_position=gl_Vertex.xyz; vary_norm=testNormal;
vary_fragcoord=gl_Vertex.xyz+vec3(0,0,near_clip); vary_texcoord0=vec2(0.5); vertex_color=tint; }
)GLSL";
    const GLuint litComposite=gl.program("#define FIREDODO_LIT_ALPHA 1\n#define HAS_SUN_SHADOW 1\n"+lightingProviders()+alphaSource);
    const GLuint litDirect=gl.program("#define USE_DIFFUSE_TEX 1\n#define USE_VERTEX_COLOR 1\n#define HAS_SUN_SHADOW 1\n"+
        lightingProviders()+alphaSource,litReferenceVertex);
    std::ifstream materialFile("indra/newview/app_settings/shaders/class3/deferred/materialF.glsl");
    require(bool(materialFile),"read production material lighting shader");
    const std::string materialSource((std::istreambuf_iterator<char>(materialFile)),std::istreambuf_iterator<char>());
    // Specular is explicitly disabled by admission and uniforms in this first
    // material path. Probe providers are deterministic fixtures, not live probes.
    const std::string materialProviders=lightingProviders()+R"GLSL(
void applyGlossEnv(inout vec3 c,vec3 e,vec4 s,vec3 p,vec3 n) { c+=e*s.rgb*s.a; }
void applyLegacyEnv(inout vec3 c,vec3 e,vec4 s,vec3 p,vec3 n,float i) { c=mix(c,e,i); }
void calcHalfVectors(vec3 lv,vec3 n,vec3 v,out vec3 h,out vec3 l,out float nh,out float nl,out float nv,out float vh,out float d)
{ l=normalize(lv); h=normalize(l+v); nh=dot(n,h); nl=dot(n,l); nv=dot(n,v); vh=dot(v,h); d=length(lv); }
)GLSL";
    const std::string normalReferenceVertex=R"GLSL(
uniform vec4 tint; uniform vec3 testNormal; uniform vec4 testTangent;
out vec3 vary_position; out vec3 vary_normal; out vec3 vary_tangent; flat out float vary_sign;
out vec2 vary_texcoord0; out vec2 vary_texcoord1; out vec2 vary_texcoord2; out vec4 vertex_color;
uniform vec4 testSpecUV; uniform vec4 testRect;
uniform vec4 testDiffuseUV; uniform int testDiffuseTexture;
void main() { gl_Position=gl_Vertex; vary_position=gl_Vertex.xyz; vary_normal=testNormal;
vary_tangent=testTangent.xyz; vary_sign=testTangent.w; vary_texcoord0=testDiffuseTexture!=0?(gl_Vertex.xy-testRect.xy)/testRect.zw*testDiffuseUV.xy+testDiffuseUV.zw:vec2(8.5/16.0);
vary_texcoord1=gl_MultiTexCoord0.xy; vary_texcoord2=(gl_Vertex.xy-testRect.xy)/testRect.zw*testSpecUV.xy+testSpecUV.zw; vertex_color=tint; }
)GLSL";
    const GLuint normalComposite=gl.program("#define FIREDODO_NORMAL_ALPHA 1\n#define DIFFUSE_ALPHA_MODE 1\n#define HAS_SUN_SHADOW 1\n"+materialProviders+materialSource);
    std::string expandedDepthSource=materialSource;
    const std::string depthTest="if (privateDepth > sceneDepth + 0.00001) discard;";
    const auto depthTestAt=expandedDepthSource.find(depthTest);
    require(depthTestAt!=std::string::npos,"locate replacement depth test for silhouette negative control");
    expandedDepthSource.insert(depthTestAt,
        "for (int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) "
        "sceneDepth=min(sceneDepth,texelFetch(firedodoSceneDepth,"
        "clamp(scenePixel+ivec2(x,y),ivec2(0),sceneSize-ivec2(1)),0).r);\n");
    const GLuint expandedDepthComposite=gl.program("#define FIREDODO_NORMAL_ALPHA 1\n#define DIFFUSE_ALPHA_MODE 1\n#define HAS_SUN_SHADOW 1\n"+materialProviders+expandedDepthSource);
    const GLuint normalDirect=gl.program("#define HAS_SPECULAR_MAP 1\n#define HAS_NORMAL_MAP 1\n#define DIFFUSE_ALPHA_MODE 1\n#define HAS_SUN_SHADOW 1\n"+materialProviders+materialSource,normalReferenceVertex);
    const GLuint smoothDirect=gl.program("#define HAS_SPECULAR_MAP 1\n#define DIFFUSE_ALPHA_MODE 1\n#define HAS_SUN_SHADOW 1\n"+materialProviders+materialSource,normalReferenceVertex);
    PrivateRaster raster(device,queue,root,pso,srv,storageWidth,storageHeight,straightPso);
    const int sizes[3][2] = {{160,120},{93,69},{127,83}};
    {
        // Real GL source-over regression for the runtime consumption protocol.
        // Failure injection models admission/release outcomes, not GL driver
        // errors. The full viewer state-restoration path still needs live QA.
        const auto protocolImage = [&](int failAt, bool afterComposite, bool lease, bool replayBug)
        {
            constexpr int side = 32;
            GLuint fbo=0; gl.glGenFramebuffers(1,&fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
            gl.glActiveTexture(GL_TEXTURE0);
            GLuint color=texture(GL_RGBA8,side,side,GL_RGBA,GL_UNSIGNED_BYTE);
            gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
            require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"pair protocol framebuffer");
            glViewport(0,0,side,side); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
            glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glEnable(GL_BLEND);
            gl.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
            glClearColor(.04f,.07f,.1f,1); glClear(GL_COLOR_BUFFER_BIT);
            const std::array<Face,3> faces={{
                {-.9f,-.9f,.8f,.8f,0,{1,.1f,.2f,.5f}},
                {-.7f,-.7f,.9f,.9f,0,{.1f,.2f,1,.7f}},
                {-.4f,-.4f,.4f,.4f,0,{.2f,1,.1f,.4f}}}};
            const auto draw = [&](unsigned i)
            {
                gl.glUseProgram(direct);
                gl.glUniform4fv(gl.glGetUniformLocation(direct,"tint"),1,faces[i].color.data());
                quad(faces[i]);
            };
            const auto present = [&](unsigned i)
            {
                const bool failed = failAt==static_cast<int>(i);
                if (failed && !afterComposite) return firedodo_bridge::LivePresentationOutcome{false,false};
                draw(i);
                return firedodo_bridge::LivePresentationOutcome{!failed,!replayBug || !failed};
            };
            for (unsigned i=0;i<faces.size();++i)
            {
                if (i==0 && failAt!=-2)
                {
                    const auto result=firedodo_bridge::presentLivePair(
                        [&]() { return present(0); }, [&]() { return lease; }, [&]() { return present(1); });
                    if (result.consumed) { i+=result.consumed-1; continue; }
                }
                draw(i);
            }
            Pixels pixels(side*side*4);
            glReadPixels(0,0,side,side,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            gl.glBindFramebuffer(GL_FRAMEBUFFER,0); gl.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&color);
            return pixels;
        };
        const auto reference=protocolImage(-2,false,false,false);
        for (int failed : {-1,0,1}) for (bool after : {false,true}) for (bool lease : {false,true})
            require(protocolImage(failed,after,lease,false)==reference,
                "grouped alpha preserves pixels after first/second pre/post-composite failure and lease rejection");
        require(protocolImage(0,true,true,true)!=reference && protocolImage(1,true,true,true)!=reference,
            "alpha image detects replay of first or second committed composite");
        std::cout<<"[PASS] Pair presentation GL images: 12 success/failure/lease cases, following GL draw, two duplicate-replay negative controls"<<std::endl;
    }
    {
        PrivateRaster second(device,queue,root,pso,srv,storageWidth,storageHeight,straightPso);
        for (bool split : {false,true})
        for (const auto& size : sizes) for (unsigned mode=0; mode<4; ++mode) for (unsigned order=0; order<2; ++order)
        {
            std::vector<Face> faces={
                {-.75f,-.75f,.75f,.75f,.5f,{1,.1f,.2f,.5f}},
                {-.5f,-.5f,.5f,.5f,.25f,{.1f,.2f,1,.7f}}};
            for (auto& face : faces)
            {
                face.lit=mode!=0; face.normalMapped=mode==2; face.specularMapped=mode==3;
            }
            if(order) std::swap(faces[0],faces[1]);
            const auto a=raster.draw(faces[0],size[0],size[1]);
            const auto b=second.draw(faces[1],size[0],size[1]);
            const auto pair=PrivateRaster::drawPair(raster,second,faces[0],faces[1],size[0],size[1],split);
            require(pair[0].planes==a.planes && pair[1].planes==b.planes &&
                pair[0].u==a.u && pair[1].v==b.v,
                "paired fullbright/lit/normal/specular rasters equal separate submissions byte-for-byte");
            if(mode==0)
            {
                const std::vector<Raster> payload={pair[0],pair[1]};
                const std::vector<bool> admitted={true,true};
                const auto reference=image(gl,direct,composite,size[0],size[1],faces,payload,admitted,false,Fault::None);
                const auto actual=image(gl,direct,composite,size[0],size[1],faces,payload,admitted,true,Fault::None);
                require(mismatches(reference,actual,size[0],size[1])==0,
                    "paired outputs compose at original alpha boundaries in either order");
            }
        }
        std::cout<<"[PASS] Paired image regression: 48 batch/split material/order/size pairs, 12 GL overlap comparisons"<<std::endl;
        require(boundedImageDraws>0 && reducedImageDraws>0,"image regression exercises genuinely reduced scissor rectangles");
        std::cout<<"[PASS] Bounded/full-screen exact RGBA comparison active, including reduced rectangles"<<std::endl;
    }
    unsigned cases = 0, litCases = 0;
    for (const auto& size : sizes) for (int frame = 0; frame < 4; ++frame)
    {
        const int width = size[0], height = size[1];
        std::vector<Face> faces = {
            {-.85f,-.7f,.6f,.8f,.7f,{1,.1f,.2f,.5f}},
            {-.6f,-.5f,.9f,.6f,.5f,{.1f,1,.2f,.35f},false},
            {-.7f,-.8f,.45f,.7f,.3f,{.1f,.2f,1,.65f}},
            {-.3f,-.7f,.8f,.8f,.1f,{1,.2f,.8f,.4f},false},
            {-.8f,-.3f,.5f,.9f,-.15f,{.2f,1,1,.55f}},
            {-.5f,-.8f,.9f,.3f,-.35f,{1,1,.1f,.45f}},
            {-.9f,-.2f,.3f,.85f,-.55f,{1,.4f,.1f,.3f}}
        };
        const float shift = float(frame-1)*.05f;
        // Snap edges to pixel boundaries so the oracle is not driver tie-breaking.
        auto snap = [](float n, int extent) { return std::round((n+1.f)*.5f*extent)*2.f/extent-1.f; };
        for (auto& f : faces)
        {
            f.left=snap(f.left+shift,width); f.right=snap(f.right+shift,width);
            f.bottom=snap(f.bottom-shift,height); f.top=snap(f.top-shift,height);
        }
        faces[2].back = frame == 3;
        std::vector<bool> admitted(faces.size()); std::vector<Raster> rasters(faces.size());
        size_t compatibleOrdinal = 0, privateCount = 0;
        for (size_t i = 0; i < faces.size(); ++i)
        {
            admitted[i]=firedodo_bridge::liveSceneReplacementDrawAdmitted(faces[i].compatible,compatibleOrdinal,3);
            if (faces[i].compatible) ++compatibleOrdinal;
            if (admitted[i]) { ++privateCount; rasters[i]=raster.draw(faces[i],width,height); }
        }
        require(privateCount == 3 && !admitted[5] && !admitted[6], "three private draws and two capacity fallbacks");
        const auto reference=image(gl,direct,composite,width,height,faces,rasters,admitted,false,Fault::None);
        const auto actual=image(gl,direct,composite,width,height,faces,rasters,admitted,true,Fault::None);
        const size_t bad=mismatches(reference,actual,width,height);
        std::cout << "  " << width << 'x' << height << " frame=" << frame << " mismatched pixels=" << bad << std::endl;
        if (bad || (width == 93 && frame == 1))
        {
            save("reference",reference,width,height); save("actual",actual,width,height);
            Pixels diff=actual;
            for (size_t i=0;i<diff.size();++i) diff[i]=static_cast<unsigned char>((std::min)(255,std::abs(int(reference[i])-int(actual[i]))*8));
            save("difference",diff,width,height);
        }
        require(bad == 0, "mixed image differs from pure OpenGL reference (diagnostic PPMs in build-vc170-64)");
        if (width == 93 && frame == 1)
        {
            const Fault faults[] = {Fault::Viewport,Fault::Mirror,Fault::DoubleAlpha,Fault::Depth,Fault::Order,Fault::DropFallback};
            const char* names[] = {"wrong viewport restoration","mirrored X","double alpha multiplication","missing occlusion","wrong alpha order","missing fallback draws"};
            for (size_t i=0;i<6;++i)
            {
                const auto broken=image(gl,direct,composite,width,height,faces,rasters,admitted,true,faults[i]);
                const size_t errors=mismatches(reference,broken,width,height);
                std::cout << "  Negative control: " << names[i] << " detected " << errors << " pixels" << std::endl;
                require(errors > 20, "image regression failed to detect an injected fault");
            }
        }
        // Exercise mixed fullbright/lit draws, including lit capacity fallback.
        for(size_t i : {size_t(0),size_t(2),size_t(4),size_t(5),size_t(6)})
        {
            faces[i].lit=true;
            faces[i].normal={.3f,float(i)*.1f,.8f};
            faces[i].normalScale={2.f,.5f,1.f}; // inverse-transpose nonuniform-scale fixture
            if(admitted[i]) rasters[i]=raster.draw(faces[i],width,height);
        }
        Pixels dayReference;
        for(int lighting=0;lighting<4;++lighting)
        {
            const auto litExpected=image(gl,direct,composite,width,height,faces,rasters,admitted,false,Fault::None,litComposite,litDirect,lighting);
            const auto litActual=image(gl,direct,composite,width,height,faces,rasters,admitted,true,Fault::None,litComposite,litDirect,lighting);
            const size_t litBad=mismatches(litExpected,litActual,width,height);
            if(litBad)
            {
                std::cerr << "Lit mismatch: " << width << 'x' << height << " frame=" << frame << " light=" << lighting << " pixels=" << litBad << std::endl;
                save("lit-reference",litExpected,width,height); save("lit-actual",litActual,width,height);
            }
            require(litBad==0,"lit private raster differs from direct production alpha lighting");
            if(lighting==0) dayReference=litExpected;
            else require(mismatches(dayReference,litExpected,width,height)>20,"lighting scenarios must visibly change reference");
            ++litCases;
        }
        std::cout << "  [PASS] Four lit environments at " << width << 'x' << height << " frame=" << frame << std::endl;
        ++cases;
    }
    // Six faces of one cube, identical color/texture/alpha on every face.
    // Unlike the old fixtures, material differences cannot accidentally keep
    // the face identities separate. Exercise the runtime grouping rule before
    // admission, then sort the retained identities independently of slot order.
    unsigned cubeCases = 0;
    // Include the actual rounded scene size from the user's DLSS session, plus
    // the adjacent height observed while the target was being resized.
    PrivateRaster largeRaster(device,queue,root,pso,srv,2228,1148);
    const int cubeSizes[][2]={{160,120},{93,69},{127,83},{2228,1147},{2228,1148}};
    for (const auto& size : cubeSizes) for (int view=0;view<2;++view)
    {
        const int width=size[0], height=size[1];
        PrivateRaster& cubeRaster=width>storageWidth ? largeRaster : raster;
        const float angle=view ? -.55f : .55f;
        const auto rotate = [angle](std::array<float,3> p)
        {
            const float x=std::cos(angle)*p[0]+std::sin(angle)*p[2];
            const float z=-std::sin(angle)*p[0]+std::cos(angle)*p[2];
            return std::array<float,3>{x,std::cos(.35f)*p[1]-std::sin(.35f)*z,
                                      std::sin(.35f)*p[1]+std::cos(.35f)*z};
        };
        const int indices[6][4] = {{4,5,6,7},{1,0,3,2},{5,1,7,3},
                                   {0,4,2,6},{6,7,2,3},{0,1,4,5}};
        const std::array<float,3> normals[6] = {{0,0,1},{0,0,-1},{1,0,0},
                                               {-1,0,0},{0,1,0},{0,-1,0}};
        std::array<std::array<float,3>,8> corners;
        for (int i=0;i<8;++i)
        {
            auto p=rotate({(i&1) ? .5f : -.5f,(i&2) ? .5f : -.5f,(i&4) ? .5f : -.5f});
            p[2]=-p[2];
            // Common subpixel grid avoids API-dependent edge tie-breaking.
            p[0]=std::round((p[0]+1.f)*width*8.f)/(width*8.f)-1.f;
            p[1]=std::round((p[1]+1.f)*height*8.f)/(height*8.f)-1.f;
            corners[i]=p;
        }
        std::vector<Face> cube;
        std::vector<uint64_t> identities;
        for (int face=0;face<6;++face)
        {
            Face f={-1,-1,1,1,0,{.8f,.8f,.8f,.5f}};
            f.lit=f.customGeometry=true; f.normal=rotate(normals[face]);
            for (int i=0;i<4;++i) f.corners[i]=corners[indices[face][i]];
            if (cube.empty() || firedodo_bridge::liveSceneAlphaNeedsOwnGroup(true,false,false,f.color[3]))
            {
                cube.push_back(f); identities.push_back(firedodo_bridge::liveSceneFaceBit(face));
            }
            else identities.back() |= firedodo_bridge::liveSceneFaceBit(face);
        }
        require(cube.size()==6,"equal-material cube must produce six separately addressable image draws");
        std::vector<size_t> order={0,1,2,3,4,5};
        const auto depth=[&cube](size_t i)
        {
            float sum=0; for(const auto& p:cube[i].corners) sum+=p[2]; return sum;
        };
        std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return depth(a)>depth(b);});
        std::vector<Face> sorted;
        std::vector<bool> admitted;
        std::vector<Raster> rasters;
        size_t visiblePrivate=0, visibleGL=0;
        for (size_t face:order)
        {
            const bool owned=firedodo_bridge::liveSceneReplacementDrawAdmitted(
                firedodo_bridge::liveSceneSingleFaceIdentity(identities[face]),face,3);
            sorted.push_back(cube[face]); admitted.push_back(owned);
            rasters.push_back(owned ? cubeRaster.draw(cube[face],width,height,3841.f/1978.f) : Raster{});
            if (cube[face].normal[2]>0) { if(owned) ++visiblePrivate; else ++visibleGL; }
        }
        require(visiblePrivate>0 && visibleGL>0,"cube view must visibly mix private and GL capacity-fallback faces");
        for (int lighting=0;lighting<2;++lighting)
        {
            const auto expected=image(gl,direct,composite,width,height,sorted,rasters,admitted,false,Fault::None,litComposite,litDirect,lighting);
            const auto actual=image(gl,direct,composite,width,height,sorted,rasters,admitted,true,Fault::None,litComposite,litDirect,lighting);
            const size_t bad=mismatches(expected,actual,width,height);
            if(bad)
            {
                std::cerr << "Cube mismatch: " << width << 'x' << height << " view=" << view << " light=" << lighting << " pixels=" << bad << std::endl;
                save("cube-reference",expected,width,height); save("cube-actual",actual,width,height);
            }
            require(bad==0,"six equal-material cube faces differ from pure GL lighting");
            if (width==2228 && height==1147)
            {
                std::vector<Raster> legacyRasters(sorted.size());
                for(size_t i=0;i<sorted.size();++i) if(admitted[i])
                    legacyRasters[i]=cubeRaster.draw(sorted[i],width,height,3841.f/1978.f,false);
                const auto legacy=image(gl,direct,composite,width,height,sorted,legacyRasters,admitted,true,Fault::None,litComposite,litDirect,lighting);
                const size_t seamPixels=mismatches(expected,legacy,width,height);
                std::cout << "  Negative control: legacy aspect fitting, view=" << view
                          << " light=" << lighting << " detected " << seamPixels << " pixels" << std::endl;
                require(seamPixels>20,"actual window/target aspect mismatch must reproduce visible edge errors");
            }
            // Neither the private nor the fallback half alone may satisfy the oracle.
            const auto missingGL=image(gl,direct,composite,width,height,sorted,rasters,admitted,true,Fault::DropFallback,litComposite,litDirect,lighting);
            require(mismatches(expected,missingGL,width,height)>20,"cube oracle must detect missing GL overflow faces");
            const auto missingPrivate=image(gl,direct,composite,width,height,sorted,rasters,admitted,true,Fault::DropPrivate,litComposite,litDirect,lighting);
            require(mismatches(expected,missingPrivate,width,height)>20,"cube oracle must detect missing private faces");
            ++cubeCases;
        }
    }
    std::cout << "[PASS] Identical-material cube image regression: " << cubeCases << " day/moon cases, two views, five resolutions, mixed private/GL faces" << std::endl;
    unsigned normalCases=0;
    for(const auto& size:sizes) for(int frame=0;frame<4;++frame)
    {
        const int width=size[0],height=size[1];
        std::vector<Face> faces={
            {-.8f,-.7f,.8f,.8f,.6f,{.8f,.7f,.6f,.55f}},
            {-.5f,-.8f,.9f,.5f,.35f,{.6f,.8f,.7f,.5f}},
            {-.7f,-.5f,.5f,.9f,-.15f,{.7f,.6f,.8f,.6f}},
            {-.9f,-.3f,.4f,.6f,-.4f,{.8f,.8f,.8f,.5f}}
        };
        std::vector<bool> admitted={true,true,true,false};
        std::vector<Raster> rasters(faces.size());
        for(size_t i=0;i<faces.size();++i)
        {
            auto& f=faces[i]; f.lit=f.normalMapped=true;
            f.normal={.25f,.1f,.9f}; f.normalScale={2.f,.5f,1.f};
            f.tangent=frame<2 ? std::array<float,4>{1,0,0,frame ? -1.f : 1.f} :
                               std::array<float,4>{0,1,0,frame==3 ? -1.f : 1.f};
            f.normalUV={frame&1 ? -2.f : 1.5f,.75f,float(i)*.13f-.2f,.17f};
            if(admitted[i]) rasters[i]=raster.draw(f,width,height);
        }
        Pixels day;
        for(int lighting=0;lighting<4;++lighting)
        {
            const auto expected=image(gl,direct,composite,width,height,faces,rasters,admitted,false,Fault::None,litComposite,litDirect,lighting,normalComposite,normalDirect);
            const auto actual=image(gl,direct,composite,width,height,faces,rasters,admitted,true,Fault::None,litComposite,litDirect,lighting,normalComposite,normalDirect);
            const size_t bad=mismatches(expected,actual,width,height);
            if(bad)
            {
                std::cerr << "Normal mismatch: " << width << 'x' << height << " frame=" << frame << " light=" << lighting << " pixels=" << bad << std::endl;
                save("normal-reference",expected,width,height); save("normal-actual",actual,width,height);
            }
            require(bad==0,"normal-mapped raster differs from direct production materialF lighting");
            if(lighting==0) day=expected;
            else require(mismatches(day,expected,width,height)>20,"normal material lighting scenarios must be active");
            ++normalCases;
        }
        if(frame==0)
        {
            const auto expanded=image(gl,direct,composite,width,height,faces,rasters,admitted,true,
                Fault::None,litComposite,litDirect,0,expandedDepthComposite,normalDirect);
            const size_t rimPixels=mismatches(day,expanded,width,height);
            require(rimPixels>20,"silhouette oracle must reject the old 3x3 depth expansion");
            std::cout << "[PASS] Old 3x3 depth fringe detected: " << width << 'x' << height
                      << " pixels=" << rimPixels << std::endl;
            auto broken=faces;
            for(auto& f:broken) f.tangent={-1,0,0,1};
            std::vector<Raster> wrong=rasters;
            for(size_t i=0;i<broken.size();++i) if(admitted[i]) wrong[i]=raster.draw(broken[i],width,height);
            const auto actual=image(gl,direct,composite,width,height,faces,wrong,admitted,true,Fault::None,litComposite,litDirect,0,normalComposite,normalDirect);
            require(mismatches(day,actual,width,height)>20,"normal oracle must detect reversed tangent direction");
            for(size_t i=0;i<faces.size();++i) if(admitted[i])
            {
                auto flipped=faces[i]; flipped.tangent[3]*=-1.f;
                wrong[i]=raster.draw(flipped,width,height);
            }
            const auto wrongSign=image(gl,direct,composite,width,height,faces,wrong,admitted,true,Fault::None,litComposite,litDirect,0,normalComposite,normalDirect);
            require(mismatches(day,wrongSign,width,height)>20,"normal oracle must detect wrong bitangent handedness");
        }
    }
    std::cout << "[PASS] Normal alpha image regression: " << normalCases << " materialF cases, mirrored UVs, tangent signs/directions, nonuniform scale and GL overflow" << std::endl;
    // A separate minification oracle: original tests used a one-level normal
    // texture, so they could not detect forced level-zero sampling.
    {
        Pixels pixels(16*16*4);
        for (int y=0;y<16;++y) for(int x=0;x<16;++x)
        {
            const int at=(y*16+x)*4;
            pixels[at]=x<8?218:38; pixels[at+1]=y<8?192:64;
            pixels[at+2]=218; pixels[at+3]=255;
        }
        gl.glActiveTexture(GL_TEXTURE0);
        const GLuint normalTexture=texture(GL_RGBA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        gl.glGenerateMipmap(GL_TEXTURE_2D);
        std::vector<firedodo_texture::Level> levels;
        float anisotropy=0;
        GLuint packBuffer=0; gl.glGenBuffers(1,&packBuffer); gl.glBindBuffer(GL_PIXEL_PACK_BUFFER,packBuffer);
        glPixelStorei(GL_PACK_ROW_LENGTH,31); glPixelStorei(GL_PACK_SKIP_PIXELS,2);
        require(firedodo_texture::captureNormal(gl,normalTexture,true,levels,anisotropy),"capture actual GL normal mip chain");
        firedodo_native::SkyTextureSnapshot sky;
        using firedodo_native::SkyTextureCheck;
        using firedodo_native::SkyTextureRole;
        require(firedodo_native::captureSkyTexture2D(gl,normalTexture,0,true,SkyTextureRole::CloudCurrent,42,sky)==SkyTextureCheck::Ready,
            "sky captures actual resident texture with poisoned pack state");
        require(sky.mips.size()==5 && sky.mips[0].bytes==pixels && sky.resource==42,
            "sky capture preserves pixels and complete mip chain");
        std::string skyDiagnostic;
        require(firedodo_native::captureSkyTexture2D(gl,normalTexture,1,true,SkyTextureRole::CloudCurrent,43,sky,&skyDiagnostic)==SkyTextureCheck::Unsupported && sky.mips.empty()
            && skyDiagnostic.find("reason=sampler-object")!=std::string::npos,
            "sky sampler objects fail closed and clear previous output");
        GLint restored=0; glGetIntegerv(GL_PACK_ROW_LENGTH,&restored);
        require(restored==31,"normal capture must restore pack row length");
        glGetIntegerv(GL_PACK_SKIP_PIXELS,&restored);
        require(restored==2,"normal capture must restore pack skip pixels");
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&restored);
        require(static_cast<GLuint>(restored)==packBuffer,"normal capture must restore the pixel-pack buffer");
        gl.glBindBuffer(GL_PIXEL_PACK_BUFFER,0); gl.glDeleteBuffers(1,&packBuffer);
        glPixelStorei(GL_PACK_ROW_LENGTH,0); glPixelStorei(GL_PACK_SKIP_PIXELS,0);
        require(levels.size()==5 && levels[0].rgba==pixels && levels.back().width==1 && levels.back().height==1,
                "normal capture must retain full source resolution and all five resident levels");
        std::vector<firedodo_texture::Level> unsupported;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        require(!firedodo_texture::captureNormal(gl,normalTexture,true,unsupported,anisotropy),"unsupported sampler state must not be silently approximated");
        glDeleteTextures(1,&normalTexture);
        const float hdrPixels[8]={2.f,0.25f,0.5f,1.f,4.f,0.75f,0.f,1.f};
        const GLuint skyHdr=texture(GL_RGBA32F,2,1,GL_RGBA,GL_FLOAT,hdrPixels);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        glPixelStorei(GL_PACK_SWAP_BYTES,GL_TRUE);
        require(firedodo_native::captureSkyTexture2D(gl,skyHdr,0,true,SkyTextureRole::Environment,44,sky)==SkyTextureCheck::Ready
            && sky.format==firedodo_native::SkyTextureFormat::LinearRGBA32F
            && sky.mips[0].bytes.size()==sizeof(hdrPixels)
            && std::memcmp(sky.mips[0].bytes.data(),hdrPixels,sizeof(hdrPixels))==0,
            "sky HDR capture preserves values above one and float byte order");
        glGetIntegerv(GL_PACK_SWAP_BYTES,&restored);
        require(restored==GL_TRUE,"sky HDR capture restores byte swapping");
        glPixelStorei(GL_PACK_SWAP_BYTES,GL_FALSE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_R,GL_BLUE);
        require(firedodo_native::captureSkyTexture2D(gl,skyHdr,0,true,SkyTextureRole::Environment,45,sky,&skyDiagnostic)==SkyTextureCheck::Unsupported
            && skyDiagnostic.find("reason=swizzle")!=std::string::npos
            && skyDiagnostic.find("anisotropy=1")!=std::string::npos,
            "sky swizzle cannot silently change meaning");
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_R,GL_ZERO);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_G,GL_ZERO);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_B,GL_ZERO);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_A,GL_RED);
        std::array<GLint,4> representedSwizzle{};
        require(firedodo_native::captureSkyTexture2D(gl,skyHdr,0,true,SkyTextureRole::Environment,45,
                sky,&skyDiagnostic,&representedSwizzle)==SkyTextureCheck::Ready
            && representedSwizzle[0]==GL_ZERO && representedSwizzle[1]==GL_ZERO
            && representedSwizzle[2]==GL_ZERO && representedSwizzle[3]==GL_RED
            && sky.mips[0].bytes.size()==sizeof(hdrPixels)
            && std::memcmp(sky.mips[0].bytes.data(),hdrPixels,sizeof(hdrPixels))==0,
            "represented swizzle preserves raw texels and exposes exact sampler interpretation");
        glDeleteTextures(1,&skyHdr);
        const std::uint8_t rampPixels[4]={17,63,129,241};
        const GLuint rampR8=texture(GL_R8,4,1,GL_RED,GL_UNSIGNED_BYTE,rampPixels);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_R,GL_ZERO);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_G,GL_ZERO);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_B,GL_ZERO);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_A,GL_RED);
        require(firedodo_native::captureSkyTexture2D(gl,rampR8,0,true,SkyTextureRole::Environment,451,
                sky,&skyDiagnostic,&representedSwizzle)==SkyTextureCheck::Ready
            && sky.format==firedodo_native::SkyTextureFormat::LinearRGBA8
            && sky.mips.size()==1 && sky.mips[0].bytes.size()==16
            && sky.mips[0].bytes[0]==17 && sky.mips[0].bytes[1]==0
            && sky.mips[0].bytes[2]==0 && sky.mips[0].bytes[3]==255
            && sky.mips[0].bytes[12]==241 && representedSwizzle[3]==GL_RED,
            "represented R8 alpha ramp expands to owned RGBA texels with exact sampled swizzle");
        glDeleteTextures(1,&rampR8);
        const GLuint skySrgb=texture(GL_SRGB8_ALPHA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        require(firedodo_native::captureSkyTexture2D(gl,skySrgb,0,true,SkyTextureRole::Halo,46,sky)==SkyTextureCheck::Ready
            && sky.format==firedodo_native::SkyTextureFormat::SRGBA8 && sky.mips[0].bytes==pixels,
            "sky sRGB capture preserves encoded bytes");
        glTexParameteri(GL_TEXTURE_2D,0x8A48,0x8A4A /* SKIP_DECODE_EXT */);
        require(firedodo_native::captureSkyTexture2D(gl,skySrgb,0,true,SkyTextureRole::Halo,47,sky)==SkyTextureCheck::Unsupported,
            "sky sRGB skip decode must not silently become native sRGB");
        glDeleteTextures(1,&skySrgb);
        // Match the live rainbow's tall RGB8 image and deliberately limited
        // chain. Distinct per-level colors detect accidental mip regeneration.
        GLuint skyRgb=0; glGenTextures(1,&skyRgb); glBindTexture(GL_TEXTURE_2D,skyRgb);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,3);
        for(int level=0;level<=3;++level)
        {
            const int w=8>>level,h=512>>level;
            Pixels skyRgbPixels(w*h*4);
            for(size_t at=0;at<skyRgbPixels.size();at+=4)
            {
                skyRgbPixels[at]=static_cast<std::uint8_t>(20+level);
                skyRgbPixels[at+1]=static_cast<std::uint8_t>(90+level);
                skyRgbPixels[at+2]=static_cast<std::uint8_t>(170+level);
                skyRgbPixels[at+3]=7;
            }
            glTexImage2D(GL_TEXTURE_2D,level,GL_RGB8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,skyRgbPixels.data());
        }
        require(firedodo_native::captureSkyTexture2D(gl,skyRgb,0,true,SkyTextureRole::Rainbow,48,sky,&skyDiagnostic)==SkyTextureCheck::Ready
            && sky.lastMip==3u && sky.mips.size()==4 && sky.mips.back().height==64,
            "RGB8 limited resident chain captured without extending to 1x1");
        for(unsigned level=0;level<sky.mips.size();++level)
            for(size_t at=0;at<sky.mips[level].bytes.size();at+=4)
            {
                const auto& bytes=sky.mips[level].bytes;
                require(bytes[at]==20+level && bytes[at+1]==90+level && bytes[at+2]==170+level && bytes[at+3]==255,
                    "RGB8 preserves resident colors and expands alpha to one");
            }
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,1);
        require(firedodo_native::captureSkyTexture2D(gl,skyRgb,0,true,SkyTextureRole::Rainbow,49,sky)==SkyTextureCheck::Ready
            && sky.lastMip==2u && sky.mips.size()==3 && sky.mips[0].width==4 && sky.mips[0].bytes[0]==21,
            "selected base mip is correctly rebased");
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,4);
        require(firedodo_native::captureSkyTexture2D(gl,skyRgb,0,true,SkyTextureRole::Rainbow,50,sky)==SkyTextureCheck::InvalidData
            && sky.mips.empty(),"limited chain still rejects a missing accessible mip");
        glDeleteTextures(1,&skyRgb);
        std::cout << "[PASS] Sky GL readback: owned mip pixels, HDR, pack restoration, unsupported sampler and swizzle rejection" << std::endl;
        Pixels largePixels(2048*8*4,128);
        const GLuint largeTexture=texture(GL_RGBA8,2048,8,GL_RGBA,GL_UNSIGNED_BYTE,largePixels.data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        gl.glGenerateMipmap(GL_TEXTURE_2D);
        std::vector<firedodo_texture::Level> largeLevels;
        require(firedodo_texture::captureNormal(gl,largeTexture,true,largeLevels,anisotropy) &&
                largeLevels.size()==12 && largeLevels.front().width==2048 && largeLevels.front().height==8 &&
                largeLevels.front().rgba==largePixels,"normal capture must not decimate sources above the old 1024 limit");
        glDeleteTextures(1,&largeTexture);
        std::cout << "[PASS] Resident GL normal mip capture, 2048x8 preservation, unsupported-state fallback and pixel-pack restoration" << std::endl;
        ComPtr<ID3D12Resource> mipTexture,mipUpload,parameters;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> mipFootprints;
        check(firedodo_texture::uploadMipChain(device,levels,mipTexture.GetAddressOf(),mipUpload.GetAddressOf(),mipFootprints));
        ComPtr<ID3D12CommandAllocator> alloc; ComPtr<ID3D12GraphicsCommandList> list; ComPtr<ID3D12Fence> fence;
        check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
        check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&list)));
        for (UINT mip=0;mip<levels.size();++mip)
        {
            D3D12_TEXTURE_COPY_LOCATION from={},to={};
            from.pResource=mipUpload.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; from.PlacedFootprint=mipFootprints[mip];
            to.pResource=mipTexture.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; to.SubresourceIndex=mip;
            list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource=mipTexture.Get(); barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_DEST; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        list->ResourceBarrier(1,&barrier); check(list->Close());
        ID3D12CommandList* commands[]={list.Get()}; queue->ExecuteCommandLists(1,commands);
        check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
        const HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"normal mip upload event");
        check(queue->Signal(fence.Get(),1)); check(fence->SetEventOnCompletion(1,event));
        require(WaitForSingleObject(event,5000)==WAIT_OBJECT_0,"normal mip upload completion"); CloseHandle(event);
        D3D12_RESOURCE_DESC pd={}; pd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; pd.Width=20*sizeof(float);
        pd.Height=pd.DepthOrArraySize=pd.MipLevels=1; pd.SampleDesc.Count=1; pd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&pd,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&parameters)));
        float values[20]={1,1,0,0,1,0,1,1, 1,1,0,0,1,0,0,0, 1,1,1,0};
        void* parameterData=nullptr; check(parameters->Map(0,nullptr,&parameterData));
        memcpy(parameterData,values,sizeof(values)); parameters->Unmap(0,nullptr);
        const UINT step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto normalHandle=srv->GetCPUDescriptorHandleForHeapStart(); normalHandle.ptr+=5*step;
        D3D12_SHADER_RESOURCE_VIEW_DESC normalView={}; normalView.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        normalView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; normalView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        normalView.Texture2D.MipLevels=static_cast<UINT>(levels.size());
        device->CreateShaderResourceView(mipTexture.Get(),&normalView,normalHandle);
        auto parameterHandle=normalHandle; parameterHandle.ptr+=step;
        D3D12_SHADER_RESOURCE_VIEW_DESC parameterView={}; parameterView.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        parameterView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        parameterView.Buffer.NumElements=5; parameterView.Buffer.StructureByteStride=4*sizeof(float);
        device->CreateShaderResourceView(parameters.Get(),&parameterView,parameterHandle);
        unsigned filterCases=0, mipControls=0, anisoControls=0;
        for (float aniso : {1.f,2.f,4.f,8.f,16.f}) for (const auto& size : sizes) for (int scale=0;scale<3;++scale)
        {
            const int width=size[0],height=size[1];
            normalView.Texture2D.MipLevels=static_cast<UINT>(levels.size());
            device->CreateShaderResourceView(mipTexture.Get(),&normalView,normalHandle);
            values[7]=aniso;
            check(parameters->Map(0,nullptr,&parameterData));
            memcpy(parameterData,values,sizeof(values)); parameters->Unmap(0,nullptr);
            std::vector<Face> faces={{-.8f,-.7f,.8f,.8f,.6f,{.8f,.7f,.6f,.55f}}};
            auto& f=faces[0]; f.lit=f.normalMapped=true; f.normalAnisotropy=aniso;
            const std::array<float,4> uvs[]={{.7f,.5f,.13f,.17f},{24.f,12.f,.13f,.17f},{-48.f,1.5f,.13f,.17f}};
            f.normalUV=uvs[scale];
            std::vector<bool> admitted={true};
            std::vector<Raster> rasters={raster.draw(f,width,height)};
            Pixels referenceDay;
            for (int lighting=0;lighting<4;++lighting)
            {
                const auto expected=image(gl,direct,composite,width,height,faces,rasters,admitted,false,Fault::None,litComposite,litDirect,lighting,normalComposite,normalDirect);
                const auto actual=image(gl,direct,composite,width,height,faces,rasters,admitted,true,Fault::None,litComposite,litDirect,lighting,normalComposite,normalDirect);
                const auto bad=mismatches(expected,actual,width,height);
                if (bad) std::cerr << "Filtering mismatch: " << width << 'x' << height << " aniso=" << aniso
                                  << " scale=" << scale << " light=" << lighting << " pixels=" << bad << std::endl;
                require(bad==0,"normal-map mip/aniso filtering must match OpenGL");
                if (lighting==2 && aniso==1.f && scale==1)
                {
                    const auto unlit=image(gl,direct,composite,width,height,faces,rasters,admitted,true,Fault::DropLocalLight,litComposite,litDirect,lighting,normalComposite,normalDirect);
                    require(mismatches(expected,unlit,width,height)>20,"local-light oracle must detect a missing lamp");
                }
                if (lighting==0) referenceDay=expected;
                ++filterCases;
            }
            if (aniso==1.f && scale==1)
            {
                normalView.Texture2D.MipLevels=1;
                device->CreateShaderResourceView(mipTexture.Get(),&normalView,normalHandle);
                rasters[0]=raster.draw(f,width,height);
                const auto broken=image(gl,direct,composite,width,height,faces,rasters,admitted,true,Fault::None,litComposite,litDirect,0,normalComposite,normalDirect);
                const auto bad=mismatches(referenceDay,broken,width,height);
                std::cout << "  Forced mip-zero negative control: " << width << 'x' << height << " pixels=" << bad << std::endl;
                require(bad>20,"mip oracle must detect the old level-zero-only normal texture");
                ++mipControls;
            }
            if (aniso==16.f && scale==2)
            {
                values[7]=1.f; check(parameters->Map(0,nullptr,&parameterData));
                memcpy(parameterData,values,sizeof(values)); parameters->Unmap(0,nullptr);
                rasters[0]=raster.draw(f,width,height);
                const auto broken=image(gl,direct,composite,width,height,faces,rasters,admitted,true,Fault::None,litComposite,litDirect,0,normalComposite,normalDirect);
                require(mismatches(referenceDay,broken,width,height)>20,"anisotropy oracle must detect isotropic sampling");
                ++anisoControls;
            }
        }
        std::cout << "[PASS] Normal filtering: " << filterCases << " lighting/scale/resolution/filter cases, "
                  << mipControls << " mip controls, " << anisoControls << " anisotropy controls" << std::endl;
    }

    // Production mode-4 payload: RGB specular, map alpha/environment, normal
    // alpha/gloss and independent baked UV2. Keep the existing 3/255 tolerance.
    {
        auto upload = [&](GLuint glTexture, UINT descriptor) {
            std::vector<firedodo_texture::Level> levels; float anisotropy=1;
            require(firedodo_texture::captureNormal(gl,glTexture,true,levels,anisotropy),"capture specular regression mips");
            ComPtr<ID3D12Resource> tex, staging;
            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
            check(firedodo_texture::uploadMipChain(device,levels,tex.GetAddressOf(),staging.GetAddressOf(),footprints));
            ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list; ComPtr<ID3D12Fence> fence;
            check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
            check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
            for(UINT mip=0;mip<levels.size();++mip)
            {
                D3D12_TEXTURE_COPY_LOCATION from={},to={};
                from.pResource=staging.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; from.PlacedFootprint=footprints[mip];
                to.pResource=tex.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; to.SubresourceIndex=mip;
                list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
            }
            D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource=tex.Get(); barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_DEST; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            list->ResourceBarrier(1,&barrier); check(list->Close());
            ID3D12CommandList* commands[]={list.Get()}; queue->ExecuteCommandLists(1,commands);
            check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
            const HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"specular upload event");
            check(queue->Signal(fence.Get(),1)); check(fence->SetEventOnCompletion(1,event));
            require(WaitForSingleObject(event,5000)==WAIT_OBJECT_0,"specular upload completed"); CloseHandle(event);
            D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.Texture2D.MipLevels=static_cast<UINT>(levels.size());
            auto handle=srv->GetCPUDescriptorHandleForHeapStart();
            handle.ptr+=descriptor*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            device->CreateShaderResourceView(tex.Get(),&view,handle);
            return tex;
        };
        gl.glActiveTexture(GL_TEXTURE0);
        const auto specPixels=specularFixture();
        const GLuint specGL=texture(GL_RGBA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,specPixels.data());
        const auto prepare=[&]() {
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
            gl.glGenerateMipmap(GL_TEXTURE_2D);
        };
        prepare(); auto specTexture=upload(specGL,7);
        Pixels normalPixels(16*16*4);
        for(int y=0;y<16;++y) for(int x=0;x<16;++x)
        {
            const int at=(y*16+x)*4; normalPixels[at]=x<8?218:38;
            normalPixels[at+1]=y<8?192:64; normalPixels[at+2]=218; normalPixels[at+3]=x<8?70:210;
        }
        const GLuint normalGL=texture(GL_RGBA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,normalPixels.data());
        prepare(); auto normalTexture=upload(normalGL,5);
        glDeleteTextures(1,&specGL); glDeleteTextures(1,&normalGL);
        ComPtr<ID3D12Resource> parameters;
        D3D12_RESOURCE_DESC pd={}; pd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; pd.Width=20*sizeof(float);
        pd.Height=pd.DepthOrArraySize=pd.MipLevels=1; pd.SampleDesc.Count=1; pd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&pd,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&parameters)));
        auto handle=srv->GetCPUDescriptorHandleForHeapStart();
        handle.ptr+=6*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Buffer.NumElements=5; view.Buffer.StructureByteStride=4*sizeof(float);
        device->CreateShaderResourceView(parameters.Get(),&view,handle);
        unsigned specularCases=0, missingSpecularControls=0, staleNormalControls=0, holeControls=0;
        unsigned overlapCases=0, overlapControls=0, backdropCases=0;
        for(int alphaPattern : {0,1,2})
        {
        const bool textureAlpha=alphaPattern!=0;
        const bool circularAlpha=alphaPattern==2;
        gl.glActiveTexture(GL_TEXTURE0);
        const auto diffusePixels=diffuseAlphaFixture(textureAlpha,circularAlpha);
        const GLuint diffuseGL=texture(GL_RGBA8,16,16,GL_RGBA,GL_UNSIGNED_BYTE,diffusePixels.data());
        prepare(); auto diffuseTexture=upload(diffuseGL,4); glDeleteTextures(1,&diffuseGL);
        for(bool mappedNormal : {true,false}) for(float aniso : {1.f,16.f}) for(const auto& size : sizes) for(int scale=0;scale<3;++scale)
        for(float gloss : {.2f,.8f})
        {
            const GLuint materialDirect = mappedNormal ? normalDirect : smoothDirect;
            float values[20]={1,1,0,0,1,0,1,aniso, 1,1,0,0,1,0,1,aniso, .7f,.4f,.2f,aniso};
            void* data=nullptr; check(parameters->Map(0,nullptr,&data));
            memcpy(data,values,sizeof(values)); parameters->Unmap(0,nullptr);
            std::vector<Face> faces(4);
            std::vector<Raster> rasters(4); std::vector<bool> admitted={true,true,true,false};
            for(size_t i=0;i<faces.size();++i)
            {
                auto& f=faces[i]; f.left=-.85f+float(i)*.12f; f.right=.65f+float(i)*.06f;
                f.bottom=-.75f+float(i)*.08f; f.top=.7f+float(i)*.05f; f.z=-.2f-float(i)*.15f;
                f.color={.8f,.7f,.6f,.25f+float(i)*.1f};
                f.lit=f.specularMapped=true; f.normalMapped=mappedNormal;
                f.diffuseTextureAlpha=textureAlpha;
                f.circularAlphaFixture=circularAlpha;
                f.diffuseUV={scale==0?1.f:(scale==1?24.f:-48.f),scale==1?16.f:1.f,.13f,.17f}; f.normalAnisotropy=aniso;
                if(!mappedNormal) { f.normal={.2f,.1f,1.f}; f.normalScale={.5f,2.f,1.f}; f.tangent={0,0,0,0}; }
                f.normalUV={scale==0?1.f:24.f,.7f,.13f,.17f};
                f.specularUV={scale==2?-48.f:1.5f,scale==1?16.f:.5f,-.21f,.31f};
                f.specularColor[3]=gloss;
                rasters[i]=raster.draw(f,size[0],size[1]);
            }
            for(int light=0;light<4;++light)
            {
                const auto expected=image(gl,direct,composite,size[0],size[1],faces,rasters,admitted,false,Fault::None,litComposite,litDirect,light,normalComposite,materialDirect);
                const auto actual=image(gl,direct,composite,size[0],size[1],faces,rasters,admitted,true,Fault::None,litComposite,litDirect,light,normalComposite,materialDirect);
                const auto bad=mismatches(expected,actual,size[0],size[1]);
                if(bad) { std::cerr<<"Specular mismatch: "<<size[0]<<" alphaPattern="<<alphaPattern<<" mappedNormal="<<mappedNormal<<" scale="<<scale<<" aniso="<<aniso<<" gloss="<<gloss<<" light="<<light<<" pixels="<<bad<<std::endl;
                    save("specular-reference",expected,size[0],size[1]); save("specular-actual",actual,size[0],size[1]); }
                require(bad==0,"specular alpha must match direct production materialF");
                ++specularCases;
                if(circularAlpha && mappedNormal && aniso==1.f && scale==0 && gloss==.8f)
                {
                    // Replace the back draw, front draw, or both independently.
                    const std::vector<Face> pair={faces[0],faces[1]};
                    const std::vector<Raster> payload={rasters[0],rasters[1]};
                    for (float backdrop : {.5f,1.f}) for (unsigned mask : {1u,2u,3u})
                    {
                        const std::vector<bool> selection={bool(mask&1),bool(mask&2)};
                        const auto renderEdge=[&](bool mixed,Fault fault) {
                            return image(gl,direct,composite,size[0],size[1],pair,payload,selection,
                                mixed,fault,litComposite,litDirect,light,normalComposite,normalDirect,
                                smoothDirect,false,backdrop);
                        };
                        const auto reference=renderEdge(false,Fault::None);
                        const auto replacement=renderEdge(true,Fault::None);
                        const auto errors=mismatches(reference,replacement,size[0],size[1]);
                        if(errors)
                        {
                            std::cerr<<"Alpha backdrop mismatch: "<<size[0]<<'x'<<size[1]
                                <<" opacity="<<backdrop<<" mask="<<mask<<" light="<<light
                                <<" pixels="<<errors<<std::endl;
                            save("alpha-backdrop-reference",reference,size[0],size[1]);
                            save("alpha-backdrop-replacement",replacement,size[0],size[1]);
                        }
                        require(errors==0,"alpha overlap over transparent/opaque backdrop matches reference");
                        require(mismatches(reference,renderEdge(true,Fault::Order),size[0],size[1])>20,
                            "alpha backdrop oracle detects reversed draw order");
                        ++backdropCases;
                    }
                }
                if(!circularAlpha && scale==0 && aniso==1.f && gloss==.8f && light==2)
                {
                    auto broken=faces;
                    for(auto& f:broken) { f.specularColor={0,0,0,0}; f.environment=0; }
                    const auto absent=image(gl,direct,composite,size[0],size[1],broken,rasters,admitted,false,Fault::None,litComposite,litDirect,light,normalComposite,materialDirect);
                    require(mismatches(expected,absent,size[0],size[1])>20,"specular oracle must detect missing gloss/environment");
                    for(int fault=0;fault<4;++fault)
                    {
                        auto corrupt=rasters;
                        for(size_t face=0;face<3;++face)
                        {
                            auto& material=corrupt[face].planes[1];
                            auto& normal=corrupt[face].planes[3];
                            for(size_t pixel=0;pixel<material.size();pixel+=4)
                            {
                                if(fault==0) normal[pixel+3]=0; // lost normal-alpha/gloss
                                if(fault==1) material[pixel+3]=0; // lost environment alpha
                                if(fault==2) material[pixel]=material[pixel+1]=material[pixel+2]=0;
                                if(fault==3) normal[pixel+3]=mappedNormal?204:20; // ignored normal-map alpha
                            }
                        }
                        const auto wrong=image(gl,direct,composite,size[0],size[1],faces,corrupt,admitted,true,Fault::None,litComposite,litDirect,light,normalComposite,materialDirect);
                        const auto errors=mismatches(expected,wrong,size[0],size[1]);
                        std::cout<<"  Specular payload negative control "<<fault<<": "<<errors<<" pixels"<<std::endl;
                        require(errors>20,"specular payload channels must each affect the reference");
                    }
                    if(textureAlpha)
                    {
                        auto missing=rasters;
                        for(size_t face=0;face<3;++face)
                        {
                            const auto& albedo=missing[face].planes[0];
                            auto& depth=missing[face].planes[2];
                            for(size_t pixel=0;pixel<albedo.size();pixel+=4)
                                if(albedo[pixel+3]==0) { const float empty=1.f; memcpy(depth.data()+pixel,&empty,sizeof(empty)); }
                        }
                        const auto lost=image(gl,direct,composite,size[0],size[1],faces,missing,admitted,true,Fault::None,litComposite,litDirect,light,normalComposite,materialDirect);
                        const auto pixels=mismatches(expected,lost,size[0],size[1]);
                        std::cout<<"  Zero-alpha glare negative control: "<<pixels<<" pixels"<<std::endl;
                        require(pixels>20,"zero diffuse alpha must not discard specular glare");
                        ++holeControls;
                    }
                    ++missingSpecularControls;
                    const auto glare=image(gl,direct,composite,size[0],size[1],faces,rasters,admitted,true,Fault::GlareAlpha,litComposite,litDirect,light,normalComposite,materialDirect);
                    require(mismatches(expected,glare,size[0],size[1])>20,"glare must retain the separate vertex-alpha factor");
                    auto wrongUV=rasters;
                    for(size_t face=0;face<3;++face)
                    {
                        auto wrong=faces[face]; wrong.specularUV=wrong.normalUV;
                        wrongUV[face]=raster.draw(wrong,size[0],size[1]);
                    }
                    const auto uvImage=image(gl,direct,composite,size[0],size[1],faces,wrongUV,admitted,true,Fault::None,litComposite,litDirect,light,normalComposite,materialDirect);
                    require(mismatches(expected,uvImage,size[0],size[1])>20,"specular sampling must use independent baked UV2");
                    if(!mappedNormal)
                    {
                        auto stale=rasters;
                        for(size_t face=0;face<3;++face)
                        {
                            auto wrong=faces[face]; wrong.normalMapped=true; wrong.tangent={1,0,0,1};
                            stale[face]=raster.draw(wrong,size[0],size[1]);
                        }
                        const auto staleImage=image(gl,direct,composite,size[0],size[1],faces,stale,admitted,true,Fault::None,litComposite,litDirect,light,normalComposite,materialDirect);
                        require(mismatches(expected,staleImage,size[0],size[1])>20,"smooth specular must not consume a stale normal map or its gloss alpha");
                        ++staleNormalControls;
                    }
                }
            }
            // Seven distinct material draws, with GL interleaved before capacity
            // overflow. Move the view and change depth order between frames.
            if(textureAlpha && mappedNormal && aniso==1.f && scale==0 && gloss==.8f)
            for(int frame=0;frame<4;++frame)
            {
                std::vector<Face> scene(7);
                std::vector<Raster> captured(7);
                std::vector<bool> selected(7);
                size_t eligible=0, privateCount=0;
                for(size_t i=0;i<scene.size();++i)
                {
                    const size_t material=(i+frame)%scene.size();
                    auto& f=scene[i]; f=faces[material%faces.size()];
                    f.left=-.9f+float(material)*.055f+float(frame)*.025f;
                    f.right=.65f+float(material)*.035f;
                    f.bottom=-.8f+float(material)*.045f;
                    f.top=.85f-float(material)*.025f;
                    const auto snap=[](float n,int extent) { return std::round((n+1.f)*.5f*extent)*2.f/extent-1.f; };
                    f.left=snap(f.left,size[0]); f.right=snap(f.right,size[0]);
                    f.bottom=snap(f.bottom,size[1]); f.top=snap(f.top,size[1]);
                    f.z=.7f-float(i)*.22f; // opaque z=-.05 splits front/back
                    f.color={.3f+float(material)*.09f,.8f-float(material)*.07f,.55f,.3f+float(material)*.06f};
                    f.normalMapped=material%2==0;
                    f.normal={0,0,1}; f.normalScale={1,1,1}; f.tangent={1,0,0,1};
                    f.diffuseUV[2]=float(material)*.13f;
                    f.compatible=material!=1;
                    selected[i]=firedodo_bridge::liveSceneReplacementDrawAdmitted(f.compatible,eligible,3);
                    if(f.compatible) ++eligible;
                    if(selected[i]) { ++privateCount; captured[i]=raster.draw(f,size[0],size[1]); }
                }
                require(privateCount==3 && eligible==6,"three specular slots and three capacity fallbacks");
                for(int light : {0,2})
                {
                    const auto render=[&](bool mixed,Fault fault,const std::vector<Raster>& payload) {
                        return image(gl,direct,composite,size[0],size[1],scene,payload,selected,mixed,fault,
                            litComposite,litDirect,light,normalComposite,normalDirect,smoothDirect);
                    };
                    const auto expected=render(false,Fault::None,captured);
                    const auto actual=render(true,Fault::None,captured);
                    const auto bad=mismatches(expected,actual,size[0],size[1]);
                    if(bad) { std::cerr<<"Overlap mismatch "<<size[0]<<'x'<<size[1]<<" frame="<<frame<<" light="<<light<<" pixels="<<bad<<std::endl;
                        save("overlap-reference",expected,size[0],size[1]); save("overlap-actual",actual,size[0],size[1]); }
                    require(bad==0,"mixed specular overlap, opaque occlusion and GL overflow match direct rendering");
                    ++overlapCases;
                    if(frame==0 && light==2)
                    {
                        for(Fault fault : {Fault::Order,Fault::DropFallback,Fault::DropPrivate})
                        {
                            require(mismatches(expected,render(true,fault,captured),size[0],size[1])>20,
                                "overlap oracle detects wrong order or missing backend draws");
                            ++overlapControls;
                        }
                        auto noDepth=captured;
                        for(size_t i=0;i<scene.size();++i) if(selected[i])
                            for(size_t at=0;at<noDepth[i].planes[2].size();at+=sizeof(float))
                            {
                                float depth; memcpy(&depth,noDepth[i].planes[2].data()+at,sizeof(depth));
                                if(depth<.999999f) { depth=0.f; memcpy(noDepth[i].planes[2].data()+at,&depth,sizeof(depth)); }
                            }
                        require(mismatches(expected,render(true,Fault::None,noDepth),size[0],size[1])>20,
                            "overlap oracle detects alpha leaking through the opaque obstacle");
                        ++overlapControls;
                    }
                }
            }
        }
        } // diffuse texture variants
        std::cout<<"[PASS] Alpha backdrops: "<<backdropCases<<" comparisons and reversed-order controls"<<std::endl;
        std::cout<<"[PASS] Mixed specular overlap: "<<overlapCases<<" image cases, seven materials, changing order, opaque obstacle, both normal modes; "<<overlapControls<<" negative controls"<<std::endl;
        std::cout<<"[PASS] Specular alpha: "<<specularCases<<" materialF image cases, independent mirrored UV2, mip/aniso, glare/alpha, GL overflow; "<<missingSpecularControls*7+staleNormalControls+holeControls<<" negative controls"<<std::endl;
    }
    gl.glDeleteProgram(smoothDirect);
    gl.glDeleteProgram(normalDirect); gl.glDeleteProgram(normalComposite);
    gl.glDeleteProgram(litDirect); gl.glDeleteProgram(litComposite);
    gl.glDeleteProgram(direct); gl.glDeleteProgram(composite);
    std::cout << "[PASS] Mixed image regression: " << cases << " scenes, seven alpha groups, three private slots, six negative controls" << std::endl;
    std::cout << "[PASS] Lit alpha image regression: " << litCases << " day/moon/local-light/fog/classic cases using production alphaF" << std::endl;
}
}
