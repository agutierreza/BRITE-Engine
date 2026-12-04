#pragma once
// RmlUi's render interface on BRITE: RmlUi's geometry becomes RenderPass data, never an immediate-mode call.
// CompileGeometry keeps a mesh in the backend (IRenderBackend::LoadGeometry2D); RenderGeometry records a
// Geometry2DDrawCommand into the pass being gathered, stamped with the scissor RmlUi has set; the backend draws the
// list in order when the pass is submitted. Textures are made from pixels (IRenderBackend::LoadTextureFromPixels): the
// font atlases RmlUi generates, and image files read through the file interface, decoded and premultiplied here.
//
// Of RmlUi's optional calls none is implemented: no transforms (RCSS `transform`), no clip masks (overflow clipped to a
// rounded or transformed box clips to its rectangle instead), no layers, filters or shaders (box-shadow, blur,
// gradients, mask images draw nothing of themselves).

#include <Backends/IRenderBackend.hpp>
#include <Backends/RenderPass.hpp>
#include <RmlUi/Core/RenderInterface.h>

#include <cstdint>
#include <vector>

namespace BRITE::UI::Detail {

class RenderInterface final : public Rml::RenderInterface {
  public:
    explicit RenderInterface(BRITE::Backends::IRenderBackend& backend) : m_backend(backend) {}

    /// Draws from now on go into `pass` (its Geometry2DCommands), until EndFrame.
    void BeginFrame(BRITE::RenderPass& pass);
    void EndFrame();
    /// Gives back what RmlUi released: called only once the pass that may still name them was submitted, as RmlUi can
    /// release a geometry in the very frame it drew it (when a text changes).
    void ReleasePending();

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override;
    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                        Rml::TextureHandle texture) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
    Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) override;
    void ReleaseTexture(Rml::TextureHandle texture) override;
    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;

  private:
    BRITE::Backends::IRenderBackend& m_backend;
    BRITE::RenderPass* m_pass = nullptr;
    bool m_scissorOn = false;
    BRITE::Rectangle m_scissor{0, 0, 0, 0};
    std::vector<BRITE::Geometry2DHandle> m_geometriesToRelease;
    std::vector<BRITE::TextureHandle> m_texturesToRelease;
    std::vector<BRITE::Vertex2D> m_vertexScratch;
    std::vector<std::uint32_t> m_indexScratch;
};

} // namespace BRITE::UI::Detail
