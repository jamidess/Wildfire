// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_capture_errors.h"
#include <cstdlib>
#include <iostream>
#include <vector>

static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
int main()
{
    using firedodo_native::GLCaptureErrors;
    unsigned calls=0;
    GLCaptureErrors disabled(false);
    require(disabled.checkpoint("ordinary","disabled",[&]{++calls; return 1280u;}) &&
        calls==0 && !disabled.failed(),"disabled tracing never consumes production errors");
    GLCaptureErrors trace(true);
    require(trace.checkpoint("scene","complete",[]{return 0u;}) && !trace.failed(),"clean boundary");
    const std::vector<unsigned> errors={1280,1282,0}; std::size_t cursor=0;
    require(!trace.checkpoint("shadow","readback-and-restore",[&]{return errors[cursor++];}) &&
        cursor==3 && trace.first()==1280 && trace.count()==2 &&
        trace.stage()=="shadow" && trace.operation()=="readback-and-restore", "first boundary retains all errors");
    require(!trace.checkpoint("radiance","GL_TEXTURE_BASE_LEVEL",[]{return 0u;}) &&
        trace.first()==1280 && trace.count()==2 && trace.stage()=="shadow",
        "later clean queries cannot make failed capture admissible or overwrite provenance");
    require(!trace.checkpoint("radiance","GL_TEXTURE_WRAP_R",[n=0u]() mutable {return n++?0u:1281u;}) &&
        trace.first()==1280 && trace.count()==3,"later errors counted without overwriting first");
    GLCaptureErrors pending(true);
    require(!pending.checkpoint("radiance","entry-pending",[]{return 1280u;}) &&
        pending.drainLimit() && pending.count()==32 && pending.operation()=="entry-pending",
        "bounded drain fails closed and distinguishes pending errors from query errors");
    std::cout<<"[PASS] One-shot GL error provenance: disabled isolation, first-error ownership, persistent rejection and bounded draining"<<std::endl;
}
