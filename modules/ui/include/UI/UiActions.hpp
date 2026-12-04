#pragma once
// Feeding a UI::Context from the client's own input: its BOUND ACTIONS for navigation (InputManager::BindAction, once,
// at startup) and the pointer. Read in a fixed tick (OnLogicStep), where InputManager's presses and repeats are
// counted.
//
//     enum class Action { MenuUp, MenuDown, MenuLeft, MenuRight, MenuConfirm, MenuBack, ... };
//     const UI::NavigationActions<Action> menu{Action::MenuUp, Action::MenuDown, Action::MenuLeft,
//                                               Action::MenuRight, Action::MenuConfirm, Action::MenuBack};
//     UI::FeedNavigation(ui, menu);   // in OnLogicStep
//     UI::FeedPointer(ui);            // likewise, when the pointer is in use

#include "UI/UiContext.hpp"

#include <Core/InputManager.hpp>

namespace BRITE::UI {

/// The six actions a client binds for moving through a document.
template <typename TEnum> struct NavigationActions {
    TEnum Up;
    TEnum Down;
    TEnum Left;
    TEnum Right;
    TEnum Confirm;
    TEnum Back;
};

/// Each direction on its press and on every repeat of one of its keys (IsActionPressedOrRepeated); Confirm and Back on
/// their press alone, so a held confirm clicks once.
template <typename TEnum> void FeedNavigation(Context& ui, const NavigationActions<TEnum>& actions) {
    if (InputManager::IsActionPressedOrRepeated(actions.Up))
        ui.Navigate(Navigation::Up);
    if (InputManager::IsActionPressedOrRepeated(actions.Down))
        ui.Navigate(Navigation::Down);
    if (InputManager::IsActionPressedOrRepeated(actions.Left))
        ui.Navigate(Navigation::Left);
    if (InputManager::IsActionPressedOrRepeated(actions.Right))
        ui.Navigate(Navigation::Right);
    if (InputManager::IsActionPressed(actions.Confirm))
        ui.Navigate(Navigation::Confirm);
    if (InputManager::IsActionPressed(actions.Back))
        ui.Navigate(Navigation::Back);
}

/// The pointer's position, and its left button's press and release.
inline void FeedPointer(Context& ui) {
    ui.PointerMove(InputManager::GetMouseX(), InputManager::GetMouseY());
    if (InputManager::IsMouseButtonPressed(MouseButtonCode::Left))
        ui.PointerDown();
    if (InputManager::IsMouseButtonReleased(MouseButtonCode::Left))
        ui.PointerUp();
}

} // namespace BRITE::UI
