#version 300 es
// Paired with compositor_textured.vert. Input is opaque.
precision highp float;
in vec2 v_uv;
uniform highp sampler2D u_texture;
// xy = normalized tap offset, zw = last valid texel centre in the source.
// The active image starts at (0,0), with clamp-to-edge addressing.
uniform vec4 u_filter;
out vec4 out_colour;

void main()
{
    vec2 lo = min(v_uv - u_filter.xy, u_filter.zw);
    vec2 hi = min(v_uv + u_filter.xy, u_filter.zw);
    vec3 sum = texture(u_texture, lo).rgb + texture(u_texture, hi).rgb
             + texture(u_texture, vec2(lo.x, hi.y)).rgb
             + texture(u_texture, vec2(hi.x, lo.y)).rgb;
    out_colour = vec4(sum * 0.25, 1.0);
}
