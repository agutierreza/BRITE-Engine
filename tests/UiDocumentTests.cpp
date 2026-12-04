// The UI module (modules/ui/include/UI/UiContext.hpp): documents and stylesheets laid out HEADLESS -- no window, no
// GPU -- and their drawing gathered into a RenderPass, through a render backend that only keeps what it is given.
//
// THE FILES. Every document, stylesheet and font is read through PhysicsFS: tests/ui is mounted as "fixture", raylib's
// own example font folder as "fonts", and tests/ui's swatch packed into a zip at build time (ui_fixture.pak, as an
// application packs assets.pak) as "packed". Nothing is read by its path on disk.
//
// THE FONT is raylib's example face Anonymous Pro Bold (SIL Open Font License, carried in the file's own name table),
// MONOSPACED, so a string's width is worked out by hand from the file's tables, read with a hex dump:
//   head.unitsPerEm 2048; hhea ascender 1675, descender -373, lineGap 0; hmtx one advance for every glyph, 1118.
// A face of em size S is rasterised at round(S x (1675 + 373) / 2048) = S pixels high -- this face's ascent and descent
// span exactly one em -- so its scale is S / 2048, and each advance is 1118 x S / 2048, truncated to whole pixels.
//
// THE SCALE. Every size in the fixtures is in dp; the dp ratio is the height over the reference height, 720 unless set.
//
// Beside each case is the mutation that turns it red; each was run once.

#include "LogCapture.hpp"
#include "ScratchFolder.hpp"
#include "ScriptedFrames.hpp"

#include <Backends/IInputBackend.hpp>
#include <Core/InputEvents.hpp>
#include <Core/InputManager.hpp>
#include <UI/UiActions.hpp>
#include <UI/UiContext.hpp>
#include <entt/entt.hpp>
#include <gtest/gtest.h>
#include <physfs.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#ifndef BRITE_TEST_UI_DIR
#error "CMakeLists.txt defines BRITE_TEST_UI_DIR and BRITE_TEST_FONT_DIR for this file"
#endif

using BRITE::Test::LogCapture;
using BRITE::Test::ScratchFolder;
using BRITE::UI::Box;
using BRITE::UI::Context;
using BRITE::UI::DocumentHandle;
using BRITE::UI::Navigation;
using BRITE::UI::NullDocument;
using BRITE::UI::Value;

namespace {

/// Draws nothing; keeps every 2D geometry and texture it is given, so a case can read what the UI asked for.
class KeepingBackend : public scripted_frames::NullRenderBackend {
  public:
    struct Geometry {
        std::vector<BRITE::Vertex2D> vertices;
        std::vector<std::uint32_t> indices;
    };
    struct Size {
        int width = 0, height = 0;
    };
    std::map<BRITE::Geometry2DHandle, Geometry> geometries;
    std::map<BRITE::TextureHandle, Size> textures;

    BRITE::Geometry2DHandle LoadGeometry2D(std::span<const BRITE::Vertex2D> vertices,
                                           std::span<const std::uint32_t> indices) override {
        const BRITE::Geometry2DHandle handle = m_next++;
        geometries[handle] = {{vertices.begin(), vertices.end()}, {indices.begin(), indices.end()}};
        return handle;
    }
    void UnloadGeometry2D(BRITE::Geometry2DHandle geometry) override {
        geometries.erase(geometry);
    }
    BRITE::TextureHandle LoadTextureFromPixels(int width, int height, std::span<const BRITE::Color>) override {
        const BRITE::TextureHandle handle = m_next++;
        textures[handle] = {width, height};
        return handle;
    }
    void UnloadTexture(BRITE::TextureHandle texture) override {
        textures.erase(texture);
    }
    bool TextureSize(BRITE::TextureHandle texture, int& width, int& height) override {
        auto it = textures.find(texture);
        width = it != textures.end() ? it->second.width : 0;
        height = it != textures.end() ? it->second.height : 0;
        return it != textures.end();
    }

