#version 450
#extension GL_GOOGLE_include_directive : require
// The sea beyond the ground tiles, up to the horizon.  Drawn over the sky before
// anything else, so the rest of the scene lies on top of it.
layout(location = 0) out vec4 out_color;
#include "sea.glsl"

void main() {
    vec2 xy = gl_FragCoord.xy / sea.view.z;
    if (dot(sea.pq.xyz, vec3(xy, 1.0)) <= 1.2e-6) discard;      // at or above the horizon
    vec4 w = sea_color(xy);
    vec3 v = normalize(look(xy));
    // of one piece with the water of the ground tiles; only right below the horizon it runs into the sky
    if (sea.reach.w > 0.0) out_color = vec4(mix(haze_along(v), w.rgb, w.a) + grain(gl_FragCoord.xy), smoothstep(0.0, 0.004, -dot(v, sea.rise.xyz)));
    else out_color = vec4(w.rgb, w.a * sea.view.w);
}
