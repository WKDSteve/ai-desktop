// The tray icon of ai-desktop-tray (Windows only): a hidden window on a thread of its own holds the icon and answers
// its clicks; the server keeps the main thread.

#include "tray.hpp"

#include <windows.h>
#include <shellapi.h>
#include <windowsx.h>

#include <future>
#include <iostream>
#include <mutex>
#include <thread>
#include <utility>

#include "tray_text.hpp"

namespace ai_desktop::tray {

namespace {

constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kIconId = 1;
constexpr UINT_PTR kOpen = 1;
constexpr UINT_PTR kLog = 2;
constexpr UINT_PTR kQuit = 3;
constexpr wchar_t kClass[] = L"ai-desktop-tray";
constexpr UINT_PTR kRetryTimer = 1;
constexpr UINT kRetryMs = 2000;

Hooks g_hooks;
tray_text::Labels g_labels;
HWND g_window = nullptr;
UINT g_taskbar_created = 0;
std::thread g_thread;
std::mutex g_mutex;  // g_window between the icon's thread and stop()

std::wstring widen(const std::string& text) {
    if (text.empty()) return L"";
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

// The icon of the program (src/ai-desktop-tray.rc, resource 1) in the size of the tray; the default icon without it.
// LR_SHARED: the system owns the handle, so the adds after an Explorer restart load no new one and none leaks.
HICON load_icon() {
    const auto icon =
        static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    return icon ? icon : LoadIconW(nullptr, MAKEINTRESOURCEW(32512));  // IDI_APPLICATION, in its wide form
}

NOTIFYICONDATAW icon_data(HWND window) {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof data;
    data.hWnd = window;
    data.uID = kIconId;
    return data;
}

// Also again after Explorer restarted (TaskbarCreated): the old icon went with the old taskbar.
bool add_icon(HWND window) {
    NOTIFYICONDATAW data = icon_data(window);
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = kTrayMessage;
    data.hIcon = load_icon();
    const std::wstring tip = widen(tray_text::tooltip(g_labels, g_hooks.port));
    lstrcpynW(data.szTip, tip.c_str(), static_cast<int>(sizeof data.szTip / sizeof data.szTip[0]));
    if (!Shell_NotifyIconW(NIM_ADD, &data)) return false;
    data.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data);
    return true;
}

void remove_icon(HWND window) {
    NOTIFYICONDATAW data = icon_data(window);
    Shell_NotifyIconW(NIM_DELETE, &data);
}

void show_menu(HWND window, int x, int y) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kOpen, widen(g_labels.open).c_str());
    AppendMenuW(menu, MF_STRING, kLog, widen(g_labels.log).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kQuit, widen(g_labels.quit).c_str());
    SetMenuDefaultItem(menu, static_cast<UINT>(kOpen), FALSE);
    // Without the foreground the menu would not close on a click elsewhere (the documented quirk of tray menus).
    SetForegroundWindow(window);
    const UINT flags = TPM_RIGHTBUTTON | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
    TrackPopupMenuEx(menu, flags, x, y, window, nullptr);
    PostMessageW(window, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void call(const std::function<void()>& hook) {
    if (hook) hook();
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == kTrayMessage) {
        // NOTIFYICON_VERSION_4: the event in the low word of lparam, the anchor of the menu in wparam.
        switch (LOWORD(lparam)) {
            case NIN_SELECT:
            case NIN_KEYSELECT:
                call(g_hooks.open_dashboard);
                break;
            case WM_CONTEXTMENU:
                show_menu(window, GET_X_LPARAM(wparam), GET_Y_LPARAM(wparam));
                break;
            default:
                break;
        }
        return 0;
    }
    if (g_taskbar_created != 0 && message == g_taskbar_created) {
        if (add_icon(window)) KillTimer(window, kRetryTimer);
        return 0;
    }
    switch (message) {
        case WM_TIMER:
            // The icon could not be added yet (a start at logon, before Explorer's taskbar is there).
            if (wparam == kRetryTimer && add_icon(window)) KillTimer(window, kRetryTimer);
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wparam)) {
                case kOpen:
                    call(g_hooks.open_dashboard);
                    break;
                case kLog:
                    call(g_hooks.open_log);
                    break;
                case kQuit:
                    call(g_hooks.quit);
                    break;
                default:
                    break;
            }
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            // Windows ends the process soon after this returns: what the server leaves (hub.json, the control
            // secret, the agents' processes and worktrees) goes now, as Ctrl+C did in the console.
            if (wparam) call(g_hooks.end_session);
            return 0;
        case WM_CLOSE:
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            KillTimer(window, kRetryTimer);
            remove_icon(window);
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wparam, lparam);
    }
}

void run(std::promise<bool> ready) {
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof cls;
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.lpszClassName = kClass;
    RegisterClassExW(&cls);
    // A top-level window that is never shown (no taskbar button): a message-only window would not get TaskbarCreated
    // and WM_ENDSESSION.
    HWND window = CreateWindowExW(0, kClass, L"ai-desktop", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance,
                                  nullptr);
    if (!window) {
        ready.set_value(false);
        return;
    }
    g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    // Without a taskbar yet (a start at logon) the window stays and adds the icon as soon as it can: on
    // TaskbarCreated, and on a timer in case that message came before this window existed. A server without its icon
    // would run unseen.
    if (!add_icon(window)) {
        std::cerr << "ai-desktop: no taskbar yet; the tray icon follows as soon as there is one\n" << std::flush;
        SetTimer(window, kRetryTimer, kRetryMs, nullptr);
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_window = window;
    }
    ready.set_value(true);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_window = nullptr;
}

}  // namespace

bool start(Hooks hooks) {
    if (g_thread.joinable()) return false;
    g_hooks = std::move(hooks);
    g_labels = tray_text::labels_for(PRIMARYLANGID(GetUserDefaultUILanguage()));
    std::promise<bool> ready;
    std::future<bool> shown = ready.get_future();
    g_thread = std::thread(run, std::move(ready));
    if (shown.get()) return true;
    g_thread.join();
    return false;
}

void stop() {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_window) PostMessageW(g_window, WM_CLOSE, 0, 0);
    }
    if (g_thread.joinable()) g_thread.join();
}

void show_error(const std::string& text) {
    MessageBoxW(nullptr, widen(text).c_str(), L"ai-desktop", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

}  // namespace ai_desktop::tray
