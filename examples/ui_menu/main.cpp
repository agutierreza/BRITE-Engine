// ui_menu: a menu written as a document (ui/menu.rml) and a stylesheet (ui/menu.rcss), drawn by the UI module through
// the RenderPass. The arrow keys move the focus, Enter presses the focused choice, Escape goes back (quits); the mouse
// points and clicks. The keys are bound to the application's own actions once, at the start -- the UI never reads a
// key.
//
// The same source builds for the desktop and for the web platform, where it is the proof that the UI module compiles,
// links and draws in a browser.
//
//   ui_menu            runs until the window is closed, Quit is pressed or Escape
//   ui_menu --frames N runs N fixed ticks (60 a second) and exits

#include <Backends/Raylib/RaylibApplicationBackend.hpp>
#include <Backends/Raylib/RaylibInputBackend.hpp>
#include <Backends/Raylib/RaylibRenderBackend.hpp>
#include <Core/InputManager.hpp>
#include <Framework/Application.hpp>
#include <Framework/Scene.hpp>
#include <UI/UiActions.hpp>
#include <UI/UiContext.hpp>

#include <raylib.h>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

using namespace brite::framework;

namespace {

enum class Action { Up, Down, Left, Right, Confirm, Back };

const BRITE::UI::NavigationActions<Action> MENU{Action::Up,    Action::Down,    Action::Left,
                                                Action::Right, Action::Confirm, Action::Back};

} // namespace

class MenuScene : public Scene {
  public:
    MenuScene(Application* app, int ticksToRun) : Scene(app), m_ticksToRun(ticksToRun) {}

    void OnStart() override {
        m_ui = std::make_unique<BRITE::UI::Context>(*GetApp()->GetRenderBackend(), ::GetScreenWidth(),
                                                    ::GetScreenHeight());
        m_ui->Mount(UI_MENU_DOCUMENTS, "menu");
        m_ui->Mount(UI_MENU_FONTS, "fonts");
        m_ui->LoadFont("fonts/anonymous_pro_bold.ttf");
        m_ui->SetValue("menu", "title", "A menu in a document");
        m_ui->SetValue("menu", "chosen", "nothing yet");
        m_ui->OnEvent("menu", "choose", [this](const std::vector<BRITE::UI::Value>& arguments) {
            if (!arguments.empty())
                m_ui->SetValue("menu", "chosen", std::get<std::string>(arguments[0]));
        });
        m_ui->OnEvent("menu", "quit", [this](const std::vector<BRITE::UI::Value>&) { GetApp()->Quit(); });
        m_ui->Show(m_ui->Load("menu/menu.rml"));
    }

    void OnShutdown() override {
        m_ui.reset();
    }

    void OnLogicStep(double) override {
        BRITE::UI::FeedNavigation(*m_ui, MENU);
        BRITE::UI::FeedPointer(*m_ui);
        if (m_ticksToRun > 0 && ++m_ticksRun >= m_ticksToRun)
            GetApp()->Quit();
    }

    void OnRender(BRITE::RenderPass& pass) override {
        pass.ClearColor = BRITE::Color{34, 40, 52, 255};
        m_ui->SetSize(::GetScreenWidth(), ::GetScreenHeight());
        m_ui->Update();
        m_ui->Render(pass);
    }

  private:
    std::unique_ptr<BRITE::UI::Context> m_ui;
    int m_ticksToRun;
    int m_ticksRun = 0;
};

class MenuApp : public Application {
  public:
    explicit MenuApp(int ticksToRun)
        : Application(std::make_unique<BRITE::Backends::Raylib::RaylibApplicationBackend>(),
                      std::make_unique<BRITE::Backends::Raylib::RaylibInputBackend>(),
                      std::make_unique<BRITE::Backends::Raylib::RaylibRenderBackend>(), "UI menu", "ui_menu", "ui_menu",
                      1280, 720),
          m_ticksToRun(ticksToRun) {}

  protected:
    void OnStart() override {
        using BRITE::InputManager;
        using BRITE::KeyCode;
        InputManager::BindAction(Action::Up, KeyCode::Up);
        InputManager::BindAction(Action::Down, KeyCode::Down);
        InputManager::BindAction(Action::Left, KeyCode::Left);
        InputManager::BindAction(Action::Right, KeyCode::Right);
        InputManager::BindAction(Action::Confirm, KeyCode::Enter);
        InputManager::BindAction(Action::Back, KeyCode::Escape);
        InputManager::BindAction(Action::Up, BRITE::GamepadButtonCode::LeftFaceUp);
        InputManager::BindAction(Action::Down, BRITE::GamepadButtonCode::LeftFaceDown);
        InputManager::BindAction(Action::Left, BRITE::GamepadButtonCode::LeftFaceLeft);
        InputManager::BindAction(Action::Right, BRITE::GamepadButtonCode::LeftFaceRight);
        InputManager::BindAction(Action::Confirm, BRITE::GamepadButtonCode::RightFaceDown);
        InputManager::BindAction(Action::Back, BRITE::GamepadButtonCode::RightFaceRight);
        PushScene(std::make_shared<MenuScene>(this, m_ticksToRun));
    }

  private:
    int m_ticksToRun;
};

int main(int argc, char** argv) {
    int ticksToRun = 0; // 0: until the window is closed
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0)
            ticksToRun = std::atoi(argv[i + 1]);
    }
    MenuApp app(ticksToRun);
    app.Run();
    return 0;
}
