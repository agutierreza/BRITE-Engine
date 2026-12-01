// A material's specular share (PBRMaterial::Specular, glTF's KHR_materials_specular specularFactor), on the GPU under
// a hidden window (HiddenWindowScene.hpp), in an HDR pass read back as linear light, so every value is pbr.fs's lit
// colour as it is, with no curve. Every expected value is worked by hand above its assertion, from the textbook
// Cook-Torrance the shader implements, with a directional sun of intensity pi (which cancels the 1/pi of both terms):
//
//   Lo = (kD albedo / pi + D G F / (4 N.V N.L)) x pi x N.L
//   D = a / (pi (N.H^2 (a - 1) + 1)^2), a = roughness^4;   G = g(N.V) g(N.L), g(x) = x / (x (1 - k) + k),
//   k = (roughness + 1)^2 / 8;   F = F0 + (F90 - F0)(1 - H.V)^5;   kD = (1 - F)(1 - metallic)
//
// with a non-metal's F0 = 0.04 x Specular and F90 = Specular (a metal's F0 its albedo and F90 1). Everything is read
// at column 31, row 32, where the fragment is (-0.03125, -0.03125, 0) and the view, from the camera at (0, 0, 5), is
// V = (0.03125, 0.03125, 5) / 5.000195 = (0.0062498, 0.0062498, 0.9999609). Beside each case is the mutation that turns
// it red.

#include "HiddenWindowScene.hpp"
#include "ScratchFolder.hpp"

#include <cmath>
#include <string>

using HiddenWindow::SIZE;

namespace {

class MaterialSpecular : public HiddenWindow::Scene {
  protected:
    // The draw of `model` lit, in `tint`, at `roughness`, with `specular`.
    static BRITE::ModelDrawCommand Lit(BRITE::ModelHandle model, BRITE::Color tint, float roughness, float specular) {
        BRITE::ModelDrawCommand draw = Unlit(model, tint);
        draw.Material.Unlit = false;
        draw.Material.DoubleSided = false;
        draw.Material.Roughness = roughness;
        draw.Material.Specular = specular;
        return draw;
    }
    // An HDR pass with one sun travelling `direction` at intensity pi, no ambient.
    static BRITE::RenderPass SunPass(BRITE::Vector3 direction) {
        BRITE::RenderPass pass;
        pass.Post.Hdr = true;
        pass.Post.Samples = 1;
        BRITE::Light sun;
        sun.Direction = direction;
        sun.Intensity = BRITE::Pi;
        pass.Lights.push_back(sun);
        return pass;
    }
    // The red light the last HDR pass put at `column` on row 32.
    float RedAt(int column) {
        const std::vector<float> linear = LinearScene();
        return linear[static_cast<std::size_t>((SIZE - 1 - 32) * SIZE + column) * 4];
    }
    // `draws` drawn in one HDR pass lit as `pass` says; the red light at column 31.
    float Lit31(BRITE::RenderPass pass, std::vector<BRITE::ModelDrawCommand> draws) {
        pass.ModelCommands = std::move(draws);
        Picture(pass);
        return RedAt(31);
    }
};

constexpr BRITE::Vector3 FROM_BEHIND_THE_CAMERA = {0.0f, 0.0f, -1.0f};

} // namespace

// HEAD ON: a white quad facing the camera, roughness 0.5, the sun from behind the camera, so N = L = +z.
//   N.L = 1; N.V = 0.9999609; H = normalize(V + L), N.H = H.V = 0.9999902, so (1 - H.V)^5 is 9e-26 and F = F0.
//   a = 0.5^4 = 0.0625; N.H^2 = 0.9999805, d = 0.9999805 x -0.9375 + 1 = 0.0625183, D = 0.0625 / (pi 0.0039086) =
//   5.08998; k = 1.5^2 / 8 = 0.28125, G = 0.9999609 / (0.9999609 x 0.71875 + 0.28125) x 1 = 0.9999890.
//   So D G / (4 N.V N.L) x pi = 5.08998 x 0.9999890 / 3.9998438 x pi = 3.99778, and Lo = kD + 3.99778 F:
//     Specular 1:   F = 0.04, kD = 0.96:  0.96 + 0.159911 = 1.119911
//     Specular 0.5: F = 0.02, kD = 0.98:  0.98 + 0.079956 = 1.059956
//     Specular 0:   F = 0,    kD = 1:     1.0 -- the albedo's diffuse alone
//     Specular 2:   held to 1, 1.119911.
// Mutations: the uniform never set (or the shader ignoring it) -> 1.119911 for all four, red; F0 left at 0.04 whatever
//   the share -> 1.119911 again; the share not held to 1 -> Specular 2 reads 0.92 + 0.319822 = 1.239822, red.
TEST_F(MaterialSpecular, TheShareScalesWhatANonMetalReflectsHeadOn) {
    const BRITE::ModelHandle quad = Quad(-2, -2, 2, 2, 0);
    for (const auto& [specular, expected] :
         {std::pair{1.0f, 1.119911f}, std::pair{0.5f, 1.059956f}, std::pair{0.0f, 1.0f}, std::pair{2.0f, 1.119911f}}) {
        EXPECT_NEAR(Lit31(SunPass(FROM_BEHIND_THE_CAMERA), {Lit(quad, {255, 255, 255, 255}, 0.5f, specular)}), expected,
                    3e-3f)
            << "Specular " << specular;
    }
}

