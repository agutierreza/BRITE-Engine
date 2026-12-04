// RenderPass::Geometry2DCommands and the resources they name (IRenderBackend::LoadGeometry2D, LoadTextureFromPixels,
// TextureSize), drawn by the raylib backend on the GPU under a hidden window (HiddenWindowScene.hpp) into a 64 x 64
// target and read back, top row first. A 2D geometry's positions are the target's pixels, top-left origin, y down; a
// pixel (x, y) is read at index y * 64 + x. Beside each case is the mutation that turns it red; each was run once.

#include "HiddenWindowScene.hpp"

#include <array>
#include <cstdint>

using HiddenWindow::SIZE;
using HiddenWindow::Within;

namespace {

class Geometry2D : public HiddenWindow::Scene {
  protected:
    void TearDown() override {
        for (const BRITE::Geometry2DHandle geometry : m_geometries)
            m_backend.UnloadGeometry2D(geometry);
        for (const BRITE::TextureHandle texture : m_textures)
            m_backend.UnloadTexture(texture);
        HiddenWindow::Scene::TearDown();
    }

    /// A rectangle (x0, y0)-(x1, y1) in one premultiplied colour, its texture read from (0, 0) at the first corner to
    /// (1, 1) at the opposite one. `clockwise`: wound clockwise as seen on the screen (y down), else anticlockwise.
    BRITE::Geometry2DHandle Rect(float x0, float y0, float x1, float y1, BRITE::Color colour, bool clockwise = true) {
        const std::array<BRITE::Vertex2D, 4> vertices = {{{{x0, y0}, colour, {0.0f, 0.0f}},
                                                          {{x1, y0}, colour, {1.0f, 0.0f}},
                                                          {{x1, y1}, colour, {1.0f, 1.0f}},
                                                          {{x0, y1}, colour, {0.0f, 1.0f}}}};
        // On the screen, y down: (x0,y0) -> (x1,y0) -> (x1,y1) turns clockwise.
        const std::array<std::uint32_t, 6> cw = {0, 1, 2, 0, 2, 3};
        const std::array<std::uint32_t, 6> ccw = {0, 2, 1, 0, 3, 2};
        const BRITE::Geometry2DHandle geometry = m_backend.LoadGeometry2D(vertices, clockwise ? cw : ccw);
        EXPECT_NE(geometry, BRITE::NullGeometry2DHandle);
        m_geometries.push_back(geometry);
        return geometry;
    }

    static BRITE::Geometry2DDrawCommand Draw(BRITE::Geometry2DHandle geometry) {
        BRITE::Geometry2DDrawCommand draw;
        draw.Geometry = geometry;
        return draw;
    }

    /// The pass drawn over black, read back.
    std::vector<BRITE::Color> Drawn(std::vector<BRITE::Geometry2DDrawCommand> commands) {
        BRITE::RenderPass pass;
        pass.ClearColor = {0, 0, 0, 255};
        pass.Geometry2DCommands = std::move(commands);
        return Picture(pass);
    }

    static BRITE::Color At(const std::vector<BRITE::Color>& pixels, int x, int y) {
        return pixels.at(static_cast<std::size_t>(y * SIZE + x));
    }

    std::vector<BRITE::Geometry2DHandle> m_geometries;
    std::vector<BRITE::TextureHandle> m_textures;
};

} // namespace

// An opaque blue (0, 0, 200) over the whole target, then over its left half a red at half opacity, PREMULTIPLIED:
// (100, 0, 0, 128) -- red 100 already times its alpha. Premultiplied blending keeps the source as it is and the target
// times 1 - 128/255 = 0.498: red 100 + 0 = 100, blue 0 + 200 x 0.498 = 99.6 -> (100, 0, 100). The right half stays
// blue. The red is wound one way and the blue the other, so a culled winding shows too.
// Mutations: straight-alpha blending (BLEND_ALPHA) -> red 100 x 0.502 = 50, red; the list drawn last to first -> the
// blue covers the red, (0, 0, 200) on the left, red; backface culling left on -> one of the two missing, red.
TEST_F(Geometry2D, DrawsPremultipliedInTheOrderGiven) {
    const auto blue = Rect(0, 0, 64, 64, {0, 0, 200, 255}, true);
    const auto red = Rect(0, 0, 32, 64, {100, 0, 0, 128}, false);
    const std::vector<BRITE::Color> pixels = Drawn({Draw(blue), Draw(red)});
    EXPECT_TRUE(Within(At(pixels, 16, 32), 100, 0, 100, 1))
        << int(At(pixels, 16, 32).r) << "," << int(At(pixels, 16, 32).b);
    EXPECT_TRUE(Within(At(pixels, 48, 32), 0, 0, 200, 1));
}