  private:
    std::uint64_t m_next = 1;
};

/// A context `width` x `height` over a KeepingBackend, with the fixtures and the font mounted and the font read.
class UiDocument : public ::testing::Test {
  protected:
    void Make(int width, int height, BRITE::UI::Settings settings = {}) {
        ui.reset();
        ui = std::make_unique<Context>(backend, width, height, settings);
        ASSERT_TRUE(ui->IsReady());
        ASSERT_TRUE(ui->Mount(BRITE_TEST_UI_DIR, "fixture"));
        ASSERT_TRUE(ui->Mount(BRITE_TEST_FONT_DIR, "fonts"));
        ASSERT_TRUE(ui->LoadFont("fonts/anonymous_pro_bold.ttf"));
    }
    DocumentHandle Shown(const std::string& path) {
        const DocumentHandle document = ui->Load(path);
        EXPECT_NE(document, NullDocument) << path;
        ui->Show(document);
        ui->Update();
        return document;
    }
    Box BoxOf(DocumentHandle document, const std::string& id) {
        const std::optional<Box> box = ui->ElementBox(document, id);
        EXPECT_TRUE(box.has_value()) << id;
        return box.value_or(Box{-1, -1, -1, -1});
    }
    void TearDown() override {
        ui.reset();
    }

    KeepingBackend backend;
    std::unique_ptr<Context> ui;
};

// Action ids of their own, so these bindings cannot collide with another suite's: bindings are static.
enum class MenuAction : uint32_t { Up = 9100, Down, Left, Right, Confirm, Back };

/// Reports each key pressed on exactly one poll, as a real backend reports an edge.
class PressingInputBackend : public BRITE::Backends::IInputBackend {
  public:
    std::set<BRITE::KeyCode> pressed, released;
    void PollEvents() override {}
    bool IsKeyDown(BRITE::KeyCode) override {
        return false;
    }
    bool IsKeyPressed(BRITE::KeyCode key) override {
        return pressed.count(key) > 0;
    }
    bool IsKeyReleased(BRITE::KeyCode key) override {
        return released.count(key) > 0;
    }
    bool IsMouseButtonDown(BRITE::MouseButtonCode) override {
        return false;
    }
    bool IsMouseButtonPressed(BRITE::MouseButtonCode) override {
        return false;
    }
    bool IsMouseButtonReleased(BRITE::MouseButtonCode) override {
        return false;
    }
    float GetMouseX() override {
        return 0.0f;
    }
    float GetMouseY() override {
        return 0.0f;
    }
    float GetMouseDeltaX() override {
        return 0.0f;
    }
    float GetMouseDeltaY() override {
        return 0.0f;
    }
    bool IsGamepadButtonDown(BRITE::GamepadButtonCode) override {
        return false;
    }
    bool IsGamepadButtonPressed(BRITE::GamepadButtonCode) override {
        return false;
    }
    bool IsGamepadButtonReleased(BRITE::GamepadButtonCode) override {
        return false;
    }
    float GetGamepadAxis(BRITE::GamepadAxisCode axis) override {
        return BRITE::GamepadAxisRestValue(axis);
    }
};

/// Points the InputManager at no backend when it goes: a case that points it at a backend on its own stack declares
/// one after that backend, so no later suite finds it pointing at a backend that is gone.
struct InputManagerReset {
    InputManagerReset() = default;
    InputManagerReset(const InputManagerReset&) = delete;
    InputManagerReset& operator=(const InputManagerReset&) = delete;
    ~InputManagerReset() {
        BRITE::InputManager::Initialize(nullptr);
    }
};

/// A 4 x 4 DDS file, worked out from the format: "DDS ", then a 124-byte header of 31 little-endian 32-bit words --
/// word 0 its size, 124; words 2 and 3 the height and width, 4 and 4; word 4 the data's size; word 18 (byte 72) the
/// pixel format's own size, 32; word 19 its flags, 0x41 (RGB with alpha) or 0x04 (a FourCC); word 20 the FourCC,
/// "DXT1" read as a little-endian word, 0x31545844; word 21 the bits per texel, 32 when uncompressed -- then the data.
/// Uncompressed, 4 x 4 texels of 4 bytes are 64 bytes; DXT1 packs all 16 texels into one 8-byte block.
std::string Dds(bool compressed) {
    std::array<std::uint32_t, 31> header{};
    header[0] = 124;
    header[2] = 4;
    header[3] = 4;
    header[4] = compressed ? 8 : 64;
    header[18] = 32;
    header[19] = compressed ? 0x04 : 0x41;
    header[20] = compressed ? 0x31545844 : 0;
    header[21] = compressed ? 0 : 32;
    std::string bytes = "DDS ";
    for (const std::uint32_t word : header)
        for (int shift = 0; shift < 32; shift += 8)
            bytes.push_back(static_cast<char>((word >> shift) & 0xff));
    bytes.append(compressed ? 8 : 64, static_cast<char>(0x7f));
    return bytes;
}

} // namespace

