#include "vrchat.h"
#include "client_log.h"

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <winrt/base.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
constexpr wchar_t title[] = L"VR/Desktop Switcher by Zam";
constexpr wchar_t settingsKey[] = L"Software\\Zam\\VRDesktopSwapper";

enum Action { SignIn = 100, Browse, Refresh, Desktop, SteamVr, Launch, Source, Kofi, CancelCode };

std::wstring textOf(HWND control) {
    std::wstring value(GetWindowTextLengthW(control) + 1, L'\0');
    value.resize(GetWindowTextW(control, value.data(), static_cast<int>(value.size())));
    return value;
}

void setText(HWND control, const std::wstring& text) {
    SetWindowTextW(control, text.c_str());
}

bool validLauncher(const std::filesystem::path& path) {
    std::error_code error;
    return path.is_absolute() && _wcsicmp(path.filename().c_str(), L"launch.exe") == 0 &&
           std::filesystem::is_regular_file(path, error);
}

std::wstring defaultLauncher() {
    wchar_t path[32768]{};
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"LaunchPath", RRF_RT_REG_SZ,
                    nullptr, path, &size) == ERROR_SUCCESS) {
        return path;
    }
    wchar_t steam[32768]{};
    size = sizeof(steam);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath",
                    RRF_RT_REG_SZ, nullptr, steam, &size) == ERROR_SUCCESS) {
        const auto candidate = std::filesystem::path(steam) / L"steamapps/common/VRChat/launch.exe";
        if (validLauncher(candidate)) {
            return candidate.wstring();
        }
    }
    return {};
}

bool saveLauncher(const std::wstring& path) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"LaunchPath", REG_SZ,
        path.c_str(), static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

class Window {
public:
    explicit Window(HWND window) : window(window) {}

    void create() {
        account = control(L"STATIC", L"Sign in to VRChat", SS_NOPREFIX, 16, 16, 520, 22);
        usernameLabel = control(L"STATIC", L"Username or email", 0, 16, 49, 145, 22);
        username = control(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 166, 45, 270, 25);
        secretLabel = control(L"STATIC", L"Password", 0, 16, 81, 145, 22);
        secret = control(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP,
                         166, 77, 270, 25);
        signIn = button(L"Sign in", SignIn, 452, 77, 120);
        cancelCode = button(L"Start over", CancelCode, 452, 44, 120);
        ShowWindow(cancelCode, SW_HIDE);

        control(L"STATIC", L"VRChat launcher", 0, 16, 124, 129, 22);
        path = control(L"EDIT", defaultLauncher().c_str(), WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP,
                       146, 120, 320, 25);
        button(L"Browse...", Browse, 478, 120, 94);

        location = control(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL,
                           16, 160, 556, 25);
        world = control(L"STATIC", L"", SS_NOPREFIX, 16, 193, 556, 22);
        status = control(L"STATIC", L"", SS_NOPREFIX, 16, 227, 556, 56);

        refreshButton = button(L"Get Current Instance", Refresh, 16, 286, 170);
        desktop = control(L"BUTTON", L"Launch in Desktop mode", BS_AUTOCHECKBOX | WS_TABSTOP,
                          209, 286, 240, 28, Desktop);
        button(L"Launch SteamVR", SteamVr, 16, 328, 170);
        launchButton = button(L"Launch VRChat", Launch, 209, 328, 150);
        button(L"Source", Source, 390, 328, 81);
        button(L"Ko-fi", Kofi, 487, 328, 85);

        session = loadSession();
        if (session.auth.empty()) {
            setText(status, L"Get the current instance from VRChat, or sign in for account lookup.");
            updateControls();
        } else {
            startRefresh(true);
        }
    }

    void command(int id) {
        switch (id) {
        case SignIn: handleSignIn(); break;
        case Browse: browse(); break;
        case Refresh: startRefresh(); break;
        case Launch: launch(); break;
        case SteamVr: open(L"steam://rungameid/250820", L"SteamVR"); break;
        case Source: open(L"https://github.com/Zam6969/VR-Desktop-Swapper/", L"the repository"); break;
        case Kofi: open(L"https://ko-fi.com/cutezam", L"Ko-fi"); break;
        case CancelCode:
            if (!request.valid()) {
                storeSession({});
                challenge.clear();
                session = {};
                setText(secret, L"");
                setText(status, L"Sign in to find your current instance.");
                updateControls();
            }
            break;
        }
    }

