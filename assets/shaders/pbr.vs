#version 330

// BRITE's PBR vertex stage. Compiled into the engine from this file; see the
// note at the top of pbr.fs.
//
// THE VARIANT: BRITE_INSTANCED 1 draws an instanced draw (RenderPass.hpp,
// InstancedModelDrawCommand). Each copy's placement and tint come in as
// attributes, one per instance; matModel and matNormal are then unused and mvp is
// the view times the projection alone.
#ifndef BRITE_INSTANCED
#define BRITE_INSTANCED 0
#endif

// THE VARIANT: BRITE_SKINNED 1 draws a posed skinned model (ModelPose.hpp),
// skinned here rather than on the CPU. Each vertex is bound to up to four bones
// by index and weight, attributes the backend attaches to the mesh at load; the
// pose comes in as each bone's matrix -- from its rest placement to its posed
// one, as raylib's CPU skinner builds it -- in boneRows, three rows a bone (the
// fourth row of an affine matrix is always 0 0 0 1, so it is not sent).
// BRITE_SKIN_BONES is how many bones the array holds, and the backend's
// RaylibRenderBackend::MostGpuSkinBones says the same (a test holds the two
// equal). 64 bones are 192 vectors, which with the three matrices below leaves
// 52 of the 256 vertex uniform vectors a minimum GLSL ES 3.00 device has. A
// variant without it is the source as it stands: not one token of main()
// differs from it once the preprocessor has run.
#ifndef BRITE_SKINNED
#define BRITE_SKINNED 0
#endif
#if BRITE_SKINNED && BRITE_INSTANCED
#error an instanced draw is drawn at rest, never skinned
#endif
#define BRITE_SKIN_BONES 64

// Input vertex attributes
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexTangent;
in vec4 vertexColor;
#if BRITE_INSTANCED
// raylib binds instanceTransform to location 9 (9 to 12, a column each); the
// tint takes the next free one. The backend fills both from its instance buffer.
layout(location = 9) in mat4 instanceTransform;
layout(location = 13) in vec4 instanceTint;
#endif
#if BRITE_SKINNED
// The locations raylib names for bone indices and weights; the indices are
// bytes, read as whole floats.
layout(location = 7) in vec4 vertexBoneIndices;
layout(location = 8) in vec4 vertexBoneWeights;
uniform vec4 boneRows[3*BRITE_SKIN_BONES];
#endif

// Input uniform values
uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;

// Output vertex attributes (to fragment shader)
out vec3 fragPosition;
out vec2 fragTexCoord;
out vec4 fragColor;
out vec3 fragNormal;
out mat3 TBN;