// THE LAYOUT, at dp 1 (1280 x 720) and dp 2 (2560 x 1440), and at 1080 lines with the reference height set to 1080.
// #panel (layout.rcss) is absolutely placed at (100, 60) dp; its content is 400 x 200, inside 10 of padding and a 2
// wide border either side, so its border box is 400 + 2 x 10 + 2 x 2 = 424 wide and 200 + 24 = 224 high. #word, its
// first child, starts where the panel's content does: (100 + 2 + 10, 60 + 2 + 10) = (112, 72), one 20dp line high.
// Every one of those times the dp ratio.
// Mutation: the dp ratio fixed at 1 (SetDensityIndependentPixelRatio(1)) -> every dp 2 box at its dp 1 size, red.
TEST_F(UiDocument, BoxesScaleWithTheDpRatio) {
    struct Run {
        int width, height;
        float referenceHeight, dp;
    };
    // dp = height / reference height: 720/720 = 1, 1440/720 = 2, and 1080/1080 = 1 with the reference height moved.
    for (const Run run :
         {Run{1280, 720, 720.0f, 1.0f}, Run{2560, 1440, 720.0f, 2.0f}, Run{1920, 1080, 1080.0f, 1.0f}}) {
        SCOPED_TRACE(run.height);
        BRITE::UI::Settings settings;
        settings.ReferenceHeight = run.referenceHeight;
        Make(run.width, run.height, settings);
        EXPECT_FLOAT_EQ(ui->DpRatio(), run.dp);
        const DocumentHandle document = Shown("fixture/layout.rml");
        const Box panel = BoxOf(document, "panel");
        EXPECT_FLOAT_EQ(panel.X, 100.0f * run.dp);
        EXPECT_FLOAT_EQ(panel.Y, 60.0f * run.dp);
        EXPECT_FLOAT_EQ(panel.Width, 424.0f * run.dp);
        EXPECT_FLOAT_EQ(panel.Height, 224.0f * run.dp);
        const Box word = BoxOf(document, "word");
        EXPECT_FLOAT_EQ(word.X, 112.0f * run.dp);
        EXPECT_FLOAT_EQ(word.Y, 72.0f * run.dp);
        EXPECT_FLOAT_EQ(word.Height, 20.0f * run.dp);
    }
}

// THE FONT ENGINE's measure of "BRITE UI" -- eight characters, the space one of them -- as #word's width, which is its
// text's and nothing else (an inline-block with no padding or border). At dp 1 the font is 16 px: each advance
// 1118 x 16 / 2048 = 8.73, truncated to 8; eight of them 64. At dp 2 it is 32 px: 1118 x 32 / 2048 = 17.47 -> 17, and
// 8 x 17 = 136 -- not 2 x 64, because each size truncates its own advance.
// Mutation: every advance one pixel wider (advanceX + 1) -> 72 and 144, red.
TEST_F(UiDocument, TheFontEngineMeasuresAKnownString) {
    Make(1280, 720);
    EXPECT_FLOAT_EQ(BoxOf(Shown("fixture/layout.rml"), "word").Width, 64.0f);
    Make(2560, 1440);
    EXPECT_FLOAT_EQ(BoxOf(Shown("fixture/layout.rml"), "word").Width, 136.0f);
}

