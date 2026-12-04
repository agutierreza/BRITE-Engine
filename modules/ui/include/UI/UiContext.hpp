#pragma once
// THE UI MODULE (BRITE_BUILD_UI): documents and stylesheets -- RmlUi's RML and RCSS, HTML and CSS in spirit -- laid out
// with no window and no GPU, and drawn through the RenderPass like everything else (RenderPass::Geometry2DCommands).
//
// A scene owns a UI::Context, the size of what it draws into, and, every frame:
//
//     ui.Mount("assets", "assets");                       // once: where documents, stylesheets and fonts are read from
//     ui.LoadFont("assets/fonts/face.ttf");               // once per TrueType file a stylesheet names
//     ui.SetValue("menu", "title", "Choose");             // a data model's values, before a document that reads them
//     ui.OnEvent("menu", "choose", [](auto& args) {...}); // what a document's data-event-* calls
//     auto menu = ui.Load("assets/ui/menu.rml");          // its <link>ed .rcss comes with it
//     ui.Show(menu);                                      // shown, and it takes the focus
//
//     OnLogicStep:   UI::FeedNavigation(ui, actions);     // UiActions.hpp: the client's own bound actions
//     OnRender:      ui.SetSize(w, h); ui.Update(); ui.Render(pass);
//
// THE SCALE. A stylesheet sizes in `dp`, density-independent pixels: the dp ratio is the height drawn into over
// Settings::ReferenceHeight, 720 unless a client sets another -- so 100dp is 100 pixels at 720 lines and 150 at 1080.
// `px` stays a pixel.
//
// FILES. Everything the module reads -- documents, stylesheets, templates, fonts, images -- is read through PhysicsFS,
// so a packed archive (assets.pak) answers exactly as a loose folder does. If PhysicsFS is not started when the first
// Context is made, the module starts it and stops it when the last Context goes; started by someone else (a
// Persistence::SaveStore), it is used as it is -- make that SaveStore first. A path is PhysicsFS's: relative to what is
// mounted, with '/' between its parts.
//
// INPUT. The module never reads a key. A client feeds it navigation -- up, down, left, right, confirm, back -- from its
// own bound actions (UiActions.hpp does that through InputManager), and the pointer: its position and its button.
// Navigation is RmlUi's: the focused element moves by the RCSS `nav` properties, and Confirm clicks the focused element
// when its `tab-index` is `auto`. Back sends a `back` event from the focused element up through its parents, which a
// document hears with data-event-back.
//
// THE FONTS (FontEngine in the module's source): raylib's own rasteriser and atlas, no FreeType. A face holds printable
// ASCII and LATIN-1 and a few punctuation marks; any other character draws as '?'. NO KERNING, no shaping (left to
// right only), no font effects, whole-pixel advances.
//
// WHAT IS DELIBERATELY LEFT OUT -- each is a later addition, not a change to what is here:
//   * RmlUi itself: no RmlUi type crosses this header, so a client cannot reach an element, the DOM or RmlUi's own
//     data-model API. A data model holds named values of four kinds (Value) and event callbacks; no arrays or structs
//     (no data-for over a list from C++), no values written back by the document (no data-value two-way binding).
//   * Text entry: no characters are fed (no input fields typed into), no clipboard, no IME.
//   * The pointer's wheel and its other buttons; touch.
//   * Hot reload of a changed document or stylesheet; documents made from strings (always a file).
//   * Drawing beyond the module's render interface: no transforms, clip masks, box-shadow, filters or gradients (they
//     draw nothing of themselves), and an overflow clipped to a rounded box is clipped to its rectangle.
//   * More than one Context sharing a document, and RmlUi used beside the module: the module owns RmlUi's lifetime
//     (Rml::Initialise with the first Context, Rml::Shutdown with the last).

#include <Backends/IRenderBackend.hpp>
#include <Backends/RenderPass.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace BRITE::UI {

/// What a client feeds the focused document, from its own actions.
enum class Navigation { Up, Down, Left, Right, Confirm, Back };

/// A data model's value, as a document reads it ({{name}}, data-if, data-class-*...), and an event's argument.
using Value = std::variant<bool, int, double, std::string>;

