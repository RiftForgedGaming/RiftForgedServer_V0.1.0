#version 450 core
#extension GL_GOOGLE_include_directive : require
#include "rr_glsl.glslinc"

layout(location = RR_ATTR_POSITION0) in vec3 aPos;
layout(location = RR_ATTR_NORMAL0)   in vec3 aNrm;
layout(location = RR_ATTR_TEXCOORD0) in vec2 aUV;

out VS2PS {
    vec3 N;
    vec2 uv;
} v2p;

void main() {
    vec4 wpos = M_obj * vec4(aPos, 1.0);
    gl_Position = M_proj * M_view * wpos;
    v2p.N  = mat3(M_objIT) * aNrm;
    v2p.uv = aUV;
}
