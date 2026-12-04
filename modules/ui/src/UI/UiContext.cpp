#include "UI/UiContext.hpp"

#include "FontEngine.hpp"
#include "Interfaces.hpp"
#include "RenderInterface.hpp"

#include <RmlUi/Core.h>
#include <physfs.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <map>
#include <utility>

namespace BRITE::UI {

namespace {

// RmlUi is one per process: initialised with the first Context, shut down with the last. Its system, file and font
// interfaces are the module's, set before it starts; each Context draws through a render interface of its own.
struct Runtime {
    int users = 0;
    bool ready = false;
    bool ownsPhysfs = false;
    // What the module mounted itself, unmounted with the last Context -- never a mount it found already there.
    std::vector<std::string> mounted;
    int contextsMade = 0;
    Detail::SystemInterface system;
    Detail::FileInterface files;
    Detail::FontEngine fonts;
};

Runtime& TheRuntime() {
    static Runtime runtime;
    return runtime;
}

bool Acquire() {
    Runtime& r = TheRuntime();
    if (r.users++ > 0)
        return r.ready;
    if (!PHYSFS_isInit()) {
        if (PHYSFS_init(nullptr) == 0) {
            spdlog::error("UI: PhysicsFS would not start ({}); no document can be read",
                          PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode()));
        } else {
            r.ownsPhysfs = true;
        }
    }
    Rml::SetSystemInterface(&r.system);
    Rml::SetFileInterface(&r.files);
    Rml::SetFontEngineInterface(&r.fonts);
    r.ready = Rml::Initialise();
    if (!r.ready)
        spdlog::error("UI: RmlUi would not start");
    return r.ready;
}

void Release() {
    Runtime& r = TheRuntime();
    if (--r.users > 0)
        return;
    if (r.ready)
        Rml::Shutdown();
    r.ready = false;
    if (r.ownsPhysfs) {
        PHYSFS_deinit(); // unmounts everything with it
        r.ownsPhysfs = false;
    } else if (PHYSFS_isInit()) {
        for (const std::string& folder : r.mounted)
            PHYSFS_unmount(folder.c_str());
    }
    r.mounted.clear();
}

Rml::Variant ToVariant(const Value& value) {
    return std::visit([](const auto& v) { return Rml::Variant(v); }, value);
}

Value FromVariant(const Rml::Variant& variant) {
    switch (variant.GetType()) {
    case Rml::Variant::BOOL:
        return variant.Get<bool>();
    case Rml::Variant::INT:
    case Rml::Variant::INT64:
    case Rml::Variant::UINT:
    case Rml::Variant::UINT64:
    case Rml::Variant::BYTE:
        return variant.Get<int>();
    case Rml::Variant::FLOAT:
    case Rml::Variant::DOUBLE:
        return variant.Get<double>();
    default:
        return std::string(variant.Get<Rml::String>());
    }
}

Rml::Input::KeyIdentifier KeyFor(Navigation navigation) {
    switch (navigation) {
    case Navigation::Up:
        return Rml::Input::KI_UP;
    case Navigation::Down:
        return Rml::Input::KI_DOWN;
    case Navigation::Left:
        return Rml::Input::KI_LEFT;
    case Navigation::Right:
        return Rml::Input::KI_RIGHT;
    case Navigation::Confirm:
        return Rml::Input::KI_RETURN;
    case Navigation::Back:
        break;
    }
    return Rml::Input::KI_UNKNOWN;
}

// A mount point as PhysicsFS gives one back: "/" for the root, otherwise no leading '/', each run of '/' squeezed to
// one (as its own path sanitising does), and one '/' on the end.
std::string AsMountPoint(std::string point) {
    point.erase(std::unique(point.begin(), point.end(), [](char a, char b) { return a == '/' && b == '/'; }),
                point.end());
    point.erase(0, point.find_first_not_of('/'));
    if (point.empty())
        return "/";
    if (point.back() != '/')
        point += '/';
    return point;
}

} // namespace

struct Context::Impl {
    explicit Impl(BRITE::Backends::IRenderBackend& backend) : render(backend) {}

    // A data model: its values, kept here and read by RmlUi through a getter per name, and its event callbacks. In a
    // std::map, so the getters' and callbacks' pointers to it stay put as models are added.
    struct Model {
        Rml::DataModelConstructor constructor;
        Rml::DataModelHandle handle;
        std::map<std::string, Rml::Variant> values;
        std::map<std::string, std::function<void(const std::vector<Value>&)>> events;
    };

