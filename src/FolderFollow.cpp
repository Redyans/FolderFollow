#include "Navigation.h"
#include "resource.h"
#include "Startup.h"

#include <shellapi.h>
#include <strsafe.h>

namespace {
constexpr WCHAR windowClass[] = L"FolderFollow.Tray.327CD925";
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT resultMessage = WM_APP + 2;
constexpr UINT helpMessage = WM_APP + 3;
constexpr UINT_PTR hoverTimer = 1;
constexpr UINT_PTR sampleTimer = 2;
constexpr UINT sampleMs = 16;
constexpr UINT dwellMs = 130;
constexpr DWORD workerIdleMs = 15000;

HINSTANCE instance;
HWND tray;
HWINEVENTHOOK hook;
bool hoverEnabled = true;
bool watching;
bool timerPending;
bool samplePending;
bool skipSample;
ULONGLONG dwellUntil;
UINT taskbarCreated;
Result status = Result::Ready;
bool paused;
HWND source;
std::atomic<LONG> generation{};

struct SeenDialog { HWND window; DWORD thread; };
SeenDialog seen[32]{};
UINT nextSlot;

bool remember(HWND dialog, DWORD thread) {
    for (const auto& item : seen)
        if (item.window == dialog && item.thread == thread) return true;
    seen[nextSlot++ % ARRAYSIZE(seen)] = {dialog, thread};
    return false;
}

BOOL CALLBACK rememberOpen(HWND window, LPARAM) {
    if (IsWindowVisible(window) && isDialog(window))
        remember(window, GetWindowThreadProcessId(window, nullptr));
    return TRUE;
}

PCWSTR label(UINT id) {
    // Keep multiple localized strings alive for a single Win32 call.
    static WCHAR buffers[8][512];
    static UINT slot;
    auto& text = buffers[slot++ % ARRAYSIZE(buffers)];
    if (!LoadStringW(instance, id, text, ARRAYSIZE(text))) text[0] = 0;
    return text;
}

bool updateIcon(DWORD command, bool announce = false) {
    NOTIFYICONDATAW icon{sizeof(icon)};
    icon.hWnd = tray;
    icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    icon.uCallbackMessage = trayMessage;
    icon.hIcon = static_cast<HICON>(LoadImageW(instance,
        MAKEINTRESOURCEW(paused ? IDI_PAUSED : IDI_FOLDER), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    StringCchCopyW(icon.szTip, ARRAYSIZE(icon.szTip), label(IDS_NAME));
    StringCchCatW(icon.szTip, ARRAYSIZE(icon.szTip), L" · ");
    StringCchCatW(icon.szTip, ARRAYSIZE(icon.szTip), label(IDS_STATUS + static_cast<UINT>(status)));
    if (announce) {
        icon.uFlags |= NIF_INFO;
        icon.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
        StringCchCopyW(icon.szInfoTitle, ARRAYSIZE(icon.szInfoTitle), label(IDS_NAME));
        StringCchCopyW(icon.szInfo, ARRAYSIZE(icon.szInfo), label(IDS_INTRO));
    }
    return Shell_NotifyIconW(command, &icon);
}

// The hook only records window transitions. A single lazy worker handles
// shell COM and other processes, coalescing rapid switches to the newest pair.
HANDLE wake;
HANDLE worker;
SRWLOCK lock = SRWLOCK_INIT;
Transfer latest{};
bool stopping;
HWND lastMouseDialog;
HWND pendingDialog;

void processRequests(HRESULT apartment) {
    // STA calls may arrive while the worker is idle. Pump them without
    // extending the lifetime of the cached Explorer interfaces.
    ULONGLONG idleSince = GetTickCount64();
    for (;;) {
        const ULONGLONG elapsed = GetTickCount64() - idleSince;
        if (elapsed >= workerIdleMs) return;
        const DWORD wait = MsgWaitForMultipleObjectsEx(1, &wake,
            workerIdleMs - static_cast<DWORD>(elapsed), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (wait == WAIT_OBJECT_0 + 1) {
            MSG message{};
            for (int i = 0; i < 32 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i) {
                if (message.message == WM_QUIT) return;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            continue;
        }
        if (wait != WAIT_OBJECT_0) return;
        AcquireSRWLockExclusive(&lock);
        const auto task = latest;
        latest = {};
        const bool done = stopping;
        ReleaseSRWLockExclusive(&lock);
        if (done) return;
        if (!task.dialog || !task.active()) continue;
        const Result result = SUCCEEDED(apartment) ? navigate(task) : Result::NoAccess;
        if (result != Result::Cancelled && task.active())
            PostMessageW(tray, resultMessage, static_cast<WPARAM>(result), task.generation);
        idleSince = GetTickCount64();
    }
}

DWORD WINAPI runWorker(void*) {
    // Keep one STA apartment for the worker lifetime. COM-backed Shell
    // interfaces are released before the apartment is uninitialized.
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED |
        COINIT_DISABLE_OLE1DDE);
    for (;;) {
        processRequests(apartment);
        if (SUCCEEDED(apartment)) {
            clearNavigationCache();
        }

        // Queueing and retirement share the lock. If a new request arrived
        // while the idle timer expired, keep the same STA and process it.
        AcquireSRWLockExclusive(&lock);
        const bool retire = stopping || !latest.dialog;
        HANDLE retiring = nullptr;
        if (retire && !stopping) {
            retiring = worker;
            worker = nullptr;
        }
        ReleaseSRWLockExclusive(&lock);
        if (retire) {
            if (SUCCEEDED(apartment)) CoUninitialize();
            // The global handle is cleared before closing this local copy, so
            // queue/shutdown cannot race a CloseHandle on the same value.
            if (retiring) CloseHandle(retiring);
            return 0;
        }
    }
}

bool queue(const Transfer& task) {
    AcquireSRWLockExclusive(&lock);
    if (!stopping && !worker)
        worker = CreateThread(nullptr, 0, runWorker, nullptr, 0, nullptr);
    const bool accepted = !stopping && worker;
    if (accepted) {
        latest = task;
        SetEvent(wake);
    }
    ReleaseSRWLockExclusive(&lock);
    return accepted;
}

void shutdownWorker() {
    AcquireSRWLockExclusive(&lock);
    stopping = true;
    latest = {};
    const HANDLE running = worker;
    if (running) SetEvent(wake);
    ReleaseSRWLockExclusive(&lock);
    if (running) {
        // A slow network shell extension must not block process exit. Keep
        // the wake handle valid until process teardown in that case.
        const DWORD wait = WaitForSingleObject(running, 1000);
        CloseHandle(running);
        if (wait != WAIT_OBJECT_0) return;
    }
    CloseHandle(wake);
}

void follow(HWND from, HWND window, bool hover) {
    const LONG epoch = ++generation;
    if (!queue({from, window, GetWindowThreadProcessId(window, nullptr), epoch, &generation, hover}))
        PostMessageW(tray, resultMessage, static_cast<WPARAM>(Result::NoAccess), epoch);
}

void cancelDwell() {
    if (timerPending) KillTimer(tray, hoverTimer);
    timerPending = false;
    pendingDialog = nullptr;
}

void watchPointer(bool enable) {
    cancelDwell();
    if (samplePending) KillTimer(tray, sampleTimer);
    samplePending = skipSample = false;
    lastMouseDialog = nullptr;
    enable = enable && !paused && hoverEnabled;
    if (watching == enable) return;
    // Receive motion only while an Explorer window is active. No low-level
    // hook and no periodic wakeup when the mouse is still.
    RAWINPUTDEVICE device{1, 2, enable ? DWORD(RIDEV_INPUTSINK) : DWORD(RIDEV_REMOVE),
                          enable ? tray : nullptr};
    if (RegisterRawInputDevices(&device, 1, sizeof(device))) watching = enable;
    else if (enable) {
        hoverEnabled = false;
        status = Result::HoverUnavailable;
        updateIcon(NIM_MODIFY);
    }
}

void pointerMoved() {
    if (!watching || paused || !source || !hoverEnabled) return;
    if (samplePending) {
        // A drag can begin after the first packet and finish before the
        // trailing sample. Remember every modifier/button seen in the burst.
        skipSample = skipSample || pointerBusy();
        return;
    }
    // One trailing sample per burst. Don't restart the timer on later packets:
    // continuous motion must still be sampled, and the last point must be seen.
    skipSample = pointerBusy();
    samplePending = SetTimer(tray, sampleTimer, sampleMs, nullptr) != 0;
}

void samplePointer() {
    if (!samplePending) return;
    KillTimer(tray, sampleTimer);
    samplePending = false;
    if (!watching || paused || !source || !hoverEnabled) return;
    const bool blocked = skipSample || pointerBusy();
    HWND target = pointerRoot();
    if (target == lastMouseDialog) {
        if (timerPending && blocked) cancelDwell();
        return;
    }
    cancelDwell();
    lastMouseDialog = target;
    if (!target || target == source || blocked || !isDialog(target) ||
        GetForegroundWindow() != source) return;
    if (!remember(target, GetWindowThreadProcessId(target,nullptr)) || !isFolderDialog(target)) return;
    pendingDialog = target;
    dwellUntil = GetTickCount64() + dwellMs;
    timerPending = SetTimer(tray, hoverTimer, dwellMs, nullptr) != 0;
}

void hoverElapsed() {
    // A previously posted timer message can survive cancellation. Do not
    // count it as a full dwell on a newly entered dialog.
    if (!timerPending) return;
    const ULONGLONG now = GetTickCount64();
    if (now < dwellUntil) {
        if (!SetTimer(tray, hoverTimer, static_cast<UINT>(dwellUntil - now), nullptr)) cancelDwell();
        return;
    }
    HWND target = pendingDialog;
    cancelDwell();
    if (!source || !target || paused || !watching || (samplePending && skipSample) || pointerBusy() ||
        GetForegroundWindow() != source || pointerRoot() != target || !isFolderDialog(target)) return;
    // Keep Explorer in front. Background dialogs receive only targeted control messages.
    follow(source, target, true);
}

void CALLBACK onForeground(HWINEVENTHOOK, DWORD, HWND window, LONG object,
                           LONG, DWORD, DWORD) {
    if (!window || object != OBJID_WINDOW || paused) return;
    ++generation;
    const bool explorer = isExplorer(window);
    watchPointer(explorer);
    if (explorer) {
        source = window;
        return;
    }
    if (!isDialog(window)) {
        // The shell can briefly activate its task switcher or taskbar.
        WCHAR name[64]{};
        GetClassNameW(window, name, ARRAYSIZE(name));
        if (lstrcmpW(name, L"MultitaskingViewFrame") && lstrcmpW(name, L"XamlExplorerHostIslandWindow") &&
            lstrcmpW(name, L"Shell_TrayWnd") && lstrcmpW(name, L"Shell_SecondaryTrayWnd"))
            source = nullptr;
        return;
    }
    const DWORD thread = GetWindowThreadProcessId(window, nullptr);
    HWND from = source;
    source = nullptr;
    if (!remember(window, thread) || !from || (GetAsyncKeyState(VK_SHIFT) & 0x8000)) return;
    if (isFolderDialog(window)) follow(from, window, false);
}

void showHelp() {
    MessageBoxW(tray, label(IDS_HELP), label(IDS_NAME), MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
}

void menu() {
    HMENU popup = CreatePopupMenu();
    if (!popup) return;
    AppendMenuW(popup, MF_STRING | MF_DISABLED, 0, label(IDS_STATUS + static_cast<UINT>(status)));
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(popup, MF_STRING, IDS_PAUSE, label(paused ? IDS_RESUME : IDS_PAUSE));
    const auto startupState = startup::read();
    HMENU settings = CreatePopupMenu();
    if (settings) {
        AppendMenuW(settings, hoverEnabled ? MF_CHECKED : MF_STRING, IDS_HOVER, label(IDS_HOVER));
        if (startupState == startup::State::Moved) {
            AppendMenuW(settings, MF_STRING, IDS_REPAIR, label(IDS_REPAIR));
            AppendMenuW(settings, MF_STRING, IDS_REMOVE, label(IDS_REMOVE));
        } else {
            AppendMenuW(settings, startupState == startup::State::On ? MF_CHECKED : MF_STRING,
                        IDS_AUTO, label(IDS_AUTO));
        }
        AppendMenuW(popup, MF_POPUP, reinterpret_cast<UINT_PTR>(settings), label(IDS_SETTINGS));
    }
    AppendMenuW(popup, MF_STRING, IDS_GUIDE, label(IDS_GUIDE));
    AppendMenuW(popup, MF_STRING, IDS_ABOUT, label(IDS_ABOUT));
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(popup, MF_STRING, IDS_EXIT, label(IDS_EXIT));
    POINT cursor{};
    GetCursorPos(&cursor);
    SetForegroundWindow(tray);
    UINT choice = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN,
                                 cursor.x, cursor.y, 0, tray, nullptr);
    DestroyMenu(popup);
    PostMessageW(tray, WM_NULL, 0, 0);
    switch (choice) {
    case IDS_HOVER:
        hoverEnabled = !hoverEnabled;
        watchPointer(source && GetForegroundWindow() == source);
        break;
    case IDS_AUTO: case IDS_REPAIR: case IDS_REMOVE:
        if (startupState == startup::State::Error || startupState != startup::read() ||
            !startup::set(choice == IDS_REPAIR || (choice == IDS_AUTO && startupState == startup::State::Off)))
            MessageBoxW(tray, label(IDS_AUTOERROR), label(IDS_NAME), MB_OK | MB_ICONWARNING);
        break;
    case IDS_PAUSE:
        ++generation;
        source = nullptr;
        paused = !paused;
        watchPointer(false);
        status = paused ? Result::Paused : Result::Ready;
        if (!paused) EnumWindows(rememberOpen, 0);
        updateIcon(NIM_MODIFY);
        break;
    case IDS_GUIDE: showHelp(); break;
    case IDS_ABOUT:
        MessageBoxW(tray, label(IDS_ABOUT_TEXT), label(IDS_ABOUT), MB_OK | MB_ICONINFORMATION);
        break;
    case IDS_EXIT: DestroyWindow(tray); break;
    }
}

LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (taskbarCreated && message == taskbarCreated) {
        source = nullptr;
        watchPointer(false);
        ++generation;
        updateIcon(NIM_ADD);
        return 0;
    }
    switch (message) {
    case WM_INPUT:
        pointerMoved();
        return DefWindowProcW(window, message, w, l);
    case WM_TIMER:
        if (w == sampleTimer) samplePointer();
        else if (w == hoverTimer) hoverElapsed();
        return 0;
    case trayMessage:
        if (l == WM_LBUTTONUP || l == WM_RBUTTONUP) menu();
        return 0;
    case resultMessage:
        if (generation == l && !paused) {
            status = static_cast<Result>(w);
            updateIcon(NIM_MODIFY);
        }
        return 0;
    case helpMessage: showHelp(); return 0;
    case WM_DESTROY:
        ++generation;
        watchPointer(false);
        if (hook) UnhookWinEvent(hook);
        updateIcon(NIM_DELETE);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}
} // namespace

int WINAPI wWinMain(HINSTANCE module, HINSTANCE, PWSTR args, int) {
    instance = module;
    const bool exiting = !lstrcmpiW(args, L"/exit");
    HANDLE single = CreateMutexW(nullptr, FALSE, L"Local\\FolderFollow.327CD925");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND previous = FindWindowW(windowClass, nullptr);
        if (previous && exiting) {
            DWORD pid{};
            GetWindowThreadProcessId(previous, &pid);
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (process) {
                WCHAR other[MAX_PATH]{}, own[MAX_PATH]{};
                DWORD size = ARRAYSIZE(other);
                if (QueryFullProcessImageNameW(process, 0, other, &size) &&
                    GetModuleFileNameW(nullptr, own, MAX_PATH) && !lstrcmpiW(own, other))
                    PostMessageW(previous, WM_CLOSE, 0, 0);
                CloseHandle(process);
            }
        }
        CloseHandle(single);
        return 0;
    }
    if (exiting) { if (single) CloseHandle(single); return 0; }
    WNDCLASSW wc{};
    wc.lpfnWndProc = procedure;
    wc.hInstance = module;
    wc.lpszClassName = windowClass;
    RegisterClassW(&wc);
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    tray = CreateWindowExW(WS_EX_TOOLWINDOW, windowClass, L"", WS_POPUP,
                           0, 0, 0, 0, nullptr, nullptr, module, nullptr);
    if (tray && wake && single) {
        EnumWindows(rememberOpen, 0);
        hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                               onForeground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        HWND current = GetForegroundWindow();
        if (isExplorer(current)) { source = current; watchPointer(true); }
    }
    if (!hook || !updateIcon(NIM_ADD, true)) {
        if (tray) DestroyWindow(tray);
        MessageBoxW(nullptr, label(IDS_ERROR), label(IDS_NAME), MB_OK | MB_ICONERROR);
        return 1;
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    shutdownWorker();
    CloseHandle(single);
    return 0;
}