// THE FILES. A document and its stylesheet read from the mounted folder, and the same pair from inside a zip mounted as
// a folder would be (an application's assets.pak): both lay out the swatch at its 10dp, 10dp. The same document named
// by its path on disk is NOT found -- only what is mounted is -- and the miss reaches BRITE's log twice: the module's
// own line, and RmlUi's "Unable to open file" through the system interface.
// Mutation: PhysicsFS bypassed (the module's file interface not installed, so RmlUi opens files itself, with fopen)
// -> "fixture/..." and "packed/..." are not found from the working folder, red.
TEST_F(UiDocument, DocumentsAreReadThroughPhysicsFsAlone) {
    Make(1280, 720);
    ASSERT_TRUE(ui->Mount(BRITE_TEST_UI_PAK, "packed"));
    for (const char* path : {"fixture/swatch.rml", "packed/swatch.rml"}) {
        SCOPED_TRACE(path);
        const Box swatch = BoxOf(Shown(path), "swatch");
        EXPECT_FLOAT_EQ(swatch.X, 10.0f);
        EXPECT_FLOAT_EQ(swatch.Width, 40.0f);
    }
    LogCapture log;
    EXPECT_EQ(ui->Load(std::string(BRITE_TEST_UI_DIR) + "/swatch.rml"), NullDocument);
    EXPECT_EQ(log.Count("UI: no file"), 1);
    EXPECT_GE(log.Count("UI: Unable to open file"), 1);
}

// MOUNTS the module did not make are not its to take down. The application starts PhysicsFS and mounts tests/ui
// itself, at "outside", before any Context; a Context then mounts tests/ui again -- PhysicsFS says yes and adds
// nothing -- and mounts the font folder, which is new. When that Context, the last, closes, the font folder it mounted
// goes, and tests/ui stays mounted at "outside" (PhysicsFS gives a mount point back with a '/' on the end), its swatch
// still found there. The Context asked for tests/ui at "fixture", where nothing appears, so the log says where it is,
// once; asked for it again at "outside" -- where it is -- it says nothing, nor at "//outside//", which PhysicsFS reads
// as "outside" (it drops leading '/' and squeezes doubled ones), and the new font folder says nothing.
// Mutation: every successful Mount recorded (the check for a mount already there skipped) -> tests/ui unmounted with
// the Context, red. Mutation: the warning dropped -> no line, red. Mutation: doubled '/' not squeezed -> a second
// line, for "outside//", red.
TEST_F(UiDocument, AMountFoundAlreadyThereOutlivesTheLastContext) {
    // Started here when no one else has, as an application (or its save store) would; stopped here only if so.
    const bool startedHere = PHYSFS_isInit() == 0;
    if (startedHere)
        ASSERT_NE(PHYSFS_init(nullptr), 0);
    struct Outside {
        bool startedHere;
        ~Outside() {
            if (PHYSFS_isInit() == 0)
                return;
            PHYSFS_unmount(BRITE_TEST_UI_DIR);
            if (startedHere)
                PHYSFS_deinit();
        }
    } outside{startedHere};
    ASSERT_NE(PHYSFS_mount(BRITE_TEST_UI_DIR, "outside", 1), 0);

    ui = std::make_unique<Context>(backend, 1280, 720);
    ASSERT_TRUE(ui->IsReady());
    {
        LogCapture log;
        ASSERT_TRUE(ui->Mount(BRITE_TEST_UI_DIR, "fixture"));
        ASSERT_TRUE(ui->Mount(BRITE_TEST_UI_DIR, "outside"));
        ASSERT_TRUE(ui->Mount(BRITE_TEST_UI_DIR, "//outside//"));
        ASSERT_TRUE(ui->Mount(BRITE_TEST_FONT_DIR, "fonts"));
        EXPECT_EQ(log.Count("is mounted already"), 1);
        EXPECT_EQ(log.Count("is mounted already, at 'outside/'; it stays there, and nothing appears at 'fixture/'"), 1);
    }
    ui.reset();

    ASSERT_NE(PHYSFS_isInit(), 0);
    const char* mountPoint = PHYSFS_getMountPoint(BRITE_TEST_UI_DIR);
    ASSERT_NE(mountPoint, nullptr);
    EXPECT_STREQ(mountPoint, "outside/");
    EXPECT_NE(PHYSFS_exists("outside/swatch.rml"), 0);
    EXPECT_EQ(PHYSFS_getMountPoint(BRITE_TEST_FONT_DIR), nullptr);
}