    Model* ModelNamed(const std::string& name) {
        auto it = models.find(name);
        if (it != models.end())
            return &it->second;
        Model& model = models[name];
        model.constructor = context->CreateDataModel(name);
        if (!model.constructor) {
            models.erase(name);
            spdlog::error("UI: the data model '{}' could not be made", name);
            return nullptr;
        }
        model.handle = model.constructor.GetModelHandle();
        return &model;
    }

    Rml::ElementDocument* Document(DocumentHandle document) const {
        auto it = documents.find(document);
        return it != documents.end() ? it->second : nullptr;
    }

    Detail::RenderInterface render;
    Settings settings;
    bool acquired = false;
    std::string name;
    Rml::Context* context = nullptr;
    int width = 0, height = 0;
    std::map<std::string, Model> models;
    std::map<DocumentHandle, Rml::ElementDocument*> documents;
    DocumentHandle nextDocument = 1;
};

Context::Context(BRITE::Backends::IRenderBackend& backend, int width, int height, Settings settings)
    : m_impl(std::make_unique<Impl>(backend)) {
    m_impl->settings = settings;
    if (!(m_impl->settings.ReferenceHeight > 0.0f)) {
        spdlog::warn("UI: a reference height of {} is no height; 720 is used", m_impl->settings.ReferenceHeight);
        m_impl->settings.ReferenceHeight = 720.0f;
    }
    m_impl->acquired = true;
    if (!Acquire())
        return;
    m_impl->name = "brite_ui_" + std::to_string(++TheRuntime().contextsMade);
    m_impl->context = Rml::CreateContext(m_impl->name, {width, height}, &m_impl->render);
    if (m_impl->context == nullptr) {
        spdlog::error("UI: the context could not be made");
        return;
    }
    SetSize(width, height);
}

Context::~Context() {
    if (m_impl->context != nullptr) {
        Rml::RemoveContext(m_impl->name);
        // Its geometry and textures go back through this context's render interface while the backend still lives.
        Rml::ReleaseRenderManagers();
    }
    m_impl->render.ReleasePending();
    if (m_impl->acquired)
        Release();
}

bool Context::IsReady() const {
    return m_impl->context != nullptr;
}

bool Context::Mount(const std::string& folderOrArchive, const std::string& mountPoint) {
    if (!PHYSFS_isInit()) {
        spdlog::error("UI: cannot mount '{}': PhysicsFS is not started", folderOrArchive);
        return false;
    }
    // Already mounted -- by the application, or by another module -- PhysicsFS succeeds and adds nothing, and that
    // mount is not the module's to take down: only what this call adds is recorded, to be unmounted with the last
    // Context. It stays where it was mounted, so a different mount point asked for finds nothing there, and the log
    // says so.
    const char* found = PHYSFS_getMountPoint(folderOrArchive.c_str());
    const bool mountedAlready = found != nullptr;
    const std::string foundAt = mountedAlready ? AsMountPoint(found) : std::string();
    if (PHYSFS_mount(folderOrArchive.c_str(), mountPoint.empty() ? nullptr : mountPoint.c_str(), 1) == 0) {
        spdlog::error("UI: cannot mount '{}' ({})", folderOrArchive, PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode()));
        return false;
    }
    if (!mountedAlready)
        TheRuntime().mounted.push_back(folderOrArchive);
    else if (foundAt != AsMountPoint(mountPoint))
        spdlog::warn("UI: '{}' is mounted already, at '{}'; it stays there, and nothing appears at '{}'",
                     folderOrArchive, foundAt, AsMountPoint(mountPoint));
    return true;
}

bool Context::LoadFont(const std::string& path) {
    if (!IsReady())
        return false;
    return Rml::LoadFontFace(path);
}

void Context::SetSize(int width, int height) {
    if (!IsReady() || (width == m_impl->width && height == m_impl->height))
        return;
    m_impl->width = width;
    m_impl->height = height;
    m_impl->context->SetDimensions({width, height});
    m_impl->context->SetDensityIndependentPixelRatio(static_cast<float>(height) / m_impl->settings.ReferenceHeight);
}

float Context::DpRatio() const {
    return IsReady() ? m_impl->context->GetDensityIndependentPixelRatio() : 1.0f;
}

