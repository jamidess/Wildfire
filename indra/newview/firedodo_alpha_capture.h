/** One-shot, local-only inspection of replacement alpha composition.
 * Raw RGBA float32 preserves HDR and alpha; no tone mapping or quantization.
 */
#pragma once

#include "llappviewer.h"
#include "lldir.h"
#include "llfile.h"
#include "lluuid.h"
#include "firedodo_gl_alpha_readback.h"
#include <cstdio>
#include <sstream>
#include <vector>

namespace firedodo_alpha_capture
{
inline std::string activeDraw;
inline uint64_t capturedBytes = 0;
inline bool limitReported = false;
inline constexpr uint64_t captureByteLimit = uint64_t(2) * 1024 * 1024 * 1024;
inline std::string skyLayerDirectory;
inline U32 skyLayerFrame = 0;

inline bool write(const std::string& path, const void* bytes, size_t size)
{
    FILE* file = LLFile::fopen(path, "wb");
    if (!file) return false;
    const bool complete = std::fwrite(bytes, 1, size, file) == size;
    const int closed = std::fclose(file);
    return complete && closed == 0;
}

inline std::string begin()
{
    static U32 frame = 0;
    static unsigned draws = 0;
    static std::string directory;
    // Observe live setting changes without a name lookup for every alpha batch.
    static LLCachedControl<bool> requested(gSavedSettings,
        "RenderExperimentalD3D12LiveSceneCaptureOnce", false);
    if (requested)
    {
        gSavedSettings.setBOOL("RenderExperimentalD3D12LiveSceneCaptureOnce", false);
        frame = gFrameCount;
        draws = 0;
        capturedBytes = 0;
        limitReported = false;
        directory = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
            "firedodo-alpha-" + LLUUID::generateNewID().asString());
        if (LLFile::mkdir(directory) != 0)
        {
            LL_WARNS("Firedodo") << "Alpha capture directory creation failed: " << directory << LL_ENDL;
            directory.clear();
        }
        else LL_INFOS("Firedodo") << "Alpha capture directory: " << directory << LL_ENDL;
    }
    if (directory.empty() || frame != gFrameCount) return {};
    if (draws >= 64 || capturedBytes >= captureByteLimit)
    {
        if (!limitReported)
            LL_WARNS("Firedodo") << "Alpha capture truncated at safety limit: " << directory << LL_ENDL;
        limitReported = true;
        return {};
    }
    return directory + "/draw-" + std::to_string(++draws);
}

inline void snapshot(const std::string& prefix, int width, int height, GLuint texture,
                     const std::string& description)
{
    if (prefix.empty()) return;
    gGL.flush();
    GLint drawFbo = 0, drawBuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetIntegerv(GL_DRAW_BUFFER0, &drawBuffer);
    struct Api
    {
        void glBindBuffer(GLenum target, GLuint id) { ::glBindBuffer(target, id); }
        void glBindFramebuffer(GLenum target, GLuint id) { ::glBindFramebuffer(target, id); }
    } api;
    std::vector<float> pixels;
    const bool read = readRGBA(api, width, height, texture, pixels);
    const uint64_t bytes = pixels.size() * sizeof(float);
    const bool withinBudget = bytes <= captureByteLimit - capturedBytes;
    const bool saved = read && withinBudget &&
        write(prefix + ".rgba32f", pixels.data(), size_t(bytes));
    if (read && withinBudget) capturedBytes += bytes;
    if (!withinBudget)
    {
        capturedBytes = captureByteLimit;
        if (!limitReported) LL_WARNS("Firedodo") << "Alpha capture truncated at disk budget: " << prefix << LL_ENDL;
        limitReported = true;
    }
    std::ostringstream info;
    info << "width=" << width << "\nheight=" << height
         << "\nformat=little-endian float32 RGBA, tightly packed, bottom row first"
         << "\nframe=" << gFrameCount << "\ndraw_fbo=" << drawFbo
         << "\ndraw_buffer=" << drawBuffer << "\ntexture=" << texture
         << "\nfile_written=" << saved << "\n" << description << "\n";
    const std::string metadata = info.str();
    const bool metaSaved = write(prefix + ".txt", metadata.data(), metadata.size());
    if (!saved || !metaSaved)
        LL_WARNS("Firedodo") << "Alpha capture incomplete: " << prefix << LL_ENDL;
    // Do not consume GL errors: the existing replacement error boundary must
    // still see readback errors and fail closed. Check its log with these files.
}

// One-shot diagnostic for the live deferred MRT while it is still bound by the
// sky draw pool. This observes attachment 3 without rebinding or replacing the
// viewer framebuffer, so haze-only and post-cloud values can be compared with
// the later whole-frame texture capture.
inline std::string beginSkyLayers()
{
    if (skyLayerFrame == gFrameCount && !skyLayerDirectory.empty())
        return skyLayerDirectory;
    skyLayerFrame = gFrameCount;
    skyLayerDirectory = gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
        "firedodo-sky-live-layers-" + LLUUID::generateNewID().asString());
    if (LLFile::mkdir(skyLayerDirectory) != 0)
    {
        LL_WARNS("Firedodo") << "Sky live-layer directory creation failed: "
                              << skyLayerDirectory << LL_ENDL;
        skyLayerDirectory.clear();
    }
    return skyLayerDirectory;
}

inline void snapshotDrawAttachment(const std::string& prefix, int width, int height,
                                   GLenum attachment, const std::string& description)
{
    if (prefix.empty()) return;
    gGL.flush();
    GLint drawFbo = 0, type = 0, name = 0, level = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, attachment,
        GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, attachment,
        GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
    if (type == GL_TEXTURE)
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, attachment,
            GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL, &level);
    if (type != GL_TEXTURE || name <= 0 || level != 0)
    {
        LL_WARNS("Firedodo") << "Sky live-layer attachment unavailable: fbo=" << drawFbo
            << " attachment=" << attachment << " type=" << type << " name=" << name
            << " level=" << level << LL_ENDL;
        return;
    }
    snapshot(prefix, width, height, static_cast<GLuint>(name),
        description + "\nattachment=" + std::to_string(attachment) +
        "\nattachment_texture=" + std::to_string(name));
}

// Lives around a sorted-alpha batch, including an ordinary GL fallback or a
// replacement pair. Its destructor runs on continue as well as normal exit.
class DrawScope
{
    std::string prefix, description;
    int width, height;
    unsigned replacements = 0;
public:
    template<typename Describe>
    DrawScope(bool eligible, int w, int h, Describe describe) : width(w), height(h)
    {
        if (!eligible) return;
        prefix = begin();
        if (prefix.empty()) return;
        activeDraw = prefix;
        description = describe();
        snapshot(prefix + "-before", width, height, 0, description);
    }
    void replaced(unsigned count) { replacements = count; }
    ~DrawScope()
    {
        if (prefix.empty()) return;
        snapshot(prefix + "-after", width, height, 0,
            description + "\nreplacement_count=" + std::to_string(replacements));
        activeDraw.clear();
    }
};
}
