#version 330

// THE SUN-SHADOW DEPTH PASS (RenderPass.hpp, ShadowSettings): a caster's mesh drawn from the light into a tile of the
// atlas. Position, and what a cut-out needs. Embedded (CMakeLists.txt).
//
// PANCAKING. A cascade's depth range is its own slice's, so a caster can lie beyond it on the sun's side; it still
// shades the slice, and is drawn onto the near plane rather than cut away there. The clamp is per fragment
// (shadow_depth.fs), as GL_DEPTH_CLAMP would do it -- which WebGL 2 lacks: here the point's true depth goes on as
// lightDepth, and the vertex is held inside the clip volume's depth so no triangle is clipped against the near or far
// plane (a clip there would cut a triangle that crosses the plane at the held, not the true, depth). The projection is
// orthographic (w = 1), so the depth interpolates linearly across the triangle.

// BRITE_INSTANCED 1: an instanced caster (InstancedModelDrawCommand), each copy's placement and tint an attribute, as
// pbr.vs takes them; mvp is then the light's view times the cascade's projection alone.
#ifndef BRITE_INSTANCED
#define BRITE_INSTANCED 0
#endif

in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
#if BRITE_INSTANCED
layout(location = 9) in mat4 instanceTransform;
layout(location = 13) in vec4 instanceTint;
#endif

out vec2 fragTexCoord;
out vec4 fragColor;
out float lightDepth; // the point's depth in the cascade's box, -1 at its near side and 1 at its far, unclamped

uniform mat4 mvp;

void main()
{
    fragTexCoord = vertexTexCoord;
#if BRITE_INSTANCED
    fragColor = vertexColor*instanceTint;
    gl_Position = mvp*instanceTransform*vec4(vertexPosition, 1.0);
#else
    fragColor = vertexColor;
    gl_Position = mvp*vec4(vertexPosition, 1.0);
#endif
    lightDepth = gl_Position.z/gl_Position.w;
    gl_Position.z = clamp(gl_Position.z, -gl_Position.w, gl_Position.w);
}