// THE GLARE: a dark quad (albedo 64/255, linear 0.2509804^2.2 = 0.0477758), roughness 1, seen at a grazing 10 degrees
// with the sun 10 degrees above it on the far side -- the low sun across rough ground ahead. The geometry lies in the
// plane of +z and u = (1, -1, 0) / sqrt 2, which the view's small x and y cancel out of (V.u = 0):
//   N = cos 10 u + sin 10 z = (0.6963642, -0.6963642, 0.1736482);
//   L = sin 20 u - cos 20 z = (0.2418448, -0.2418448, -0.9396926), so the sun travels -L;
//   N.L = sin 10 = 0.1736482; N.V = 0.1736482 x 0.9999609 = 0.1736414;
//   L.V = -0.9396926 x 0.9999609 = -0.9396559, |V + L| = sqrt(2 + 2 L.V) = 0.3474020, H.V = (1 + L.V) / |V + L| =
//   0.1737010; (1 - H.V)^5 = 0.8262990^5 = 0.3851998.
//   Roughness 1: a = 1, D = 1/pi at any N.H; k = 0.5, g(x) = 2x / (x + 1): g(N.V) = 0.2959020, g(N.L) = 0.2959118,
//   G = 0.0875609; G / (4 N.V) = 0.1260657 (pi D = 1, and N.L cancels), so Lo = kD 0.0477758 x 0.1736482 + 0.1260657 F.
//     Specular 1: F = 0.04 + 0.96 x 0.3851998 = 0.4097918, kD = 0.5902082:
//                 0.0048965 + 0.0516607 = 0.0565572 -- the specular ten times the diffuse: the glare.
//     Specular 0: F = 0, kD = 1: 0.0082962, the diffuse alone.
// Mutation: F90 left at 1 for a non-metal -> F = 0.3851998 at Specular 0, kD = 0.6148002: 0.0051005 + 0.0485605 =
//   0.0536610, red.
TEST_F(MaterialSpecular, AMatteSurfaceShowsNoSheenTowardALowSun) {
    const float r = 1.0f / std::sqrt(2.0f);
    const float c10 = std::cos(BRITE::Pi / 18.0f), s10 = std::sin(BRITE::Pi / 18.0f);
    const float c20 = std::cos(BRITE::Pi / 9.0f), s20 = std::sin(BRITE::Pi / 9.0f);
    const BRITE::Vector3 n = {c10 * r, -c10 * r, s10};
    const BRITE::ModelHandle ground = Quad(-2, -2, 2, 2, 0, {n, n, n, n});
    const BRITE::Vector3 travels = {-s20 * r, s20 * r, c20};
    EXPECT_NEAR(Lit31(SunPass(travels), {Lit(ground, {64, 64, 64, 255}, 1.0f, 1.0f)}), 0.0565572f, 1e-3f)
        << "Specular 1: the glare";
    EXPECT_NEAR(Lit31(SunPass(travels), {Lit(ground, {64, 64, 64, 255}, 1.0f, 0.0f)}), 0.0082962f, 1e-3f)
        << "Specular 0: matte";
}

// A METAL'S REFLECTANCE IS ITS ALBEDO, whatever its Specular: the head-on white quad, roughness 0.5, Metallic 1.
//   F0 = albedo = 1 and F90 = 1, so F = 1 and kD = 0: Lo = 3.99778 x 1 = 3.99778 at Specular 1 and at Specular 0.
// Mutation: the share applied to the metal's reflectance too (F0 and F90 times Specular after the blend) -> 0 at
//   Specular 0, red.
TEST_F(MaterialSpecular, AMetalIgnoresTheShare) {
    const BRITE::ModelHandle quad = Quad(-2, -2, 2, 2, 0);
    for (const float specular : {1.0f, 0.0f}) {
        BRITE::ModelDrawCommand metal = Lit(quad, {255, 255, 255, 255}, 0.5f, specular);
        metal.Material.Metallic = 1.0f;
        EXPECT_NEAR(Lit31(SunPass(FROM_BEHIND_THE_CAMERA), {metal}), 3.99778f, 0.012f) << "Specular " << specular;
    }
}

