#include <windows.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shlguid.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>

using Microsoft::WRL::ComPtr;

static std::wstring className(HWND window) {
    wchar_t value[128]{};
    GetClassNameW(window, value, ARRAYSIZE(value));
    return value;
}

static HWND tabAncestor(HWND window, HWND frame) {
    for (HWND current = window; current && current != frame; current = GetParent(current))
        if (className(current) == L"ShellTabWindowClass") return current;
    return nullptr;
}

static std::wstring browserPath(IShellBrowser* browser) {
    ComPtr<IShellView> view;
    ComPtr<IFolderView> folderView;
    ComPtr<IPersistFolder2> persisted;
    PIDLIST_ABSOLUTE id = nullptr;
    if (FAILED(browser->QueryActiveShellView(&view)) || FAILED(view.As(&folderView)) ||
        FAILED(folderView->GetFolder(IID_PPV_ARGS(&persisted))) || FAILED(persisted->GetCurFolder(&id)) || !id)
        return L"<unavailable>";
    wchar_t path[32768]{};
    const bool ok = SHGetPathFromIDListEx(id, path, ARRAYSIZE(path), GPFIDL_DEFAULT) != FALSE;
    CoTaskMemFree(id);
    return ok ? path : L"<virtual>";
}

static void dumpChildren(HWND parent, int depth) {
    for (HWND child = GetWindow(parent, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        RECT rect{};
        GetWindowRect(child, &rect);
        wchar_t title[128]{};
        GetWindowTextW(child, title, ARRAYSIZE(title));
        const auto cls = className(child);
        std::wprintf(L"%*s%ls hwnd=%p vis=%d rect=%ld,%ld-%ld,%ld title=%ls\n",
            depth * 2, L"", cls.c_str(), child, IsWindowVisible(child) ? 1 : 0,
            rect.left, rect.top, rect.right, rect.bottom, title);
        if (depth < 5) dumpChildren(child, depth + 1);
    }
}

int wmain() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    HWND frame = GetForegroundWindow();
    const auto cls = className(frame);
    if (cls != L"CabinetWClass" && cls != L"ExploreWClass") {
        std::wprintf(L"Foreground is not Explorer. Open the affected Explorer window and rerun this read-only probe.\n");
        CoUninitialize();
        return 0;
    }
    GUITHREADINFO info{sizeof(info)};
    GetGUIThreadInfo(GetWindowThreadProcessId(frame, nullptr), &info);
    std::wprintf(L"frame=%p focus=%p focusClass=%ls active=%p activeClass=%ls\n",
        frame, info.hwndFocus, className(info.hwndFocus).c_str(), info.hwndActive,
        className(info.hwndActive).c_str());
    dumpChildren(frame, 0);

    RECT rect{};
    GetClientRect(frame, &rect);
    const POINT local[] = {{rect.right / 2, rect.bottom * 2 / 3},
                           {rect.right / 2, rect.bottom * 3 / 4},
                           {rect.right / 2, rect.bottom / 2}};
    for (const POINT point : local) {
        POINT screen = point;
        ClientToScreen(frame, &screen);
        HWND hit = WindowFromPoint(screen);
        std::wprintf(L"hit point=%ld,%ld hwnd=%p class=%ls tab=%p\n", screen.x, screen.y,
                     hit, className(hit).c_str(), tabAncestor(hit, frame));
    }

    ComPtr<IShellWindows> windows;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows)))) {
        long count = 0;
        windows->get_Count(&count);
        for (long i = 0; i < count; ++i) {
            VARIANT index{}; index.vt = VT_I4; index.lVal = i;
            ComPtr<IDispatch> item; ComPtr<IWebBrowserApp> app;
            if (FAILED(windows->Item(index, &item)) || FAILED(item.As(&app))) continue;
            SHANDLE_PTR native{};
            if (FAILED(app->get_HWND(&native)) || reinterpret_cast<HWND>(native) != frame) continue;
            ComPtr<IServiceProvider> service; ComPtr<IShellBrowser> browser;
            HWND browserWindow{};
            if (FAILED(item.As(&service)) || FAILED(service->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
                FAILED(browser->GetWindow(&browserWindow))) continue;
            ComPtr<IShellView> view; HWND viewWindow{};
            if (SUCCEEDED(browser->QueryActiveShellView(&view)) && view) view->GetWindow(&viewWindow);
            RECT tabRect{}, viewRect{};
            GetWindowRect(browserWindow, &tabRect); GetWindowRect(viewWindow, &viewRect);
            std::wprintf(L"item=%ld browser=%p tab=%p vis=%d rect=%ld,%ld-%ld,%ld view=%p viewVis=%d rect=%ld,%ld-%ld,%ld path=%ls\n",
                i, browserWindow, tabAncestor(browserWindow, frame), IsWindowVisible(browserWindow) ? 1 : 0,
                tabRect.left, tabRect.top, tabRect.right, tabRect.bottom, viewWindow, IsWindowVisible(viewWindow) ? 1 : 0,
                viewRect.left, viewRect.top, viewRect.right, viewRect.bottom, browserPath(browser.Get()).c_str());
        }
    }
    CoUninitialize();
    return 0;
}