// IMAGES the UI cannot read are refused, never read past their end. Two 4 x 4 DDS images made here byte by byte
// (Dds, above), each the one <img> of a page. The uncompressed one raylib hands over as RGBA8, and the backend
// receives a 4 x 4 texture. The DXT1 one raylib cannot convert -- it converts only between uncompressed formats -- so
// it keeps its 8-byte block, which read as 4 x 4 RGBA8 texels would be 64 bytes: it makes no texture, and the UI's
// log says why, once.
// Mutation: the format left unchecked after the conversion -> the copy reads 56 bytes past the block (a sanitizer
// build stops there) and the compressed image becomes a second 4 x 4 texture, red.
TEST_F(UiDocument, ACompressedImageIsRefused) {
    ScratchFolder folder{"ui_images"};
    folder.Write("plain.dds", Dds(false));
    folder.Write("packed.dds", Dds(true));
    // A page needs its <head>: RmlUi learns where a document came from -- what its <img> paths are relative to -- as
    // the head closes.
    for (const char* name : {"plain", "packed"})
        folder.Write(std::string(name) + ".rml",
                     "<rml><head></head><body><img src=\"" + std::string(name) + ".dds\"/></body></rml>");
    Make(1280, 720);
    ASSERT_TRUE(ui->Mount(folder.path.string(), "images"));
    auto fourByFour = [&] {
        int count = 0;
        for (const auto& [texture, size] : backend.textures)
            count += size.width == 4 && size.height == 4 ? 1 : 0;
        return count;
    };
    auto drawn = [&](const std::string& path) {
        Shown(path);
        BRITE::RenderPass pass;
        ui->Render(pass);
    };

    drawn("images/plain.rml");
    EXPECT_EQ(fourByFour(), 1);
    LogCapture log;
    drawn("images/packed.rml");
    EXPECT_EQ(fourByFour(), 1);
    EXPECT_EQ(log.Count("UI: the image 'images/packed.dds' is compressed"), 1);
    ui.reset(); // before its folder goes
}

// NAVIGATION, fed from the client's own actions. cards.rml has two cards side by side, #left marked autofocus. Shown,
// the document takes the focus at #left. The action bound to Right, pressed, moves it to #right -- the nearest card to
// the right (nav: auto); Confirm clicks the focused card, whose data-event-click calls choose('right'); Back sends a
// "back" event that bubbles from #right to #row, whose data-event-back calls went_back(). Then the POINTER: moved to
// #left's centre and pressed and released, it clicks #left.
// Mutation: navigation not fed (FeedNavigation calls nothing) -> the focus stays on #left and nothing is chosen, red.
TEST_F(UiDocument, NavigationFromActionsMovesTheFocusAndConfirmClicksIt) {
    PressingInputBackend input;
    entt::dispatcher dispatcher;
    BRITE::InputManager::Initialize(&input);
    const InputManagerReset reset; // before `input` goes, even when an assertion ends the case early
    using BRITE::KeyCode;
    BRITE::InputManager::BindAction(MenuAction::Up, KeyCode::Up);
    BRITE::InputManager::BindAction(MenuAction::Down, KeyCode::Down);
    BRITE::InputManager::BindAction(MenuAction::Left, KeyCode::Left);
    BRITE::InputManager::BindAction(MenuAction::Right, KeyCode::Right);
    BRITE::InputManager::BindAction(MenuAction::Confirm, KeyCode::Enter);
    BRITE::InputManager::BindAction(MenuAction::Back, KeyCode::Escape);
    const BRITE::UI::NavigationActions<MenuAction> menu{MenuAction::Up,    MenuAction::Down,    MenuAction::Left,
                                                        MenuAction::Right, MenuAction::Confirm, MenuAction::Back};
    // One key pressed for one frame and one tick, then fed; released the next.
    auto press = [&](KeyCode key) {
        input.pressed = {key};
        BRITE::InputManager::PollVariable(dispatcher);
        BRITE::InputManager::FlushFixed(dispatcher);
        BRITE::UI::FeedNavigation(*ui, menu);
        input.pressed.clear();
        input.released = {key};
        BRITE::InputManager::PollVariable(dispatcher);
        BRITE::InputManager::FlushFixed(dispatcher);
        input.released.clear();
        ui->Update();
    };

    Make(1280, 720);
    std::vector<std::string> chosen;
    int wentBack = 0;
    ui->SetValue("cards", "label", "Go");
    ui->OnEvent("cards", "choose", [&](const std::vector<Value>& arguments) {
        chosen.push_back(arguments.size() == 1 ? std::get<std::string>(arguments[0]) : "?");
    });
    ui->OnEvent("cards", "went_back", [&](const std::vector<Value>&) { ++wentBack; });
    const DocumentHandle cards = Shown("fixture/cards.rml");
    EXPECT_TRUE(ui->IsShown(cards));
    EXPECT_EQ(ui->FocusedId(), "left");

    press(KeyCode::Right);
    EXPECT_EQ(ui->FocusedId(), "right");
    press(KeyCode::Enter);
    EXPECT_EQ(chosen, std::vector<std::string>{"right"});
    press(KeyCode::Escape);
    EXPECT_EQ(wentBack, 1);
    press(KeyCode::Left);
    EXPECT_EQ(ui->FocusedId(), "left");

    const Box left = BoxOf(cards, "left");
    ui->PointerMove(left.X + left.Width / 2, left.Y + left.Height / 2);
    ui->PointerDown();
    ui->PointerUp();
    EXPECT_EQ(chosen, (std::vector<std::string>{"right", "left"}));

    ui->Hide(cards);
    EXPECT_FALSE(ui->IsShown(cards));
}

