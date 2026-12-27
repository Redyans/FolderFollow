#include <windows.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shlguid.h>
#include <wrl/client.h>
#include <iostream>
#include <string>
#include <vector>
#include <cstdio>

using Microsoft::WRL::ComPtr;

static std::wstring cls(HWND w) {
    wchar_t b[128]{};
    GetClassNameW(w, b, 128);
    return b;
}
static std::string utf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), out.data(), size, nullptr, nullptr);
    return out;
}
static std::wstring pathFor(IShellBrowser* browser) {
    ComPtr<IShellView> view;
    ComPtr<IFolderView> fv;
    ComPtr<IPersistFolder2> pf;
    PIDLIST_ABSOLUTE id = nullptr;
    if (!browser || FAILED(browser->QueryActiveShellView(&view)) || !view ||
        FAILED(view.As(&fv)) || FAILED(fv->GetFolder(IID_PPV_ARGS(&pf))) ||
        FAILED(pf->GetCurFolder(&id)) || !id) return {};
    wchar_t p[32768]{};
    const bool ok = SHGetPathFromIDListEx(id, p, 32768, GPFIDL_DEFAULT) != FALSE;
    CoTaskMemFree(id);
    return ok ? std::wstring(p) : L"<virtual>";
}
static BOOL CALLBACK enumChild(HWND child, LPARAM) {
    const std::wstring c = cls(child);
    if (c.find(L"Shell") != std::wstring::npos || c.find(L"Tab") != std::wstring::npos ||
        c.find(L"DefView") != std::wstring::npos) {
        const std::string name = utf8(c);
        fprintf(stderr, "    child=%p class=%s visible=%d\n", child, name.c_str(), IsWindowVisible(child) ? 1 : 0);
    }
    return TRUE;
}
static HWND viewWindow(IShellBrowser* browser) {
    ComPtr<IShellView> view;
    HWND w = nullptr;
    if (browser && SUCCEEDED(browser->QueryActiveShellView(&view)) && view)
        view->GetWindow(&w);
    return w;
}
static BOOL CALLBACK enumFrame(HWND frame, LPARAM) {
    if (cls(frame) != L"CabinetWClass" && cls(frame) != L"ExploreWClass") return TRUE;
    wchar_t title[256]{};
    GetWindowTextW(frame, title, 256);
    const std::string name = utf8(cls(frame));
    const std::string caption = utf8(title);
    fprintf(stderr, "frame=%p class=%s title=%s\n", frame, name.c_str(), caption.c_str());
    for (HWND tab = nullptr; (tab = FindWindowExW(frame, tab, L"ShellTabWindowClass", nullptr));) {
        fprintf(stderr, "  tab=%p visible=%d parent=%p\n", tab, IsWindowVisible(tab) ? 1 : 0, GetParent(tab));
    }
    return TRUE;
}

int wmain() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return 2;
    fprintf(stderr, "Explorer frames:\n");
    EnumWindows(enumFrame, 0);
    for (HWND frame = nullptr; (frame = FindWindowExW(nullptr, frame, L"CabinetWClass", nullptr));) {
        fprintf(stderr, "descendants frame=%p\n", frame);
        EnumChildWindows(frame, enumChild, 0);
    }
    ComPtr<IShellWindows> windows;
    const HRESULT create = CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows));
    fprintf(stderr, "CoCreateInstance=0x%08lx\n", static_cast<unsigned long>(create));
    if (FAILED(create)) {
        CoUninitialize(); return 3;
    }
    long count = 0; const HRESULT countHr = windows->get_Count(&count);
    fprintf(stderr, "get_Count=0x%08lx count=%ld\n", static_cast<unsigned long>(countHr), count);
    fprintf(stderr, "before-loop\n");
    for (long i = 0; i < count; ++i) {
        fprintf(stderr, "loop i=%ld\n", i);
        ComPtr<IDispatch> item; ComPtr<IWebBrowserApp> app;
        VARIANT index{}; index.vt = VT_I4; index.lVal = i;
        const HRESULT itemHr = windows->Item(index, &item);
        fprintf(stderr, "  itemHr=0x%08lx item=%p\n", static_cast<unsigned long>(itemHr), item.Get());
        const HRESULT appHr = item && SUCCEEDED(itemHr) ? item.As(&app) : E_FAIL;
        fprintf(stderr, "  appHr=0x%08lx app=%p\n", static_cast<unsigned long>(appHr), app.Get());
        if (FAILED(itemHr) || FAILED(appHr)) { fprintf(stderr, "item=%ld itemHr=0x%08lx appHr=0x%08lx\n", i, static_cast<unsigned long>(itemHr), static_cast<unsigned long>(appHr)); continue; }
        SHANDLE_PTR h{}; const HRESULT hwndHr = app->get_HWND(&h);
        if (FAILED(hwndHr)) { fprintf(stderr, "item=%ld get_HWND=0x%08lx\n", i, static_cast<unsigned long>(hwndHr)); continue; }
        HWND frame = reinterpret_cast<HWND>(h);
        fprintf(stderr, "  hwnd=0x%p class=%s\n", frame, utf8(cls(frame)).c_str());
        ComPtr<IServiceProvider> sp; ComPtr<IShellBrowser> sb;
        const HRESULT spHr = item.As(&sp);
        const HRESULT sbHr = SUCCEEDED(spHr) ? sp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&sb)) : E_FAIL;
        if (FAILED(spHr) || FAILED(sbHr)) { fprintf(stderr, "item=%ld frame=%p spHr=0x%08lx sbHr=0x%08lx\n", i, frame, static_cast<unsigned long>(spHr), static_cast<unsigned long>(sbHr)); continue; }
        HWND browserWindow{}; sb->GetWindow(&browserWindow);
        const std::wstring path = pathFor(sb.Get());
        const HWND view = viewWindow(sb.Get());
        if (true) {
            const std::string browserName = utf8(cls(browserWindow));
            const std::string pathName = utf8(path);
            const std::string viewName = utf8(cls(view));
            fprintf(stderr, "item=%ld frame=%p browser=%p browserClass=%s path=%s\n", i, frame,
                    browserWindow, browserName.c_str(), pathName.c_str());
            fprintf(stderr, "  view=%p viewClass=%s visible=%d foreground=%d\n", view, viewName.c_str(),
                    view && IsWindowVisible(view) ? 1 : 0, frame == GetForegroundWindow() ? 1 : 0);
            for (HWND t = nullptr; (t = FindWindowExW(frame, t, L"ShellTabWindowClass", nullptr));)
                fprintf(stderr, "  relation tab=%p browserEq=%d visible=%d\n", t, t == browserWindow ? 1 : 0,
                        IsWindowVisible(t) ? 1 : 0);
        }
    }
    fprintf(stderr, "after-loop\n");
    CoUninitialize();
    return 0;
}
