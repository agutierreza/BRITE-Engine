#include "FontEngine.hpp"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/Mesh.h>
#include <RmlUi/Core/RenderManager.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/Texture.h>
#include <raylib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>

namespace BRITE::UI::Detail {

namespace {

// The characters a face is rasterised with, up front: printable ASCII, Latin-1, and the punctuation a UI's words reach
// for (en and em dash, curly quotes, bullet, ellipsis, euro, minus).
std::vector<int> Codepoints() {
    std::vector<int> cps;
    for (int c = 32; c <= 126; ++c)
        cps.push_back(c);
    for (int c = 160; c <= 255; ++c)
        cps.push_back(c);
    for (int c : {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC, 0x2212})
        cps.push_back(c);
    return cps;
}

// Big-endian readers over a font file; 0 past its end, so a short table reads as zeros, never out of bounds.
struct Reader {
    const std::vector<unsigned char>& d;
    std::uint32_t U32(std::size_t at) const {
        return at + 4 <= d.size() ? (std::uint32_t(d[at]) << 24) | (std::uint32_t(d[at + 1]) << 16) |
                                        (std::uint32_t(d[at + 2]) << 8) | std::uint32_t(d[at + 3])
                                  : 0;
    }
    std::uint16_t U16(std::size_t at) const {
        return at + 2 <= d.size() ? static_cast<std::uint16_t>((d[at] << 8) | d[at + 1]) : 0;
    }
    std::int16_t S16(std::size_t at) const {
        return static_cast<std::int16_t>(U16(at));
    }
};

} // namespace

FontEngine::FontEngine() = default;
FontEngine::~FontEngine() = default;

// The few numbers RmlUi needs, from the TrueType tables at the OpenType specification's offsets: head.unitsPerEm (18);
// hhea's ascender, descender and lineGap (4, 6, 8) -- what stb_truetype scales by, so raylib's bitmaps and these
// agree; OS/2's usWeightClass (4), fsSelection (62, bit 0 italic) and sxHeight (86, from version 2); post's underline
// position and thickness (8, 10); and the family from name 16 (the typographic family) or else 1, in UTF-16BE
// (platform 3) or single bytes (platform 1). stb_truetype is compiled static inside raylib, so its own readers are out
// of reach; these are the few lines it would take.
bool FontEngine::ReadFileMetrics(const std::vector<unsigned char>& data, FileMetrics& out) {
    const Reader r{data};
    const int tables = r.U16(4);
    std::size_t head = 0, hhea = 0, os2 = 0, post = 0, name = 0;
    for (int i = 0; i < tables; ++i) {
        const std::size_t rec = 12 + 16 * static_cast<std::size_t>(i);
        const std::uint32_t tag = r.U32(rec), offset = r.U32(rec + 8);
        if (tag == 0x68656164) // 'head'
            head = offset;
        else if (tag == 0x68686561) // 'hhea'
            hhea = offset;
        else if (tag == 0x4F532F32) // 'OS/2'
            os2 = offset;
        else if (tag == 0x706F7374) // 'post'
            post = offset;
        else if (tag == 0x6E616D65) // 'name'
            name = offset;
    }
    if (head == 0 || hhea == 0)
        return false;
    out.unitsPerEm = r.U16(head + 18);
    out.ascender = r.S16(hhea + 4);
    out.descender = r.S16(hhea + 6);
    out.lineGap = r.S16(hhea + 8);
    if (os2 != 0) {
        out.weight = r.U16(os2 + 4);
        out.italic = (r.U16(os2 + 62) & 1) != 0;
        if (r.U16(os2) >= 2)
            out.xHeight = r.S16(os2 + 86);
    }
    if (post != 0) {
        out.underlinePosition = r.S16(post + 8);
        out.underlineThickness = r.S16(post + 10);
    }
    if (name != 0) {
        const int count = r.U16(name + 2);
        const std::size_t strings = name + r.U16(name + 4);
        std::string best;
        int bestRank = 0;
        for (int i = 0; i < count; ++i) {
            const std::size_t rec = name + 6 + 12 * static_cast<std::size_t>(i);
            const int platform = r.U16(rec), id = r.U16(rec + 6), length = r.U16(rec + 8);
            const std::size_t at = strings + r.U16(rec + 10);
            if ((id != 16 && id != 1) || (platform != 3 && platform != 1) || at + length > data.size())
                continue;
            const int rank = (id == 16 ? 2 : 0) + (platform == 3 ? 1 : 0) + 1;
            if (rank <= bestRank)
                continue;
            std::string s;
            if (platform == 3) {
                for (int k = 0; k + 1 < length; k += 2) {
                    const int c = r.U16(at + static_cast<std::size_t>(k));
                    s += c < 128 ? static_cast<char>(c) : '?';
                }
            } else {
                s.assign(reinterpret_cast<const char*>(&data[at]), static_cast<std::size_t>(length));
            }
            best = s;
            bestRank = rank;
        }
        out.family = best;
    }
    return out.unitsPerEm > 0 && out.ascender > out.descender;
}

bool FontEngine::AddFile(std::vector<unsigned char> data, const Rml::String* family, Rml::Style::FontStyle style,
                         Rml::Style::FontWeight weight) {
    auto file = std::make_unique<File>();
    if (!ReadFileMetrics(data, file->metrics)) {
        Rml::Log::Message(Rml::Log::LT_ERROR, "UI font engine: not a TrueType font it can read");
        return false;
    }
    if (family != nullptr)
        file->metrics.family = *family;
    file->style = family != nullptr
                      ? style
                      : (file->metrics.italic ? Rml::Style::FontStyle::Italic : Rml::Style::FontStyle::Normal);
    file->weight =
        weight != Rml::Style::FontWeight::Auto ? weight : static_cast<Rml::Style::FontWeight>(file->metrics.weight);
    file->data = std::move(data);
    m_files.push_back(std::move(file));
    return true;
}

bool FontEngine::ReadWholeFile(const Rml::String& file_name, std::vector<unsigned char>& data) {
    Rml::FileInterface* files = Rml::GetFileInterface();
    const Rml::FileHandle handle = files->Open(file_name);
    if (!handle) {
        Rml::Log::Message(Rml::Log::LT_ERROR, "UI font engine: no font file '%s'", file_name.c_str());
        return false;
    }
    data.resize(files->Length(handle));
    const std::size_t read = files->Read(data.data(), data.size(), handle);
    files->Close(handle);
    return read == data.size();
}

bool FontEngine::LoadFontFace(const Rml::String& file_name, int, bool, Rml::Style::FontWeight weight) {
    std::vector<unsigned char> data;
    return ReadWholeFile(file_name, data) && AddFile(std::move(data), nullptr, Rml::Style::FontStyle::Normal, weight);
}

bool FontEngine::LoadFontFace(const Rml::String& file_name, int, const Rml::String& family, Rml::Style::FontStyle style,
                              Rml::Style::FontWeight weight, bool) {
    std::vector<unsigned char> data;
    return ReadWholeFile(file_name, data) && AddFile(std::move(data), &family, style, weight);
}

bool FontEngine::LoadFontFace(Rml::Span<const Rml::byte> data, int, const Rml::String& family,
                              Rml::Style::FontStyle style, Rml::Style::FontWeight weight, bool) {
    return AddFile(std::vector<unsigned char>(data.begin(), data.end()), &family, style, weight);
}

Rml::FontFaceHandle FontEngine::GetFontFaceHandle(const Rml::String& family, Rml::Style::FontStyle style,
                                                  Rml::Style::FontWeight weight, int size) {
    if (size <= 0)
        return 0;
    const Rml::String want = Rml::StringUtilities::ToLower(family);
    const int wantWeight = weight == Rml::Style::FontWeight::Auto ? 400 : static_cast<int>(weight);
    const File* best = nullptr;
    int bestScore = 1 << 30;
    for (const auto& f : m_files) {
        if (Rml::StringUtilities::ToLower(f->metrics.family) != want)
            continue;
        // The nearest weight, the asked-for style first.
        const int score = std::abs(static_cast<int>(f->weight) - wantWeight) + (f->style == style ? 0 : 10000);
        if (score < bestScore) {
            bestScore = score;
            best = f.get();
        }
    }
    if (best == nullptr)
        return 0;
    for (const auto& face : m_faces)
        if (face->file == best && face->size == size)
            return reinterpret_cast<Rml::FontFaceHandle>(face.get());
    return reinterpret_cast<Rml::FontFaceHandle>(Rasterise(*best, size));
}

FontEngine::Face* FontEngine::Rasterise(const File& file, int size) {
    const FileMetrics& m = file.metrics;
    // CSS sizes the em; raylib (stb_truetype's ScaleForPixelHeight) the whole height, ascent - descent.
    const int rasterHeight = std::max(
        1, static_cast<int>(std::lround(static_cast<double>(size) * (m.ascender - m.descender) / m.unitsPerEm)));
    const float scale = static_cast<float>(rasterHeight) / static_cast<float>(m.ascender - m.descender);
    const int ascentPx = static_cast<int>(static_cast<float>(m.ascender) * scale); // raylib's own truncation

    const std::vector<int> cps = Codepoints();
    int count = 0;
    GlyphInfo* glyphs = ::LoadFontData(file.data.data(), static_cast<int>(file.data.size()), rasterHeight, cps.data(),
                                       static_cast<int>(cps.size()), FONT_DEFAULT, &count);
    if (glyphs == nullptr || count == 0) {
        Rml::Log::Message(Rml::Log::LT_ERROR, "UI font engine: raylib read no glyphs of '%s'", m.family.c_str());
        return nullptr;
    }
    ::Rectangle* recs = nullptr;
    const int padding = 2; // bilinear sampling never reaches a neighbour
    ::Image atlas = ::GenImageFontAtlas(glyphs, &recs, count, rasterHeight, padding, 1 /* skyline packing */);
    if (atlas.data == nullptr || recs == nullptr || atlas.format != PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA) {
        ::UnloadFontData(glyphs, count);
        ::MemFree(recs);
        ::UnloadImage(atlas);
        Rml::Log::Message(Rml::Log::LT_ERROR, "UI font engine: raylib made no atlas of '%s'", m.family.c_str());
        return nullptr;
    }

    auto face = std::make_unique<Face>();
    face->file = &file;
    face->size = size;
    face->rasterHeight = rasterHeight;
    face->atlasWidth = atlas.width;
    face->atlasHeight = atlas.height;
    // Grey and alpha (255, coverage) -> premultiplied white RGBA8: (a, a, a, a).
    const std::size_t texels = static_cast<std::size_t>(atlas.width) * static_cast<std::size_t>(atlas.height);
    face->atlas.resize(texels * 4);
    const auto* ga = static_cast<const unsigned char*>(atlas.data);
    for (std::size_t i = 0; i < texels; ++i) {
        const Rml::byte a = ga[2 * i + 1];
        face->atlas[4 * i + 0] = a;
        face->atlas[4 * i + 1] = a;
        face->atlas[4 * i + 2] = a;
        face->atlas[4 * i + 3] = a;
    }
    const float aw = static_cast<float>(atlas.width), ah = static_cast<float>(atlas.height);
    for (int i = 0; i < count; ++i) {
        Glyph g;
        g.x0 = glyphs[i].offsetX;
        g.y0 = glyphs[i].offsetY - ascentPx; // raylib adds the ascent; RmlUi's pen is on the baseline
        g.advance = glyphs[i].advanceX;
        if (glyphs[i].value != 32) {
            g.width = static_cast<int>(recs[i].width);
            g.height = static_cast<int>(recs[i].height);
            g.u0 = recs[i].x / aw;
            g.v0 = recs[i].y / ah;
            g.u1 = (recs[i].x + recs[i].width) / aw;
            g.v1 = (recs[i].y + recs[i].height) / ah;
        }
        face->glyphs[static_cast<Rml::Character>(glyphs[i].value)] = g;
    }
    ::UnloadFontData(glyphs, count);
    ::MemFree(recs);
    ::UnloadImage(atlas);
    auto q = face->glyphs.find(static_cast<Rml::Character>('?'));
    face->missing = q != face->glyphs.end() ? &q->second : nullptr;

    Rml::FontMetrics& fm = face->metrics;
    fm.size = size;
    fm.ascent = static_cast<float>(m.ascender) * scale;
    fm.descent = -static_cast<float>(m.descender) * scale;
    fm.line_spacing = static_cast<float>(m.ascender - m.descender + m.lineGap) * scale;
    auto x = face->glyphs.find(static_cast<Rml::Character>('x'));
    fm.x_height = m.xHeight > 0 ? static_cast<float>(m.xHeight) * scale
                                : (x != face->glyphs.end() ? static_cast<float>(x->second.height) : 0.5f * size);
    fm.underline_position = m.underlineThickness != 0 ? -static_cast<float>(m.underlinePosition) * scale : 0.1f * size;
    fm.underline_thickness = std::max(1.0f, static_cast<float>(m.underlineThickness) * scale);
    fm.has_ellipsis = face->glyphs.count(static_cast<Rml::Character>(0x2026)) != 0;

    // The atlas reaches the render interface when RmlUi first draws with it, through GenerateTexture.
    Face* raw = face.get();
    face->texture = Rml::CallbackTextureSource([raw](const Rml::CallbackTextureInterface& ti) {
        return ti.GenerateTexture(raw->atlas, {raw->atlasWidth, raw->atlasHeight});
    });
    m_faces.push_back(std::move(face));
    return raw;
}

const FontEngine::Glyph* FontEngine::Find(const Face& face, Rml::Character c) {
    auto it = face.glyphs.find(c);
    return it != face.glyphs.end() ? &it->second : face.missing;
}

Rml::FontEffectsHandle FontEngine::PrepareFontEffects(Rml::FontFaceHandle, const Rml::FontEffectList& effects) {
    if (!effects.empty())
        Rml::Log::Message(Rml::Log::LT_WARNING, "UI font engine: font effects are not supported; drawn without them");
    return 0;
}

const Rml::FontMetrics& FontEngine::GetFontMetrics(Rml::FontFaceHandle handle) {
    return reinterpret_cast<const Face*>(handle)->metrics;
}

int FontEngine::GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string,
                               const Rml::TextShapingContext& context, Rml::Character) {
    const Face& face = *reinterpret_cast<const Face*>(handle);
    int width = 0;
    for (auto it = Rml::StringIteratorU8(string); it; ++it) {
        const Glyph* g = Find(face, *it);
        if (g == nullptr)
            continue;
        width += g->advance + static_cast<int>(context.letter_spacing);
    }
    return std::max(width, 0);
}

