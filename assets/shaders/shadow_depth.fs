#version 330

// THE SUN-SHADOW DEPTH PASS: only depth is written. A cut-out (a draw's AlphaMask, a file's MASK) casts the shape it
// cuts, by the same test the lit shader cuts it with: the draw's colour times the vertex colour times the albedo
// texture, against the cutoff. Embedded (CMakeLists.txt).
//
// The depth written is the point's own (lightDepth, shadow_depth.vs) clamped onto the box: a caster beyond the near
// side, toward the sun, lands on it (pancaking) and still shades everything in the box; one beyond the far side lands
// on the far side and shades nothing. Since the shader writes the depth, the fixed-function polygon offset does not
// reach it: the same slope-scaled offset against acne -- 1.5 x the depth's slope across a texel, plus 2 of the 24-bit
// map's steps -- is added here.

in vec2 fragTexCoord;
in vec4 fragColor;
in float lightDepth;
out vec4 finalColor;

uniform sampler2D texture0; // the mesh's albedo
uniform vec4 colDiffuse;
uniform int alphaMask;
uniform float alphaCutoff;

void main()
{
    // The slope first: a derivative is only defined while every fragment of the quad is still running.
    float depth = lightDepth*0.5 + 0.5;
    float slope = max(abs(dFdx(depth)), abs(dFdy(depth)));
    if (alphaMask == 1 && colDiffuse.a*fragColor.a*texture(texture0, fragTexCoord).a < alphaCutoff) discard;
    gl_FragDepth = clamp(depth + 1.5*slope + 2.0/16777215.0, 0.0, 1.0);
    finalColor = vec4(1.0);
}
