// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent legacy oracle and hidden-context pixel checks; no viewer required.
#pragma once
#include "../../llrender/llspellcheckline.h"
#include <vector>
#include <array>
#include <chrono>
namespace spellcheck_test
{
using Point=std::array<int,2>;
inline std::vector<Point> legacy(int start,int end,int bottom)
{
    std::vector<Point> points;
    while(start+1<end)
    {
        points.push_back({start,bottom}); points.push_back({start+2,bottom-2});
        if(start+3<end)
        { points.push_back({start+2,bottom-3}); points.push_back({start+4,bottom-1}); }
        start+=4;
    }
    return points;
}
inline void run()
{
    unsigned cases=0;
    for(int start : {-200,-1,0,9,100}) for(int width=-2;width<5000;++width)
    {
        std::vector<Point> points;
        unsigned begins=0,ends=0;
        ll_spellcheck::drawLine(start,start+width,23,[&](){++begins;},
            [&](int x,int y){points.push_back({x,y});},[&](){++ends;});
        require(points==legacy(start,start+width,23),"batched squiggle exact legacy vertex sequence");
        require(begins==unsigned(!points.empty()) && ends==begins,"squiggle one setup or empty no-op");
        ++cases;
    }
    glViewport(0,0,64,64); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glDisable(GL_TEXTURE_2D); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glPixelStorei(GL_PACK_ALIGNMENT,1);
    unsigned images=0;
    for(float scale : {.75f,1.f,1.5f,2.f}) for(bool clip : {false,true})
    for(int width : {0,1,2,3,4,5,6,7,31,85,4200})
    {
        std::array<unsigned char,64*64*3> before{},after{};
        auto draw=[&](bool batch, auto& pixels)
        {
            glDisable(GL_SCISSOR_TEST); glClearColor(.17f,.23f,.31f,1); glClear(GL_COLOR_BUFFER_BIT);
            glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,64,0,64,-1,1);
            glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glTranslatef(.25f,.5f,0); glScalef(scale,scale,1);
            if(clip) {glScissor(7,4,37,49); glEnable(GL_SCISSOR_TEST);}
            glColor4ub(255,0,0,200);
            for(int bottom : {12,30,48})
            {
                if(batch)
                {
                    // Model LLRender's automatic even-vertex split beyond 2048.
                    unsigned count=0;
                    ll_spellcheck::drawLine(-3,width-3,bottom,[](){glBegin(GL_LINES);},
                        [&](int x,int y){if(count>2048 && count%2==0){glEnd();glBegin(GL_LINES);count=0;}
                            glVertex2i(x,y);++count;},[](){glEnd();});
                }
                else
                {
                    auto points=legacy(-3,width-3,bottom);
                    for(size_t i=0;i<points.size();i+=2)
                    {glBegin(GL_LINES);glVertex2iv(points[i].data());glVertex2iv(points[i+1].data());glEnd();}
                }
                // A differently colored subsequent primitive must retain ordering.
                glColor4ub(0,220,100,110); glBegin(GL_LINES);
                glVertex2i(8,bottom-1);glVertex2i(48,bottom-1);glEnd();glColor4ub(255,0,0,200);
            }
            glReadPixels(0,0,64,64,GL_RGB,GL_UNSIGNED_BYTE,pixels.data());
        };
        draw(false,before);draw(true,after);
        require(before==after,"batched squiggle pixels match under scaling clipping and overlap");
        require(glGetError()==GL_NO_ERROR,"squiggle image GL error");
        ++images;
    }
    glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
    glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    std::cout<<"[PASS] Spell-check lines: "<<cases<<" independent vertex cases, "<<images
        <<" exact legacy/batched GL images including long-run split (not viewer FPS)"<<std::endl;
}
}