// A white square over the whole target, clipped to the scissor (16, 8, 32, 16): x 16..47, y 8..23 from the TOP. Inside
// it white; outside -- left of it, right of it, below it -- black. A scissor measured from the bottom (OpenGL's own
// origin, unflipped) would cover y 40..55 instead, and (20, 10) would be black. A second draw with no scissor after it
// is not clipped: the scissor is the command's, not left on.
// Mutations: the scissor ignored (BeginScissorMode skipped) -> (20, 30) and (8, 10) white, red; the scissor left on
// for the next command -> (60, 60) black, red.
TEST_F(Geometry2D, AScissorClipsItsCommandFromTheTopLeft) {
    const auto white = Rect(0, 0, 64, 64, {255, 255, 255, 255});
    const auto corner = Rect(56, 56, 64, 64, {0, 255, 0, 255});
    BRITE::Geometry2DDrawCommand clipped = Draw(white);
    clipped.Scissor = BRITE::Rectangle{16.0f, 8.0f, 32.0f, 16.0f};
    const std::vector<BRITE::Color> pixels = Drawn({clipped, Draw(corner)});
    EXPECT_TRUE(Within(At(pixels, 20, 10), 255, 255, 255, 0));
    EXPECT_TRUE(Within(At(pixels, 47, 23), 255, 255, 255, 0));
    EXPECT_TRUE(Within(At(pixels, 20, 30), 0, 0, 0, 0));
    EXPECT_TRUE(Within(At(pixels, 8, 10), 0, 0, 0, 0));
    EXPECT_TRUE(Within(At(pixels, 50, 10), 0, 0, 0, 0));
    EXPECT_TRUE(Within(At(pixels, 60, 60), 0, 255, 0, 0));
}

// A 2 x 2 texture made from pixels, top row first: red, green / blue, white. Its size reads back 2 x 2. Drawn on a
// 32 x 32 square at (0, 0) MOVED by (32, 32) -- the bottom-right quarter -- in white, so the texels show as they are.
// Read at the quarter's four outer corners: pixel (33, 33) samples u = (33.5 - 32) / 32 = 0.047, in texels
// 0.047 x 2 - 0.5 = -0.41 -- short of the first texel's centre, where a texture clamped at its edges reads that texel
// alone: exactly red. Likewise (62, 33) green, (33, 62) blue, (62, 62) white. (Wrapped instead of clamped, each would
// take 41% of the texel across the texture.) The top-left quarter, where the square was before its move, is black.
// Mutations: the translation ignored -> (8, 8) red and the bottom-right black, red; the texture not bound (the default
// white) -> (33, 33) white, red.
TEST_F(Geometry2D, ATextureFromPixelsDrawsWhereItsCommandMovesIt) {
    const std::array<BRITE::Color, 4> texels = {
        {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {255, 255, 255, 255}}};
    const BRITE::TextureHandle texture = m_backend.LoadTextureFromPixels(2, 2, texels);
    ASSERT_NE(texture, BRITE::NullTextureHandle);
    m_textures.push_back(texture);
    int width = 0, height = 0;
    EXPECT_TRUE(m_backend.TextureSize(texture, width, height));
    EXPECT_EQ(width, 2);
    EXPECT_EQ(height, 2);

    BRITE::Geometry2DDrawCommand draw = Draw(Rect(0, 0, 32, 32, {255, 255, 255, 255}));
    draw.Texture = texture;
    draw.Translation = {32.0f, 32.0f};
    const std::vector<BRITE::Color> pixels = Drawn({draw});
    EXPECT_TRUE(Within(At(pixels, 33, 33), 255, 0, 0, 1));
    EXPECT_TRUE(Within(At(pixels, 62, 33), 0, 255, 0, 1));
    EXPECT_TRUE(Within(At(pixels, 33, 62), 0, 0, 255, 1));
    EXPECT_TRUE(Within(At(pixels, 62, 62), 255, 255, 255, 1));
    EXPECT_TRUE(Within(At(pixels, 8, 8), 0, 0, 0, 0));
}

// What is not triangles is refused, and nothing kept for it: four indices (not a multiple of three), and an index past
// the last vertex. A good geometry is kept until it is unloaded. Pixels that disagree with the size make no texture.
// Mutation: the index check dropped -> the second refusal returns a handle, red.
TEST_F(Geometry2D, MalformedDataIsRefused) {
    const std::array<BRITE::Vertex2D, 3> vertices = {{{{0, 0}, {255, 255, 255, 255}, {0, 0}},
                                                      {{8, 0}, {255, 255, 255, 255}, {0, 0}},
                                                      {{0, 8}, {255, 255, 255, 255}, {0, 0}}}};
    const std::size_t before = m_backend.Geometries2DHeld();
    EXPECT_EQ(m_backend.LoadGeometry2D(vertices, std::array<std::uint32_t, 4>{0, 1, 2, 0}),
              BRITE::NullGeometry2DHandle);
    EXPECT_EQ(m_backend.LoadGeometry2D(vertices, std::array<std::uint32_t, 3>{0, 1, 3}), BRITE::NullGeometry2DHandle);
    EXPECT_EQ(m_backend.Geometries2DHeld(), before);
    const BRITE::Geometry2DHandle good = m_backend.LoadGeometry2D(vertices, std::array<std::uint32_t, 3>{0, 1, 2});
    EXPECT_NE(good, BRITE::NullGeometry2DHandle);
    EXPECT_EQ(m_backend.Geometries2DHeld(), before + 1);
    m_backend.UnloadGeometry2D(good);
    EXPECT_EQ(m_backend.Geometries2DHeld(), before);
    const std::array<BRITE::Color, 3> three{};
    EXPECT_EQ(m_backend.LoadTextureFromPixels(2, 2, three), BRITE::NullTextureHandle);
}
