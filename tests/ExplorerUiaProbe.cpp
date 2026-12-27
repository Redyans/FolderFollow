#include <windows.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shlguid.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>

using Microsoft::WRL::ComPtr;

static std::wstring readPath(IShellBrowser* browser) {
    ComPtr<IShellView> view;
    ComPtr<IFolderView> folders;
    ComPtr<IPersistFolder2> persisted;
    PIDLIST_ABSOLUTE id = nullptr;
    if (FAILED(browser->QueryActiveShellView(&view)) || FAILED(view.As(&folders)) ||
        FAILED(folders->GetFolder(IID_PPV_ARGS(&persisted))) || FAILED(persisted->GetCurFolder(&id)) || !id)
        return L"<unavailable>";
    wchar_t path[32768]{};
    const bool ok = SHGetPathFromIDListEx(id, path, ARRAYSIZE(path), GPFIDL_DEFAULT) != FALSE;
    CoTaskMemFree(id);
    return ok ? path : L"<virtual>";
}

int wmain() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation)))) {
        CoUninitialize(); return 3;
    }
    ComPtr<IUIAutomationCondition> tabs;
    VARIANT control{}; control.vt = VT_I4; control.lVal = UIA_TabItemControlTypeId;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, control, &tabs))) {
        CoUninitialize(); return 4;
    }
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows)))) {
        CoUninitialize(); return 5;
    }
    long count = 0; windows->get_Count(&count);
    for (long i = 0; i < count; ++i) {
        VARIANT index{}; index.vt = VT_I4; index.lVal = i;
        ComPtr<IDispatch> item; ComPtr<IWebBrowserApp> app;
        if (FAILED(windows->Item(index, &item)) || FAILED(item.As(&app))) continue;
        SHANDLE_PTR handle{};
        if (FAILED(app->get_HWND(&handle))) continue;
        HWND frame = reinterpret_cast<HWND>(handle);
        ComPtr<IServiceProvider> service; ComPtr<IShellBrowser> browser;
        HWND tab{};
        if (FAILED(item.As(&service)) || FAILED(service->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
            FAILED(browser->GetWindow(&tab))) continue;
        ComPtr<IUIAutomationElement> root;
        ComPtr<IUIAutomationElementArray> found;
        if (FAILED(automation->ElementFromHandle(frame, &root)) ||
            FAILED(root->FindAll(TreeScope_Descendants, tabs.Get(), &found)) || !found) continue;
        int elements = 0; found->get_Length(&elements);
        const std::wstring path = readPath(browser.Get());
        SHFILEINFOW shellInfo{};
        const bool hasDisplayName = !path.empty() && path[0] != L'<' &&
            SHGetFileInfoW(path.c_str(), 0, &shellInfo, sizeof(shellInfo), SHGFI_DISPLAYNAME) != 0;
        std::wprintf(L"item=%ld frame=%p shellTab=%p path=%ls display=%ls UIATabItems=%d\n", i, frame, tab,
                     path.c_str(), hasDisplayName ? shellInfo.szDisplayName : L"<none>", elements);
        for (int n = 0; n < elements; ++n) {
            ComPtr<IUIAutomationElement> element;
            if (FAILED(found->GetElement(n, &element)) || !element) continue;
            BSTR name{}; BSTR className{};
            UIA_HWND native{};
            RECT bounds{};
            element->get_CurrentName(&name);
            element->get_CurrentClassName(&className);
            element->get_CurrentNativeWindowHandle(&native);
            element->get_CurrentBoundingRectangle(&bounds);
            BOOL selected = FALSE;
            ComPtr<IUIAutomationSelectionItemPattern> pattern;
            const HRESULT patternHr = element->GetCurrentPatternAs(UIA_SelectionItemPatternId,
                IID_PPV_ARGS(&pattern));
            if (SUCCEEDED(patternHr) && pattern) pattern->get_CurrentIsSelected(&selected);
            std::wprintf(L"  name=%ls class=%ls hwnd=%p selected=%d rect=%ld,%ld-%ld,%ld\n",
                name ? name : L"", className ? className : L"", reinterpret_cast<HWND>(native), selected,
                bounds.left, bounds.top, bounds.right, bounds.bottom);
            SysFreeString(name); SysFreeString(className);
        }
    }
    CoUninitialize();
    return 0;
}