// DATA. #label shows the data model's "label" and is as wide as it: at 16 px each character 8 wide (as above). "Go"
// is 2 x 8 = 16; set to "Ready" after the document loaded and laid out again, 5 x 8 = 40; set to the int 42, "42",
// 16 again.
// Mutation: a changed value not marked dirty (DirtyVariable skipped) -> still 16 after "Ready", red.
TEST_F(UiDocument, ValuesReachTheDocumentAndChangesRelayIt) {
    Make(1280, 720);
    ui->SetValue("cards", "label", "Go");
    const DocumentHandle cards = Shown("fixture/cards.rml");
    EXPECT_FLOAT_EQ(BoxOf(cards, "label").Width, 16.0f);
    ui->SetValue("cards", "label", "Ready");
    ui->Update();
    EXPECT_FLOAT_EQ(BoxOf(cards, "label").Width, 40.0f);
    ui->SetValue("cards", "label", 42);
    ui->Update();
    EXPECT_FLOAT_EQ(BoxOf(cards, "label").Width, 16.0f);
}

// THE DRAWING, recorded. swatch.rml is one 40 x 20 dp box at (10, 10) dp in #ff000080, and nothing else, so the pass
// holds exactly one Geometry2DCommand: untextured, unclipped, its geometry's corners -- moved by its translation -- at
// (10, 10) and (50, 30), every vertex's colour PREMULTIPLIED: alpha 0x80 = 128, red 255 x 128 / 255 = 128, so
// (128, 0, 0, 128). At dp 2 the corners are (20, 20) and (100, 60).
// Mutation: the translation not recorded (left at 0, 0) -> the corners where the geometry alone puts them, red.
TEST_F(UiDocument, ABoxIsOneUntexturedPremultipliedDraw) {
    for (const float dp : {1.0f, 2.0f}) {
        SCOPED_TRACE(dp);
        Make(static_cast<int>(1280 * dp), static_cast<int>(720 * dp));
        Shown("fixture/swatch.rml");
        BRITE::RenderPass pass;
        ui->Render(pass);
        ASSERT_EQ(pass.Geometry2DCommands.size(), 1u);
        const BRITE::Geometry2DDrawCommand& draw = pass.Geometry2DCommands[0];
        EXPECT_EQ(draw.Texture, BRITE::NullTextureHandle);
        EXPECT_FALSE(draw.Scissor.has_value());
        ASSERT_EQ(backend.geometries.count(draw.Geometry), 1u);
        const KeepingBackend::Geometry& geometry = backend.geometries.at(draw.Geometry);
        ASSERT_FALSE(geometry.indices.empty());
        EXPECT_EQ(geometry.indices.size() % 3, 0u);
        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        for (const BRITE::Vertex2D& v : geometry.vertices) {
            minX = std::min(minX, v.Position.x + draw.Translation.x);
            minY = std::min(minY, v.Position.y + draw.Translation.y);
            maxX = std::max(maxX, v.Position.x + draw.Translation.x);
            maxY = std::max(maxY, v.Position.y + draw.Translation.y);
            EXPECT_EQ(v.Colour.r, 128);
            EXPECT_EQ(v.Colour.g, 0);
            EXPECT_EQ(v.Colour.b, 0);
            EXPECT_EQ(v.Colour.a, 128);
        }
        EXPECT_FLOAT_EQ(minX, 10.0f * dp);
        EXPECT_FLOAT_EQ(minY, 10.0f * dp);
        EXPECT_FLOAT_EQ(maxX, 50.0f * dp);
        EXPECT_FLOAT_EQ(maxY, 30.0f * dp);
    }
}

