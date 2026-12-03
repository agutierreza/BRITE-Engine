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

// BRITE_SKINNED 1: a posed skinned caster (ModelPose.hpp), skinned here exactly as pbr.vs's skinned variant skins its
// lit draw -- the same bone indices and weights, at the same locations, the same bone rows, the same sums -- so the
// shadow is the pose's and lands where the lit surface is. Position only: depth needs nothing else. BRITE_SKIN_BONES is
// pbr.vs's; 64 bones are 192 vectors, which with mvp is 196 of the 256 vertex uniform vectors a minimum GLSL ES 3.00
// device has. A variant without it is the source as it stands: not one token of main() differs from it once the
// preprocessor has run.
#ifndef BRITE_SKINNED
#define BRITE_SKINNED 0
#endif
#if BRITE_SKINNED && BRITE_INSTANCED
#error an instanced caster is drawn at rest, never skinned
#endif
#define BRITE_SKIN_BONES 64

in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
#if BRITE_INSTANCED
layout(location = 9) in mat4 instanceTransform;
layout(location = 13) in vec4 instanceTint;
#endif
#if BRITE_SKINNED
layout(location = 7) in vec4 vertexBoneIndices;
layout(location = 8) in vec4 vertexBoneWeights;
uniform vec4 boneRows[3*BRITE_SKIN_BONES];
#endif

out vec2 fragTexCoord;
out vec4 fragColor;
out float lightDepth; // the point's depth in the cascade's box, -1 at its near side and 1 at its far, unclamped

uniform mat4 mvp;

void main()
{
#if BRITE_SKINNED
    // Each bone the vertex is bound to takes it where that bone's matrix takes it, weighted (pbr.vs says how).
    vec4 boundAt = vec4(vertexPosition, 1.0);
    vec3 skinnedPosition = vec3(0.0);
    for (int k = 0; k < 4; ++k)
    {
        float weight = vertexBoneWeights[k];
        if (weight == 0.0) continue;
        int bone = min(int(vertexBoneIndices[k]), BRITE_SKIN_BONES - 1);
        skinnedPosition += weight*vec3(dot(boneRows[3*bone], boundAt), dot(boneRows[3*bone + 1], boundAt),
                                       dot(boneRows[3*bone + 2], boundAt));
    }
#define BRITE_VERTEX_POSITION skinnedPosition
#else
#define BRITE_VERTEX_POSITION vertexPosition
#endif
    fragTexCoord = vertexTexCoord;
#if BRITE_INSTANCED
    fragColor = vertexColor*instanceTint;
    gl_Position = mvp*instanceTransform*vec4(BRITE_VERTEX_POSITION, 1.0);
#else
    fragColor = vertexColor;
    gl_Position = mvp*vec4(BRITE_VERTEX_POSITION, 1.0);
#endif
    lightDepth = gl_Position.z/gl_Position.w;
    gl_Position.z = clamp(gl_Position.z, -gl_Position.w, gl_Position.w);
}