// EACH DRAW HAS ITS OWN SHARE: two halves in one pass, the left (x -2..0) matte and drawn first, the right (x 0..2) at
// the default. Column 31 is the left's, column 32 the right's, at x = +0.03125, where V = (-0.03125, 0.03125, 5) /
// 5.000195 has the same N.V and H.V as at column 31: the head-on values, 1.0 on the left and 1.119911 on the right.
// Mutation: the uniform set only when a draw asks for less than 1 -> the right keeps the left's 0: 1.0, red.
TEST_F(MaterialSpecular, ADrawsShareDoesNotOutliveIt) {
    BRITE::RenderPass pass = SunPass(FROM_BEHIND_THE_CAMERA);
    pass.ModelCommands = {Lit(Quad(-2, -2, 0, 2, 0), {255, 255, 255, 255}, 0.5f, 0.0f),
                          Lit(Quad(0, -2, 2, 2, 0), {255, 255, 255, 255}, 0.5f, 1.0f)};
    Picture(pass);
    EXPECT_NEAR(RedAt(31), 1.0f, 3e-3f) << "the matte left";
    EXPECT_NEAR(RedAt(32), 1.119911f, 3e-3f) << "the default right";
}

// THE ENVIRONMENT'S REFLECTION FOLLOWS THE SHARE TOO. A black quad (no diffuse) under a pass whose environment is one
// white texel (light 1), no lights, roughness 0.5, its normals turned to grazing: N = (5, 0, -0.03125) / 5.0000977,
// so N.V = (5 x 0.03125 - 0.03125 x 5) / ... = 0 exactly and (1 - N.V)^5 = 1. The shader's environment Fresnel is
// then F = max(F90 (1 - roughness), F0) = max(0.5 F90, F0), and EnvBRDFApprox(0.5, 0) gives r = 0.5 c0 + c1 = (0.5,
// 0.02875, 0.754, -0.029), a004 = min(0.25, 2^0) x 0.5 + 0.02875 = 0.15375, A = -1.04 x 0.15375 + 0.754 = 0.5941 and
// B = 1.04 x 0.15375 - 0.029 = 0.1309. The reflection is the map times F A + F90 B:
//   Specular 1:   F = 0.5,  F90 = 1:    0.5 x 0.5941 + 0.1309 = 0.42795
//   Specular 0.5: F = 0.25, F90 = 0.5:  0.148525 + 0.06545 = 0.213975
//   Specular 0:   0.
// Mutations: the environment's Fresnel aiming at (1 - roughness) whatever the share -> Specular 0.5 reads 0.5 x 0.5941
//   + 0.06545 = 0.3625, red; the bias B left whole -> 0.148525 + 0.1309 = 0.279425, red.
TEST_F(MaterialSpecular, TheEnvironmentsReflectionFollowsTheShare) {
    BRITE::Test::ScratchFolder folder("material_specular_environment");
    const std::string path = (folder.path / "white.png").string();
    ::Image image = ::GenImageColor(1, 1, {255, 255, 255, 255});
    ::ExportImage(image, path.c_str());
    ::UnloadImage(image);
    const BRITE::TextureHandle white = m_backend.LoadTexture(path.c_str());
    ASSERT_NE(white, BRITE::NullTextureHandle);
    const float length = std::sqrt(25.0f + 0.03125f * 0.03125f);
    const BRITE::Vector3 grazing = {5.0f / length, 0.0f, -0.03125f / length};
    const BRITE::ModelHandle quad = Quad(-2, -2, 2, 2, 0, {grazing, grazing, grazing, grazing});
    for (const auto& [specular, expected] :
         {std::pair{1.0f, 0.42795f}, std::pair{0.5f, 0.213975f}, std::pair{0.0f, 0.0f}}) {
        BRITE::RenderPass pass;
        pass.Post.Hdr = true;
        pass.Post.Samples = 1;
        pass.Environment.IrradianceMap = white;
        pass.Environment.PrefilterMap = white;
        EXPECT_NEAR(Lit31(pass, {Lit(quad, {0, 0, 0, 255}, 0.5f, specular)}), expected, 2e-3f)
            << "Specular " << specular;
    }
    m_backend.UnloadTexture(white);
}