/// A loaded document; NullDocument when a load failed.
using DocumentHandle = std::uint32_t;
inline constexpr DocumentHandle NullDocument = 0;

/// An element's border box in the pixels of what the Context draws into, top-left origin.
struct Box {
    float X = 0.0f;
    float Y = 0.0f;
    float Width = 0.0f;
    float Height = 0.0f;
};

struct Settings {
    /// The height at which 1dp is 1 pixel: the dp ratio is the drawn height over this.
    float ReferenceHeight = 720.0f;
};

class Context {
  public:
    /// A context `width` x `height` pixels, drawing through `backend`, which must outlive it.
    Context(BRITE::Backends::IRenderBackend& backend, int width, int height, Settings settings = {});
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    /// Whether RmlUi started and the context exists; when not, every call below does nothing (and says why, once, in
    /// the log).
    bool IsReady() const;

    // --- Files -----------------------------------------------------------------------------------------------------

    /// Mounts a folder or an archive (a .zip such as assets.pak) at `mountPoint` ("" is the root), read-only, after
    /// whatever is mounted already. False, logged, if PhysicsFS refused it. Unmounted when the last Context goes.
    /// A path mounted already, by anyone else, is neither moved nor unmounted (true; a warning if `mountPoint` differs
    /// from where it is); a path the UI mounted first is still taken down by the last Context.
    bool Mount(const std::string& folderOrArchive, const std::string& mountPoint = "");
    /// Reads a TrueType file; its family, weight and style come from its own tables, and a stylesheet names it by
    /// that family (font-family, font-weight, font-style). False, logged, if it could not be read.
    bool LoadFont(const std::string& path);

    // --- Size and scale --------------------------------------------------------------------------------------------

    /// The size drawn into, in pixels; the dp ratio follows (height / ReferenceHeight). Cheap when nothing changed:
    /// call it every frame with the target's size.
    void SetSize(int width, int height);
    float DpRatio() const;

    // --- Data models -----------------------------------------------------------------------------------------------

    /// Sets `name` in the data model `model`, making either on first use. Give every value a document reads BEFORE
    /// loading it: a name the document reads that is not yet there is an error in the log, and shows nothing.
    void SetValue(const std::string& model, const std::string& name, Value value);
    void SetValue(const std::string& model, const std::string& name, const char* text);
    /// What a document's data-event-*="name(arguments)" calls in `model`; set it before loading the document.
    void OnEvent(const std::string& model, const std::string& name,
                 std::function<void(const std::vector<Value>& arguments)> callback);

    // --- Documents -------------------------------------------------------------------------------------------------

    /// Loads a document (.rml) and the stylesheets it links; hidden until shown. NullDocument, logged, if it failed.
    DocumentHandle Load(const std::string& path);
    /// Shows it and gives it the focus: its element with the `autofocus` attribute, or else the document itself.
    void Show(DocumentHandle document);
    void Hide(DocumentHandle document);
    /// Unloads it; the handle names nothing afterwards.
    void Close(DocumentHandle document);
    bool IsShown(DocumentHandle document) const;

    // --- Input -----------------------------------------------------------------------------------------------------

    void Navigate(Navigation navigation);
    /// The pointer, in the pixels drawn into.
    void PointerMove(float x, float y);
    void PointerDown();
    void PointerUp();

    // --- The frame -------------------------------------------------------------------------------------------------

    /// Lays out what changed, and runs time-driven style (transitions, animations). Once a frame, before Render.
    void Update();
    /// Gathers the shown documents' drawing into `pass` (its Geometry2DCommands). Once a frame, and the pass submitted
    /// before the next Render: what RmlUi released is given back to the backend only then.
    void Render(BRITE::RenderPass& pass);

    // --- Reading back ----------------------------------------------------------------------------------------------

    /// The border box of the element with `id` in `document`, as last laid out (Update); nothing when there is none.
    std::optional<Box> ElementBox(DocumentHandle document, const std::string& id) const;
    /// The id of the focused element; empty when nothing with an id has the focus.
    std::string FocusedId() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace BRITE::UI