    void tick() {
        if (request.valid() && request.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            if (closing) {
                request.wait();
                DestroyWindow(window);
                return;
            }
            try {
                receive(request.get());
            } catch (const winrt::hresult_error& error) {
                setText(status, L"VRChat request failed. " + std::wstring(error.message()));
            } catch (...) {
                setText(status, L"VRChat request failed. Try again.");
            }
        }
        updateControls();
        if (!request.valid() && GetTickCount64() >= nextRefresh) {
            KillTimer(window, 1);
        }
    }

    void close() {
        if (request.valid()) {
            closing = true;
            ShowWindow(window, SW_HIDE);
        } else {
            DestroyWindow(window);
        }
    }

private:
    HWND control(const wchar_t* type, const wchar_t* label, DWORD style,
                 int x, int y, int width, int height, int id = 0) {
        const HWND handle = CreateWindowExW(0, type, label, WS_VISIBLE | WS_CHILD | style,
            x, y, width, height, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (!handle) {
            throw winrt::hresult_error(HRESULT_FROM_WIN32(GetLastError()));
        }
        SendMessageW(handle, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
        return handle;
    }

    HWND button(const wchar_t* label, int id, int x, int y, int width) {
        return control(L"BUTTON", label, BS_PUSHBUTTON | WS_TABSTOP, x, y, width, 28, id);
    }

    template<class Task>
    void start(const wchar_t* message, Task task) {
        if (!SetTimer(window, 1, 150, nullptr)) {
            throw std::runtime_error("Failed to start request timer");
        }
        request = std::async(std::launch::async, [task = std::move(task)]() mutable {
            winrt::init_apartment();
            struct Uninitialize {
                ~Uninitialize() { winrt::uninit_apartment(); }
            } uninitialize;
            return task();
        });
        instance.clear();
        setText(location, L"");
        setText(world, L"");
        setText(status, message);
        updateControls();
    }

    void startRefresh(bool restoreSession = false) {
        if (request.valid() || GetTickCount64() < nextRefresh) {
            return;
        }
        nextRefresh = GetTickCount64() + 10000;
        start(L"Checking current instance...", [active = session, restoreSession] {
            if (!restoreSession) {
                Result local;
                local.location = activeClientInstance();
                if (!local.location.empty() || active.auth.empty()) {
                    local.fromClient = true;
                    local.message = local.location.empty()
                        ? L"No confirmed room in the running VRChat client. Join a room and refresh, or sign in for account lookup."
                        : L"Instance ready (running VRChat client).";
                    return local;
                }
            }
            return refresh(active);
        });
    }

    void handleSignIn() {
        if (request.valid()) {
            return;
        }
        if (signedIn) {
            storeSession({});
            session = {};
            signedIn = false;
            nextRefresh = 0;
            instance.clear();
            setText(account, L"Sign in to VRChat");
            setText(location, L"");
            setText(world, L"");
            setText(status, L"Saved session cleared from this PC.");
            updateControls();
            return;
        }

        auto passwordOrCode = textOf(secret);
        if (passwordOrCode.empty() || (challenge.empty() && textOf(username).empty())) {
            setText(status, L"Enter your VRChat credentials or verification code.");
            return;
        }
        setText(secret, L"");
        if (challenge.empty()) {
            start(L"Signing in...", [user = textOf(username), password = std::move(passwordOrCode)]() mutable {
                return ::signIn(std::move(user), std::move(password));
            });
        } else {
            start(L"Verifying code...", [active = session, method = challenge, code = std::move(passwordOrCode)] {
                return verify(active, method, code);
            });
        }
    }

    void receive(Result result) {
        if (result.fromClient) {
            instance = std::move(result.location);
            setText(location, instance);
            setText(status, result.message);
            return;
        }
        session = std::move(result.session);
        signedIn = result.signedIn;
        challenge = std::move(result.challenge);
        instance = std::move(result.location);
        setText(location, instance);
        setText(world, result.world.empty() ? L"" : L"World: " + result.world);
        setText(account, signedIn ? L"Signed in as " + result.account : L"Sign in to VRChat");
        setText(status, result.message);

        try {
            if (signedIn) {
                storeSession(session);
                setText(username, L"");
            } else if (result.expired) {
                session = {};
                storeSession({});
            }
        } catch (...) {
            setText(status, result.message + L" Windows couldn't update the saved session.");
        }
        if (!challenge.empty()) {
            SetFocus(secret);
        }
    }

    void updateControls() const {
        const bool ready = !request.valid();
        const bool showUser = !signedIn && challenge.empty();
        ShowWindow(usernameLabel, showUser ? SW_SHOW : SW_HIDE);
        ShowWindow(username, showUser ? SW_SHOW : SW_HIDE);
        ShowWindow(secretLabel, signedIn ? SW_HIDE : SW_SHOW);
        ShowWindow(secret, signedIn ? SW_HIDE : SW_SHOW);
        setText(secretLabel, challenge.empty() ? L"Password" : L"Verification code");
        setText(signIn, signedIn ? L"Forget session" : challenge.empty() ? L"Sign in" : L"Verify code");
        EnableWindow(username, ready);
        EnableWindow(secret, ready);
        EnableWindow(signIn, ready);
        ShowWindow(cancelCode, challenge.empty() ? SW_HIDE : SW_SHOW);
        EnableWindow(cancelCode, ready);
        const auto now = GetTickCount64();
        const bool cooling = now < nextRefresh;
        EnableWindow(refreshButton, ready && !cooling && challenge.empty());
        setText(refreshButton, cooling ? L"Refresh in " + std::to_wstring((nextRefresh - now + 999) / 1000) + L"s"
                                       : L"Get Current Instance");
        EnableWindow(launchButton, ready && !instance.empty());
    }

    void browse() const {
        std::array<wchar_t, 32768> file{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window;
        dialog.lpstrTitle = L"Select the VRChat launcher";
        dialog.lpstrFilter = L"VRChat launcher (launch.exe)\0launch.exe\0";
        dialog.lpstrFile = file.data();
        dialog.nMaxFile = static_cast<DWORD>(file.size());
        dialog.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&dialog)) {
            setText(path, file.data());
            if (!validLauncher(file.data())) {
                showError(L"Choose launch.exe from the VRChat installation folder.");
            } else if (!saveLauncher(file.data())) {
                showError(L"Windows couldn't save the launcher path.");
            }
        } else if (CommDlgExtendedError()) {
            showError(L"Windows couldn't open the file picker.");
        }
    }

    void launch() const {
        if (request.valid() || !isInstance(instance)) {
            return;
        }
        const std::filesystem::path launcher = textOf(path);
        if (!validLauncher(launcher)) {
            showError(L"Choose an existing VRChat launch.exe first.");
            return;
        }
        auto arguments = L"\"" + launcher.wstring() + L"\"";
        if (SendMessageW(desktop, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            arguments += L" --no-vr";
        }
        arguments += L" \"vrchat://launch?id=" + instance + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(launcher.c_str(), arguments.data(), nullptr, nullptr, FALSE, 0,
                            nullptr, launcher.parent_path().c_str(), &startup, &process)) {
            showError(L"Couldn't start the VRChat launcher. Windows error " + std::to_wstring(GetLastError()) + L".");
            return;
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        setText(status, saveLauncher(launcher.wstring()) ? L"VRChat launcher started."
                                     : L"VRChat launcher started. Windows couldn't save the launcher path.");
    }

    void open(const wchar_t* uri, const wchar_t* name) const {
        const auto result = ShellExecuteW(window, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32) {
            showError(L"Windows couldn't open " + std::wstring(name) + L".");
        }
    }

    void showError(const std::wstring& message) const {
        MessageBoxW(window, message.c_str(), title, MB_ICONWARNING);
    }

    HWND window;
    HWND account{}, usernameLabel{}, username{}, secretLabel{}, secret{}, signIn{}, cancelCode{}, path{};
    HWND location{}, world{}, status{}, refreshButton{}, desktop{}, launchButton{};
    std::future<Result> request;
    Session session;
    std::wstring challenge;
    std::wstring instance;
    ULONGLONG nextRefresh = 0;
    bool signedIn = false;
    bool closing = false;
};

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto state = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    try {
        switch (message) {
        case WM_CREATE: {
            auto created = std::make_unique<Window>(window);
            created->create();
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created.release()));
            return 0;
        }
        case WM_COMMAND:
            if (state && HIWORD(wParam) == BN_CLICKED) {
                state->command(LOWORD(wParam));
            }
            return 0;
        case WM_TIMER:
            if (state && wParam == 1) {
                state->tick();
            }
            return 0;
        case WM_CLOSE:
            if (state) {
                state->close();
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            delete state;
            break;
        }
    } catch (...) {
        MessageBoxW(window, L"Windows couldn't complete the operation.", title, MB_ICONERROR);
        return message == WM_CREATE ? -1 : 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ZamVRDesktopSwapper";
    if (!RegisterClassW(&wc)) {
        return 1;
    }
    constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT bounds{0, 0, 588, 373};
    AdjustWindowRect(&bounds, style, FALSE);
    const HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, title, style,
        CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
        nullptr, nullptr, instance, nullptr);
    if (!window) {
        return 1;
    }
    ShowWindow(window, show);
    MSG message{};
    BOOL status;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return status < 0 ? 1 : static_cast<int>(message.wParam);
}