void main()
{
#if BRITE_SKINNED
    // Each bone the vertex is bound to takes it where that bone's matrix takes
    // it, and the vertex goes to the sum of those places weighted -- as raylib's
    // CPU skinner does it, a bone of weight 0 skipped. Its matrix M, rows a b c
    // of the linear part and the translation in the fourth column:
    //   the position  p -> (a.p + a.w, b.p + b.w, c.p + c.w)
    //   the normal    n -> inverse-transpose(M) n, whose rows are
    //                      (b x c, c x a, a x b) / det, det = a . (b x c)
    //                 -- the CPU skinner's transpose(invert(M)), without an
    //                 inverse: a bone scaled unevenly still bends its normals
    //                 as the surface bends;
    //   the tangent   t -> (a.t, b.t, c.t): a direction along the surface,
    //                 carried as the surface is (the CPU skinner leaves it at
    //                 rest).
    // An index past the array is held to its last bone; the backend skins on
    // the CPU any model with more bones than the array holds.
    vec4 boundAt = vec4(vertexPosition, 1.0);
    vec3 skinnedPosition = vec3(0.0);
    vec3 skinnedNormal = vec3(0.0);
    vec3 skinnedTangent = vec3(0.0);
    for (int k = 0; k < 4; ++k)
    {
        float weight = vertexBoneWeights[k];
        if (weight == 0.0) continue;
        int bone = min(int(vertexBoneIndices[k]), BRITE_SKIN_BONES - 1);
        vec4 a = boneRows[3*bone];
        vec4 b = boneRows[3*bone + 1];
        vec4 c = boneRows[3*bone + 2];
        skinnedPosition += weight*vec3(dot(a, boundAt), dot(b, boundAt), dot(c, boundAt));
        vec3 bc = cross(b.xyz, c.xyz);
        vec3 ca = cross(c.xyz, a.xyz);
        vec3 ab = cross(a.xyz, b.xyz);
        float det = dot(a.xyz, bc);
        skinnedNormal += weight*vec3(dot(bc, vertexNormal), dot(ca, vertexNormal), dot(ab, vertexNormal))/det;
        skinnedTangent += weight*vec3(dot(a.xyz, vertexTangent.xyz), dot(b.xyz, vertexTangent.xyz),
                                      dot(c.xyz, vertexTangent.xyz));
    }
#define BRITE_VERTEX_POSITION skinnedPosition
#define BRITE_VERTEX_NORMAL skinnedNormal
#define BRITE_VERTEX_TANGENT skinnedTangent
#else
#define BRITE_VERTEX_POSITION vertexPosition
#define BRITE_VERTEX_NORMAL vertexNormal
#define BRITE_VERTEX_TANGENT vertexTangent.xyz
#endif

    // matNormal is the inverse-transpose of matModel, supplied by the backend
    // per draw, so a non-uniformly scaled model still gets normals perpendicular
    // to its faces. It used to be recomputed here per vertex with inverse(),
    // which is the one thing a vertex shader should never do.
#if BRITE_INSTANCED
    // A copy's normal matrix without an inverse: the inverse-transpose of the
    // placement's 3x3 is its cofactor matrix over its determinant, and the
    // cofactor's columns are the cross products of the placement's. The normals
    // are normalised below, so only the determinant's sign is kept: a mirrored
    // copy (a negative scale) turns its normals back out.
    mat4 model = instanceTransform;
    mat3 placement = mat3(model);
    mat3 normalMatrix = mat3(cross(placement[1], placement[2]), cross(placement[2], placement[0]),
                             cross(placement[0], placement[1]));
    normalMatrix *= sign(dot(placement[0], cross(placement[1], placement[2])));
#else
    mat4 model = matModel;
    mat3 normalMatrix = mat3(matNormal);
#endif

    fragPosition = vec3(model*vec4(BRITE_VERTEX_POSITION, 1.0));
    // As the mesh gives it: a texture spans its UV range once. It was doubled
    // here, which drew every texture twice across and twice down; repeating a
    // texture is the fragment stage's tiling uniform's job.
    fragTexCoord = vertexTexCoord;
    // The vertex colour was declared and never passed on, which is why a model
    // with baked colours drew as if it had none.
    fragColor = vertexColor;
#if BRITE_INSTANCED
    fragColor *= instanceTint;
#endif
    fragNormal = normalize(normalMatrix*BRITE_VERTEX_NORMAL);

    // Tangent frame, only meaningful when a normal map is bound. A mesh without
    // tangents gets the attribute default (all zero), so nothing here may be
    // relied on unless useTexNormal is set.
    vec3 fragTangent = normalize(normalMatrix*BRITE_VERTEX_TANGENT);
    fragTangent = normalize(fragTangent - dot(fragTangent, fragNormal)*fragNormal);
    // The tangent's w is its handedness, +1 or -1, as glTF defines it: the
    // bitangent is cross(normal, tangent) times w. Without it, a mirrored UV
    // layout reads its normal map's green channel upside down.
    vec3 fragBinormal = cross(fragNormal, fragTangent)*vertexTangent.w;
    TBN = transpose(mat3(fragTangent, fragBinormal, fragNormal));

    // Calculate final vertex position
#if BRITE_INSTANCED
    gl_Position = mvp*model*vec4(BRITE_VERTEX_POSITION, 1.0);
#else
    gl_Position = mvp*vec4(BRITE_VERTEX_POSITION, 1.0);
#endif
}