void Context::SetValue(const std::string& model, const std::string& name, Value value) {
    if (!IsReady())
        return;
    Impl::Model* m = m_impl->ModelNamed(model);
    if (m == nullptr)
        return;
    auto it = m->values.find(name);
    if (it == m->values.end()) {
        Rml::Variant* slot = &m->values[name];
        *slot = ToVariant(value);
        m->constructor.BindFunc(name, [slot](Rml::Variant& out) { out = *slot; });
        return;
    }
    it->second = ToVariant(value);
    m->handle.DirtyVariable(name);
}

void Context::SetValue(const std::string& model, const std::string& name, const char* text) {
    SetValue(model, name, Value(std::string(text != nullptr ? text : "")));
}

void Context::OnEvent(const std::string& model, const std::string& name,
                      std::function<void(const std::vector<Value>&)> callback) {
    if (!IsReady())
        return;
    Impl::Model* m = m_impl->ModelNamed(model);
    if (m == nullptr)
        return;
    const bool bound = m->events.count(name) != 0;
    m->events[name] = std::move(callback);
    if (bound)
        return;
    auto* slot = &m->events[name];
    m->constructor.BindEventCallback(name, [slot](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        std::vector<Value> arguments;
        arguments.reserve(args.size());
        for (const Rml::Variant& arg : args)
            arguments.push_back(FromVariant(arg));
        if (*slot)
            (*slot)(arguments);
    });
}

DocumentHandle Context::Load(const std::string& path) {
    if (!IsReady())
        return NullDocument;
    Rml::ElementDocument* document = m_impl->context->LoadDocument(path);
    if (document == nullptr) {
        spdlog::error("UI: the document '{}' could not be loaded", path);
        return NullDocument;
    }
    const DocumentHandle handle = m_impl->nextDocument++;
    m_impl->documents[handle] = document;
    return handle;
}

void Context::Show(DocumentHandle document) {
    if (Rml::ElementDocument* d = m_impl->Document(document))
        d->Show(Rml::ModalFlag::None, Rml::FocusFlag::Auto);
}

void Context::Hide(DocumentHandle document) {
    if (Rml::ElementDocument* d = m_impl->Document(document))
        d->Hide();
}

void Context::Close(DocumentHandle document) {
    if (Rml::ElementDocument* d = m_impl->Document(document)) {
        d->Close();
        m_impl->documents.erase(document);
    }
}

bool Context::IsShown(DocumentHandle document) const {
    const Rml::ElementDocument* d = m_impl->Document(document);
    return d != nullptr && d->IsVisible();
}

void Context::Navigate(Navigation navigation) {
    if (!IsReady())
        return;
    if (navigation == Navigation::Back) {
        // A custom event, which bubbles: from the focused element up to its document.
        Rml::Element* from = m_impl->context->GetFocusElement();
        if (from != nullptr)
            from->DispatchEvent("back", Rml::Dictionary());
        return;
    }
    const Rml::Input::KeyIdentifier key = KeyFor(navigation);
    m_impl->context->ProcessKeyDown(key, 0);
    m_impl->context->ProcessKeyUp(key, 0);
}

void Context::PointerMove(float x, float y) {
    if (IsReady())
        m_impl->context->ProcessMouseMove(static_cast<int>(x), static_cast<int>(y), 0);
}

void Context::PointerDown() {
    if (IsReady())
        m_impl->context->ProcessMouseButtonDown(0, 0);
}

void Context::PointerUp() {
    if (IsReady())
        m_impl->context->ProcessMouseButtonUp(0, 0);
}

void Context::Update() {
    if (IsReady())
        m_impl->context->Update();
}

void Context::Render(BRITE::RenderPass& pass) {
    if (!IsReady())
        return;
    // The previous Render's pass was submitted by now: what RmlUi released since can go.
    m_impl->render.ReleasePending();
    m_impl->render.BeginFrame(pass);
    m_impl->context->Render();
    m_impl->render.EndFrame();
}

std::optional<Box> Context::ElementBox(DocumentHandle document, const std::string& id) const {
    Rml::ElementDocument* d = m_impl->Document(document);
    if (d == nullptr)
        return std::nullopt;
    Rml::Element* element = d->GetElementById(id);
    if (element == nullptr)
        return std::nullopt;
    const Rml::Vector2f at = element->GetAbsoluteOffset(Rml::BoxArea::Border);
    const Rml::Vector2f size = element->GetBox().GetSize(Rml::BoxArea::Border);
    return Box{at.x, at.y, size.x, size.y};
}

std::string Context::FocusedId() const {
    if (!IsReady())
        return {};
    Rml::Element* focus = m_impl->context->GetFocusElement();
    return focus != nullptr ? std::string(focus->GetId()) : std::string();
}

} // namespace BRITE::UI
