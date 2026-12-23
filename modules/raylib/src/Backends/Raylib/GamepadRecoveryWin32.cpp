// Getting a lost gamepad back: the platform's half, on Windows -- see GamepadRecovery.hpp. Everywhere else there is no
// half, and MakeSystemGamepadRecoveryPlatform answers null.
//
// Kept apart from RaylibInputBackend.cpp because <windows.h> and <raylib.h> cannot share a file (CloseWindow,
// Rectangle, DrawText and more are both raylib's and Windows').

#include "Backends/Raylib/GamepadRecovery.hpp"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// After <windows.h>, which defines the types these two use.
#include <dbt.h>
#include <xinput.h>

#include <spdlog/spdlog.h>

namespace BRITE {
namespace Backends {
namespace Raylib {

namespace {

// THE ONE THING THIS RELIES ON FROM GLFW'S INSIDES: the class of the hidden helper window GLFW makes at glfwInit, on
// the thread that called it, and to which Windows sends device arrivals (GLFW's win32_init.c, createHelperWindow). GLFW
// looks for pads when that window is sent WM_DEVICECHANGE / DBT_DEVICEARRIVAL of a device interface, and reads nothing
// of the broadcast but its type (Windows itself is stricter: see LookForPads). If a GLFW renames the class, no window
// is found and nothing happens: it fails safe, back to GLFW's own behaviour, and says so in the log.
constexpr wchar_t GLFW_HELPER_WINDOW_CLASS[] = L"GLFW3 Helper";
constexpr int CLASS_NAME_CHARACTERS = 64;

// The XInput libraries, in the order GLFW itself loads them (win32_init.c), so this reads the same XInput GLFW does.
constexpr const char* XINPUT_LIBRARIES[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll", "xinput1_2.dll",
                                            "xinput1_1.dll"};

using XInputGetStateFunction = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

BOOL CALLBACK FindGlfwHelperWindow(HWND window, LPARAM found) {
    wchar_t name[CLASS_NAME_CHARACTERS] = {};
    if (GetClassNameW(window, name, CLASS_NAME_CHARACTERS) > 0 && lstrcmpW(name, GLFW_HELPER_WINDOW_CLASS) == 0) {
        *reinterpret_cast<HWND*>(found) = window;
        return FALSE; // found: stop
    }
    return TRUE;
}

class Win32GamepadRecoveryPlatform final : public GamepadRecoveryPlatform {
  public:
    Win32GamepadRecoveryPlatform() {
        for (const char* library : XINPUT_LIBRARIES) {
            m_xinput = LoadLibraryA(library);
            if (!m_xinput)
                continue;
            m_getState = reinterpret_cast<XInputGetStateFunction>(
                reinterpret_cast<void*>(GetProcAddress(m_xinput, "XInputGetState")));
            if (m_getState)
                break;
            FreeLibrary(m_xinput);
            m_xinput = nullptr;
        }
    }
    ~Win32GamepadRecoveryPlatform() override {
        if (m_xinput)
            FreeLibrary(m_xinput);
    }
    Win32GamepadRecoveryPlatform(const Win32GamepadRecoveryPlatform&) = delete;
    Win32GamepadRecoveryPlatform& operator=(const Win32GamepadRecoveryPlatform&) = delete;

    bool IsXInputUserConnected(int user) override {
        if (!m_getState)
            return false; // no XInput on this system: no pad of its to find, so nothing is ever looked for
        XINPUT_STATE state = {};
        return m_getState(static_cast<DWORD>(user), &state) == ERROR_SUCCESS;
    }

    void LookForPads() override {
        // The helper window is the input thread's own: GLFW makes it where glfwInit runs, and input is polled there.
        HWND helper = nullptr;
        EnumThreadWindows(GetCurrentThreadId(), FindGlfwHelperWindow, reinterpret_cast<LPARAM>(&helper));
        if (!helper) {
            spdlog::warn(
                "BRITE: the gamepad went while XInput still holds one, and GLFW's helper window was not found: "
                "not asked to look again");
            return;
        }
        spdlog::info("BRITE: the gamepad went while XInput still holds one: asking GLFW to look for pads again");
        // Sent, not posted: the broadcast lives on this stack, and the helper window is this thread's, so SendMessage
        // runs its window procedure here and now. A whole device-interface broadcast, not a bare header: with a window
        // of the application's open, Windows delivered a bare DEV_BROADCAST_HDR of this type to nobody (measured:
        // SendMessage answered 0 and GLFW never looked), and this one to GLFW, which looked and found the pad.
        DEV_BROADCAST_DEVICEINTERFACE_W arrival = {};
        arrival.dbcc_size = sizeof(arrival);
        arrival.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        SendMessageW(helper, WM_DEVICECHANGE, DBT_DEVICEARRIVAL, reinterpret_cast<LPARAM>(&arrival));
    }

  private:
    HMODULE m_xinput = nullptr;
    XInputGetStateFunction m_getState = nullptr;
};

} // namespace

std::unique_ptr<GamepadRecoveryPlatform> MakeSystemGamepadRecoveryPlatform() {
    return std::make_unique<Win32GamepadRecoveryPlatform>();
}

} // namespace Raylib
} // namespace Backends
} // namespace BRITE

#else // not Windows: GLFW's other platforms are not known to lose a pad this way, and there is nothing to ask

namespace BRITE {
namespace Backends {
namespace Raylib {

std::unique_ptr<GamepadRecoveryPlatform> MakeSystemGamepadRecoveryPlatform() {
    return nullptr;
}

} // namespace Raylib
} // namespace Backends
} // namespace BRITE

#endif
