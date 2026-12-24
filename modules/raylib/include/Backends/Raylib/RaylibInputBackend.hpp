#pragma once

#include "Backends/IInputBackend.hpp"
#include "Backends/Raylib/GamepadRecovery.hpp"

#include <memory>

namespace BRITE {
namespace Backends {
namespace Raylib {

class RaylibInputBackend : public IInputBackend {
  public:
    RaylibInputBackend();
    ~RaylibInputBackend() override;

    /// Once a frame. raylib polls its own input as a frame ends; this asks again for a gamepad GLFW let go of while the
    /// system still holds it (see GamepadRecovery.hpp), on the platforms where that can happen.
    void PollEvents() override;

    bool IsKeyDown(KeyCode key) override;
    bool IsKeyPressed(KeyCode key) override;
    bool IsKeyReleased(KeyCode key) override;
    bool IsKeyRepeated(KeyCode key) override;

    bool IsMouseButtonDown(MouseButtonCode button) override;
    bool IsMouseButtonPressed(MouseButtonCode button) override;
    bool IsMouseButtonReleased(MouseButtonCode button) override;
    float GetMouseX() override;
    float GetMouseY() override;
    float GetMouseDeltaX() override;
    float GetMouseDeltaY() override;
    float GetMouseWheelMoveX() override;
    float GetMouseWheelMoveY() override;

    bool IsGamepadButtonDown(GamepadButtonCode button) override;
    bool IsGamepadButtonPressed(GamepadButtonCode button) override;
    bool IsGamepadButtonReleased(GamepadButtonCode button) override;
    float GetGamepadAxis(GamepadAxisCode axis) override;
    bool IsGamepadAvailable() override;
    std::string GetGamepadName() override;

  private:
    GamepadRecovery m_gamepadRecovery;
    std::unique_ptr<GamepadRecoveryPlatform> m_gamepadPlatform; // null where there is nothing to ask
};

} // namespace Raylib
} // namespace Backends
} // namespace BRITE
