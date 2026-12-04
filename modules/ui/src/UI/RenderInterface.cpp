#include "RenderInterface.hpp"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Log.h>
#include <raylib.h>

#include <cstring>
#include <string>

namespace BRITE::UI::Detail {

void RenderInterface::BeginFrame(BRITE::RenderPass& pass) {
    m_pass = &pass;
    m_scissorOn = false;
}

void RenderInterface::EndFrame() {
    m_pass = nullptr;
}

void RenderInterface::ReleasePending() {
    for (const BRITE::Geometry2DHandle geometry : m_geometriesToRelease)
        m_backend.UnloadGeometry2D(geometry);
    for (const BRITE::TextureHandle texture : m_texturesToRelease)
        m_backend.UnloadTexture(texture);
    m_geometriesToRelease.clear();
    m_texturesToRelease.clear();
}

Rml::CompiledGeometryHandle RenderInterface::CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                             Rml::Span<const int> indices) {
    // RmlUi's vertex is BRITE's, field for field: a position, a premultiplied RGBA8 colour, a texture coordinate.
    m_vertexScratch.resize(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const Rml::Vertex& v = vertices[i];
        m_vertexScratch[i] = {{v.position.x, v.position.y},
                              {v.colour.red, v.colour.green, v.colour.blue, v.colour.alpha},
                              {v.tex_coord.x, v.tex_coord.y}};
    }
    m_indexScratch.resize(indices.size());
    for (std::size_t i = 0; i < indices.size(); ++i)
        m_indexScratch[i] = static_cast<std::uint32_t>(indices[i]);
    return static_cast<Rml::CompiledGeometryHandle>(m_backend.LoadGeometry2D(m_vertexScratch, m_indexScratch));
}

void RenderInterface::RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                                     Rml::TextureHandle texture) {
    if (m_pass == nullptr || geometry == 0)
        return;
    BRITE::Geometry2DDrawCommand command;
    command.Geometry = static_cast<BRITE::Geometry2DHandle>(geometry);
    command.Texture = static_cast<BRITE::TextureHandle>(texture);
    command.Translation = {translation.x, translation.y};
    if (m_scissorOn)
        command.Scissor = m_scissor;
    m_pass->Geometry2DCommands.push_back(command);
}

void RenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
    m_geometriesToRelease.push_back(static_cast<BRITE::Geometry2DHandle>(geometry));
}

// An image file (an <img>, an RCSS `decorator: image(...)`): read through the file interface, decoded by raylib on the
// CPU (the formats raylib is built with), and premultiplied, as RmlUi draws every texture.
Rml::TextureHandle RenderInterface::LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) {
    Rml::FileInterface* files = Rml::GetFileInterface();
    const Rml::FileHandle handle = files->Open(source);
    if (!handle)
        return 0;
    std::vector<unsigned char> bytes(files->Length(handle));
    const std::size_t read = files->Read(bytes.data(), bytes.size(), handle);
    files->Close(handle);
    const std::size_t dot = source.rfind('.');
    if (read != bytes.size() || bytes.empty() || dot == Rml::String::npos) {
        Rml::Log::Message(Rml::Log::LT_WARNING, "UI: could not read the image '%s'", source.c_str());
        return 0;
    }
    const std::string extension = source.substr(dot);
    ::Image image = ::LoadImageFromMemory(extension.c_str(), bytes.data(), static_cast<int>(bytes.size()));
    if (image.data == nullptr) {
        Rml::Log::Message(Rml::Log::LT_WARNING, "UI: could not decode the image '%s'", source.c_str());
        return 0;
    }
    // A compressed image (a DDS, say) is not converted -- raylib converts only between uncompressed formats -- and
    // keeps its smaller buffer, so it is refused here rather than read as width x height texels.
    ::ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) {
        Rml::Log::Message(Rml::Log::LT_WARNING, "the image '%s' is compressed; the UI reads only uncompressed images",
                          source.c_str());
        ::UnloadImage(image);
        return 0;
    }
    const int width = image.width, height = image.height;
    const std::size_t texels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::vector<BRITE::Color> pixels(texels);
    std::memcpy(pixels.data(), image.data, texels * sizeof(BRITE::Color));
    ::UnloadImage(image);
    for (BRITE::Color& p : pixels) {
        p.r = static_cast<unsigned char>((p.r * p.a + 127) / 255);
        p.g = static_cast<unsigned char>((p.g * p.a + 127) / 255);
        p.b = static_cast<unsigned char>((p.b * p.a + 127) / 255);
    }
    const BRITE::TextureHandle texture = m_backend.LoadTextureFromPixels(width, height, pixels);
    if (texture == BRITE::NullTextureHandle)
        return 0;
    dimensions = {width, height};
    return static_cast<Rml::TextureHandle>(texture);
}

Rml::TextureHandle RenderInterface::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) {
    // A font atlas, or any texture RmlUi renders itself: premultiplied RGBA8, top row first -- BRITE::Color's layout.
    const std::size_t texels = static_cast<std::size_t>(dimensions.x) * static_cast<std::size_t>(dimensions.y);
    if (dimensions.x <= 0 || dimensions.y <= 0 || source.size() != texels * sizeof(BRITE::Color))
        return 0;
    std::vector<BRITE::Color> pixels(texels);
    std::memcpy(pixels.data(), source.data(), source.size());
    return static_cast<Rml::TextureHandle>(m_backend.LoadTextureFromPixels(dimensions.x, dimensions.y, pixels));
}

void RenderInterface::ReleaseTexture(Rml::TextureHandle texture) {
    m_texturesToRelease.push_back(static_cast<BRITE::TextureHandle>(texture));
}

void RenderInterface::EnableScissorRegion(bool enable) {
    m_scissorOn = enable;
}

void RenderInterface::SetScissorRegion(Rml::Rectanglei region) {
    m_scissor = {static_cast<float>(region.Left()), static_cast<float>(region.Top()),
                 static_cast<float>(region.Width()), static_cast<float>(region.Height())};
}

} // namespace BRITE::UI::Detail
