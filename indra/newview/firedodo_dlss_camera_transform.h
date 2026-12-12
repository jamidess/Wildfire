#pragma once
#include <glm/glm.hpp>

namespace firedodo_dlss
{
// Invert and cancel the large camera translations in double precision BEFORE
// reducing the relative transform to the float uniform consumed by the GPU.
// Promoting an already-computed float inverse/product would be too late.
inline glm::mat4 relativeClipTransform(const glm::mat4& current,const glm::mat4& previous)
{
    return glm::mat4(glm::dmat4(previous)*glm::inverse(glm::dmat4(current)));
}
}