// TEXT is drawn from the face's atlas: a texture made from pixels (LoadTextureFromPixels), and one quad -- four
// vertices, six indices -- per glyph that shows. "BRITE UI" shows seven (a space has no quad): 28 vertices and 42
// indices, in one draw that names the atlas. Mutation: the atlas never handed over (GenerateTexture returns 0) -> no
// textured draw, red.
TEST_F(UiDocument, TextIsQuadsOnTheFontAtlas) {
    Make(1280, 720);
    Shown("fixture/layout.rml");
    BRITE::RenderPass pass;
    ui->Render(pass);
    int textured = 0;
    for (const BRITE::Geometry2DDrawCommand& draw : pass.Geometry2DCommands) {
        if (draw.Texture == BRITE::NullTextureHandle)
            continue;
        ++textured;
        ASSERT_EQ(backend.textures.count(draw.Texture), 1u);
        EXPECT_GT(backend.textures.at(draw.Texture).width, 0);
        const KeepingBackend::Geometry& geometry = backend.geometries.at(draw.Geometry);
        EXPECT_EQ(geometry.vertices.size(), 28u);
        EXPECT_EQ(geometry.indices.size(), 42u);
    }
    EXPECT_EQ(textured, 1);
}

// A WRAPPED PARAGRAPH draws every one of its lines. paragraph.rml's #paragraph is 100dp wide at (40, 40) dp, in the
// 16 px font of layout.rcss (each advance 8 px, as above) -- 12.5 advances a line -- holding "first line second line
// third line": "first line" is 10 advances, 80 px, and " second" would make it 17, 136 > 100, so it breaks there;
// "second line" is 11, 88 px, and " third" would make 17; "third line" is 10. Three lines, whose glyphs that show
// (a space has no quad) are 9, 10 and 9: 28 quads, 112 vertices and 168 indices, in one draw on the atlas.
// layout.rcss's line-height is 20dp, and the face's ascent and descent span one em, 16 px, inside it, so each line box
// is 20 px high and the paragraph 3 x 20 = 60. A line's baseline is 2 px of half-leading and the 13.09 px ascent
// (1675 x 16 / 2048) below its top, and no glyph reaches above the ascent or below the 2.91 px descent, so every quad
// of line i (0, 1, 2) lies between y = 40 + 20i and 40 + 20i + 20: its top row says which line it is on.
// Mutation: the mesh list cleared before each line -> only the last line's 9 quads, red.
TEST_F(UiDocument, AWrappedParagraphDrawsEveryLine) {
    Make(1280, 720);
    const DocumentHandle document = Shown("fixture/paragraph.rml");
    const Box paragraph = BoxOf(document, "paragraph");
    EXPECT_FLOAT_EQ(paragraph.X, 40.0f);
    EXPECT_FLOAT_EQ(paragraph.Y, 40.0f);
    EXPECT_FLOAT_EQ(paragraph.Width, 100.0f);
    EXPECT_FLOAT_EQ(paragraph.Height, 60.0f);

    BRITE::RenderPass pass;
    ui->Render(pass);
    int textured = 0;
    std::map<int, int> quadsOnLine;
    for (const BRITE::Geometry2DDrawCommand& draw : pass.Geometry2DCommands) {
        if (draw.Texture == BRITE::NullTextureHandle)
            continue;
        ++textured;
        ASSERT_EQ(backend.geometries.count(draw.Geometry), 1u);
        const KeepingBackend::Geometry& geometry = backend.geometries.at(draw.Geometry);
        EXPECT_EQ(geometry.vertices.size(), 112u);
        EXPECT_EQ(geometry.indices.size(), 168u);
        // Four vertices a quad, its top-left first.
        for (std::size_t v = 0; v + 3 < geometry.vertices.size(); v += 4) {
            const float top = geometry.vertices[v].Position.y + draw.Translation.y;
            ++quadsOnLine[static_cast<int>(std::floor((top - 40.0f) / 20.0f))];
        }
    }
    EXPECT_EQ(textured, 1);
    EXPECT_EQ(quadsOnLine, (std::map<int, int>{{0, 9}, {1, 10}, {2, 9}}));
}

