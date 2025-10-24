$input a_position
$output v_uv, v_worldPos

#include "bgfx_shader.sh"

uniform vec4 u_macro; // { originX, originZ, invSizeX, invSizeZ }

void main()
{
    vec4 lp = vec4(a_position, 1.0);
    gl_Position = mul(u_modelViewProj, lp);

    vec3 wp = mul(u_model[0], lp).xyz;

    v_uv = vec2(
        (wp.x - u_macro.x) * u_macro.z,
        (wp.z - u_macro.y) * u_macro.w
    );

    v_worldPos = wp;
}