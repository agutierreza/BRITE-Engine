#pragma once
// The UI module's font engine: raylib's glyph rasteriser (stb_truetype, inside raylib's text module) and raylib's font
// atlas (GenImageFontAtlas) behind RmlUi's FontEngineInterface, so no FreeType is built or linked. Both run on the CPU:
// a document is laid out, and its text measured, with no window and no GPU. A face's atlas reaches the GPU only when
// RmlUi first draws with it, through the render interface (GenerateTexture -> IRenderBackend::LoadTextureFromPixels).
//
// What it does, and its limits -- deliberate, and the same as raylib's own text drawing:
//   * TrueType files only, read through RmlUi's file interface (the module's: PhysFS). The family, weight and style
//     come from the file's own tables (name 16 or 1, OS/2 usWeightClass and fsSelection) unless the loader names them;
//   * a face is rasterised ONCE per (file, size), with every glyph of printable ASCII, LATIN-1 (U+00A0..U+00FF) and a
//     few punctuation marks (dashes, curly quotes, bullet, ellipsis, euro, minus) up front, into one atlas. Any other
//     character draws as the face's '?'. The atlas never grows (its version is 1 forever);
//   * sizes as CSS does: RmlUi asks for an em size in pixels, raylib sizes a face by its whole height (ascent -
//     descent), so the face is rasterised at round(em * (ascent - descent) / unitsPerEm) pixels and every metric is
//     reported at that scale;
//   * advances are whole pixels (raylib truncates them) and glyphs sit on whole pixels;
//   * NO KERNING, no shaping (no ligatures; left to right only), no fallback faces, and no font effects (shadow,
//     outline, glow, blur: refused with a warning, the text drawn without them).

#include <RmlUi/Core/CallbackTexture.h>
#include <RmlUi/Core/FontEngineInterface.h>
#include <RmlUi/Core/FontMetrics.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace BRITE::UI::Detail {

class FontEngine final : public Rml::FontEngineInterface {
  public:
    FontEngine();
    ~FontEngine() override;

    /// Rml::Shutdown calls it before RmlUi's render managers go: the faces' atlas textures are given back here.
    void Shutdown() override;

    bool LoadFontFace(const Rml::String& file_name, int face_index, bool fallback_face,
                      Rml::Style::FontWeight weight) override;
    bool LoadFontFace(const Rml::String& file_name, int face_index, const Rml::String& family,
                      Rml::Style::FontStyle style, Rml::Style::FontWeight weight, bool fallback_face) override;
    bool LoadFontFace(Rml::Span<const Rml::byte> data, int face_index, const Rml::String& family,
                      Rml::Style::FontStyle style, Rml::Style::FontWeight weight, bool fallback_face) override;
    Rml::FontFaceHandle GetFontFaceHandle(const Rml::String& family, Rml::Style::FontStyle style,
                                          Rml::Style::FontWeight weight, int size) override;
    Rml::FontEffectsHandle PrepareFontEffects(Rml::FontFaceHandle handle,
                                              const Rml::FontEffectList& font_effects) override;
    const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle handle) override;
    int GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext& context,
                       Rml::Character prior_character) override;
    int GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle,
                       Rml::FontEffectsHandle font_effects_handle, Rml::StringView string, Rml::Vector2f position,
                       Rml::ColourbPremultiplied colour, float opacity, const Rml::TextShapingContext& context,
                       Rml::TexturedMeshList& mesh_list) override;
    int GetVersion(Rml::FontFaceHandle handle) override;
    void ReleaseFontResources() override;

    /// The numbers a TrueType file's own tables hold that the engine needs.
    struct FileMetrics {
        std::string family;
        int unitsPerEm = 0, ascender = 0, descender = 0, lineGap = 0;
        int weight = 400;
        bool italic = false;
        int xHeight = 0, underlinePosition = 0, underlineThickness = 0;
    };
    static bool ReadFileMetrics(const std::vector<unsigned char>& data, FileMetrics& out);

  private:
    struct File {
        std::vector<unsigned char> data;
        FileMetrics metrics;
        Rml::Style::FontStyle style = Rml::Style::FontStyle::Normal;
        Rml::Style::FontWeight weight = Rml::Style::FontWeight::Normal;
    };
    struct Glyph {
        int x0 = 0, y0 = 0, width = 0, height = 0; // the bitmap's box, relative to the pen on the baseline
        int advance = 0;
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // its place in the atlas
    };
    struct Face {
        const File* file = nullptr;
        int size = 0;         // the em size RmlUi asked for
        int rasterHeight = 0; // raylib's font size: ascent - descent, in pixels
        Rml::FontMetrics metrics{};
        std::unordered_map<Rml::Character, Glyph> glyphs;
        const Glyph* missing = nullptr;
        Rml::CallbackTextureSource texture;
        std::vector<Rml::byte> atlas; // premultiplied RGBA8, kept for the callback (RmlUi may ask again)
        int atlasWidth = 0, atlasHeight = 0;
    };

    bool AddFile(std::vector<unsigned char> data, const Rml::String* family, Rml::Style::FontStyle style,
                 Rml::Style::FontWeight weight);
    static bool ReadWholeFile(const Rml::String& file_name, std::vector<unsigned char>& data);
    Face* Rasterise(const File& file, int size);
    static const Glyph* Find(const Face& face, Rml::Character c);

    std::vector<std::unique_ptr<File>> m_files;
    std::vector<std::unique_ptr<Face>> m_faces;
};

} // namespace BRITE::UI::Detail