int FontEngine::GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle,
                               Rml::FontEffectsHandle, Rml::StringView string, Rml::Vector2f position,
                               Rml::ColourbPremultiplied colour, float, const Rml::TextShapingContext& context,
                               Rml::TexturedMeshList& mesh_list) {
    Face& face = *reinterpret_cast<Face*>(face_handle);
    // RmlUi calls this once per line of a text element, every line into the same list, and makes one geometry of each
    // mesh in it (its own engine keeps one mesh per texture and appends to it). So a line is appended to the mesh that
    // already draws from this face's atlas, or to a new one if none does -- never put in place of the lines before it.
    const Rml::Texture texture = face.texture.GetTexture(render_manager);
    auto found = std::find_if(mesh_list.begin(), mesh_list.end(),
                              [&](const Rml::TexturedMesh& m) { return m.texture == texture; });
    if (found == mesh_list.end()) {
        mesh_list.emplace_back();
        found = std::prev(mesh_list.end());
        found->texture = texture;
    }
    Rml::TexturedMesh& out = *found;
    // Whole pixels: the atlas holds each glyph at 1:1, so a glyph drawn on the pixel grid samples its texels exactly.
    const float baseX = std::round(position.x), baseY = std::round(position.y);
    int pen = 0;
    for (auto it = Rml::StringIteratorU8(string); it; ++it) {
        const Glyph* g = Find(face, *it);
        if (g == nullptr)
            continue;
        if (g->width > 0 && g->height > 0) {
            const float x0 = baseX + static_cast<float>(pen + g->x0), y0 = baseY + static_cast<float>(g->y0);
            const float x1 = x0 + static_cast<float>(g->width), y1 = y0 + static_cast<float>(g->height);
            const int base = static_cast<int>(out.mesh.vertices.size());
            out.mesh.vertices.push_back({{x0, y0}, colour, {g->u0, g->v0}});
            out.mesh.vertices.push_back({{x1, y0}, colour, {g->u1, g->v0}});
            out.mesh.vertices.push_back({{x1, y1}, colour, {g->u1, g->v1}});
            out.mesh.vertices.push_back({{x0, y1}, colour, {g->u0, g->v1}});
            out.mesh.indices.insert(out.mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
        pen += g->advance + static_cast<int>(context.letter_spacing);
    }
    return std::max(pen, 0);
}

int FontEngine::GetVersion(Rml::FontFaceHandle) {
    return 1; // a face's atlas never changes once it is made
}

void FontEngine::ReleaseFontResources() {
    m_faces.clear();
}

void FontEngine::Shutdown() {
    m_faces.clear();
    m_files.clear();
}

} // namespace BRITE::UI::Detail
