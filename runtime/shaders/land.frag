#version 450
#extension GL_GOOGLE_include_directive : require
// The land beyond the game's own ground, in the same colours and the same haze.
layout(location = 0) in vec3 v_at;
layout(location = 1) in vec3 v_to;
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2DArray pictures;
layout(push_constant) uniform PC { vec4 right, down, ahead, at, depth, tint; } pc;
#include "sea.glsl"

void main() {
    vec4 t = texture(pictures, v_at);
    float water = 1.0 - smoothstep(0.55, 0.92, t.a), far = length(v_to), left = clear_after(far);
    vec3 v = v_to / far, c = t.rgb * pc.tint.rgb;
    if (water < 1.0) c = min(c * in_the_light(out_there(v_to), far * sea.l_lens.x / sea.view.z, true), 1.0);
    if (water > 0.0) c = mix(c, sea_color(gl_FragCoord.xy / sea.view.z).rgb, water);
    // before the sky it is the sky itself that shows through the haze
    float cover = mix(1.0, left, smoothstep(-0.002, 0.002, dot(v, sea.rise.xyz)));
    out_color = vec4(mix(haze_along(v), c, left / cover) + grain(gl_FragCoord.xy), cover);
}