// CLIPPING. #clip (layout.rcss) is a 50 x 30 dp window at (20, 300) dp with overflow: hidden over a 200 x 100 dp red
// box: the red box's draw carries a scissor of the window's own rectangle, (20, 300, 50, 30) times the dp ratio, and
// the draws outside it carry none: the panel -- whose fill and border RmlUi makes as one mesh -- and its text.
// Mutation: the scissor ignored (RenderGeometry never stamps it) -> no draw clipped, red.
TEST_F(UiDocument, OverflowHiddenClipsItsContentsByScissor) {
    for (const float dp : {1.0f, 2.0f}) {
        SCOPED_TRACE(dp);
        Make(static_cast<int>(1280 * dp), static_cast<int>(720 * dp));
        Shown("fixture/layout.rml");
        BRITE::RenderPass pass;
        ui->Render(pass);
        int clipped = 0, unclipped = 0;
        for (const BRITE::Geometry2DDrawCommand& draw : pass.Geometry2DCommands) {
            if (!draw.Scissor) {
                ++unclipped;
                continue;
            }
            ++clipped;
            EXPECT_FLOAT_EQ(draw.Scissor->x, 20.0f * dp);
            EXPECT_FLOAT_EQ(draw.Scissor->y, 300.0f * dp);
            EXPECT_FLOAT_EQ(draw.Scissor->width, 50.0f * dp);
            EXPECT_FLOAT_EQ(draw.Scissor->height, 30.0f * dp);
        }
        EXPECT_EQ(clipped, 1);
        EXPECT_EQ(unclipped, 2); // the panel (its fill and border together), and its text
    }
}

// GIVING BACK. RmlUi can release a geometry in the very frame that drew it, so what it releases goes back to the
// backend only at the next Render -- by which time the pass that may name it was submitted -- and everything goes back
// with the context. Changing #label's text from "Go" to "Ready" replaces its text geometry: every draw of each pass
// names a geometry the backend still holds when that pass is gathered; one Render later the replaced one is gone; with
// the context, every geometry and texture is. Mutation: what RmlUi releases kept until the context goes (ReleasePending
// skipped in Render) -> the replaced geometry still held a Render later, red.
TEST_F(UiDocument, ReleasedGeometryGoesBackAtTheNextRender) {
    Make(1280, 720);
    ui->SetValue("cards", "label", "Go");
    Shown("fixture/cards.rml");
    auto handles = [](const BRITE::RenderPass& pass) {
        std::set<BRITE::Geometry2DHandle> named;
        for (const BRITE::Geometry2DDrawCommand& draw : pass.Geometry2DCommands)
            named.insert(draw.Geometry);
        return named;
    };
    auto held = [&](const std::set<BRITE::Geometry2DHandle>& named) {
        int count = 0;
        for (const BRITE::Geometry2DHandle geometry : named)
            count += static_cast<int>(backend.geometries.count(geometry));
        return count;
    };
    BRITE::RenderPass first;
    ui->Render(first);
    const std::set<BRITE::Geometry2DHandle> before = handles(first);
    EXPECT_EQ(held(before), static_cast<int>(before.size()));

    ui->SetValue("cards", "label", "Ready");
    ui->Update();
    BRITE::RenderPass second;
    ui->Render(second);
    const std::set<BRITE::Geometry2DHandle> after = handles(second);
    EXPECT_EQ(held(after), static_cast<int>(after.size()));
    std::set<BRITE::Geometry2DHandle> replaced;
    for (const BRITE::Geometry2DHandle geometry : before)
        if (after.count(geometry) == 0)
            replaced.insert(geometry);
    EXPECT_EQ(replaced.size(), 1u); // the old label's text

    ui->Update();
    BRITE::RenderPass third;
    ui->Render(third);
    EXPECT_EQ(held(replaced), 0);

    ui.reset();
    EXPECT_TRUE(backend.geometries.empty());
    EXPECT_TRUE(backend.textures.empty());
}
