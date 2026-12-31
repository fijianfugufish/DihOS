#version 300 es
precision highp float;

in vec2 v_uv;
uniform sampler2D u_texture;
uniform vec4 u_effect;
out vec4 out_colour;

void main()
{
    vec4 source = texture(u_texture, v_uv);
    /* Bring-up witness for program switching.  Retaining the texture read
     * keeps this pipeline's resource contract identical to the compositor,
     * while inversion makes execution impossible to miss. */
    out_colour = vec4(vec3(1.0) - source.rgb, source.a);
}
