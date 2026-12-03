#version 330

// MOTION BLUR'S VELOCITY DRAW (RenderPass.hpp, MotionBlurSettings): a moving draw's mesh, or an opted-out one's, drawn
// a second time into the velocity target with where each point is now and where it was last frame. Position alone
// (and a skinned draw's bones, below), through a vertex array of the backend's own, so no mesh's own arrays are
// touched. Embedded (CMakeLists.txt).
//
// BRITE_INSTANCED 1: an instanced draw (InstancedModelDrawCommand), each copy's placement now and last frame an
// attribute, a column a location (1 to 4, and 5 to 8); the two view-projections are then uniforms of their own.
#ifndef BRITE_INSTANCED
#define BRITE_INSTANCED 0
#endif

// BRITE_SKINNED 1: a posed skinned draw (ModelPose.hpp), skinned here exactly as pbr.vs's skinned variant skins its lit
// draw -- the same bone indices and weights, at the same locations (7 and 8, bound by the backend into this draw's own
// vertex array), the same bone rows, the same sums -- so its velocity is written from the vertices its lit draw put on
// the target, at the depth the scene stored. One pose skins both ends of the motion: a skinned draw is blurred by its
// placement only (RenderPass.hpp, ModelDrawCommand::Previous), so last frame's point is this pose's under last frame's
// placement. BRITE_SKIN_BONES is pbr.vs's; 64 bones are 192 vectors, which with mvpNow and mvpBefore is 200 of the 256
// vertex uniform vectors a minimum GLSL ES 3.00 device has. A variant without it is the source as it stands: not one
// token of main() differs from it once the preprocessor has run.
#ifndef BRITE_SKINNED
#define BRITE_SKINNED 0
#endif
#if BRITE_SKINNED && BRITE_INSTANCED
#error an instanced draw is drawn at rest, never skinned
#endif
#define BRITE_SKIN_BONES 64

layout(location = 0) in vec3 vertexPosition;
#if BRITE_SKINNED
layout(location = 7) in vec4 vertexBoneIndices;
layout(location = 8) in vec4 vertexBoneWeights;
uniform vec4 boneRows[3*BRITE_SKIN_BONES];
#endif
#if BRITE_INSTANCED
layout(location = 1) in mat4 instanceNow;
layout(location = 5) in mat4 instanceBefore;
uniform mat4 viewProjectionNow;
uniform mat4 viewProjectionBefore;
#else
uniform mat4 mvpNow;
uniform mat4 mvpBefore;
#endif

out vec4 clipNow;
out vec4 clipBefore;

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
#if BRITE_INSTANCED
    clipNow = viewProjectionNow*instanceNow*vec4(BRITE_VERTEX_POSITION, 1.0);
    clipBefore = viewProjectionBefore*instanceBefore*vec4(BRITE_VERTEX_POSITION, 1.0);
#else
    clipNow = mvpNow*vec4(BRITE_VERTEX_POSITION, 1.0);
    clipBefore = mvpBefore*vec4(BRITE_VERTEX_POSITION, 1.0);
#endif
    gl_Position = clipNow;
}
