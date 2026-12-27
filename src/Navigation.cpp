#include "Navigation.h"

#include <commctrl.h>
#include <exdisp.h>
#include <oleacc.h>
#include <shlobj.h>
#include <shlguid.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <dlgs.h>
#include <strsafe.h>
#include <array>

using Microsoft::WRL::ComPtr;

namespace {
constexpr DWORD messageTimeoutMs = 350;
constexpr UINT pathCapacity = 32768;

bool hasClass(HWND window, PCWSTR expected) {
    WCHAR name[80];
    return GetClassNameW(window, name, ARRAYSIZE(name)) && !lstrcmpW(name, expected);
}

HWND child(HWND parent, PCWSTR name) {
    return parent ? FindWindowExW(parent, nullptr, name, nullptr) : nullptr;
}

bool send(HWND window, UINT message, WPARAM w, LPARAM l, DWORD_PTR* output = nullptr) {
    DWORD_PTR ignored{};
    return window && SendMessageTimeoutW(window, message, w, l,
        SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, messageTimeoutMs,
        output ? output : &ignored);
}

// A Windows 11 Explorer frame can expose multiple IWebBrowserApp objects.
// IShellBrowser owns the individual tab. Never use an arbitrary first match.
enum class FolderReadResult { Ok, NoFolder, TabUnavailable };
enum class TabSelectionResult { Unavailable, Selected, Ambiguous };

struct FolderCache {
    HWND frame{};
    HWND tab{};
    HWND view{};
    DWORD thread{};
    ComPtr<IShellBrowser> browser;
    WCHAR path[pathCapacity]{};
};

thread_local FolderCache folderCache;

HWND shellTabAncestor(HWND window, HWND frame) {
    for (HWND current = window; current && current != frame; current = GetParent(current))
        if (hasClass(current, L"ShellTabWindowClass")) return current;
    return nullptr;
}

bool multipleTabs(HWND frame) {
    HWND first = FindWindowExW(frame, nullptr, L"ShellTabWindowClass", nullptr);
    return first && FindWindowExW(frame, first, L"ShellTabWindowClass", nullptr);
}

bool readBrowserPath(IShellBrowser* browser, HWND frame, HWND* viewWindow, PWSTR path) {
    if (!browser) return false;
    ComPtr<IShellView> view;
    ComPtr<IFolderView> folders;
    ComPtr<IPersistFolder2> folder;
    PIDLIST_ABSOLUTE id = nullptr;
    if (FAILED(browser->QueryActiveShellView(&view)) || !view ||
        FAILED(view->GetWindow(viewWindow)) || !*viewWindow ||
        FAILED(view.As(&folders)) || FAILED(folders->GetFolder(IID_PPV_ARGS(&folder))) ||
        FAILED(folder->GetCurFolder(&id)) || !id) return false;
    const bool valid = SHGetPathFromIDListEx(id, path, pathCapacity, GPFIDL_DEFAULT) != FALSE;
    CoTaskMemFree(id);
    if (!valid || GetAncestor(*viewWindow, GA_ROOT) != frame) return false;
    const DWORD attrs = GetFileAttributesW(path);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

HWND focusedTabHint(HWND frame) {
    GUITHREADINFO info{sizeof(info)};
    const DWORD thread = GetWindowThreadProcessId(frame, nullptr);
    if (!GetGUIThreadInfo(thread, &info)) return nullptr;
    const HWND candidates[] = {info.hwndFocus, info.hwndActive, info.hwndCapture};
    for (HWND candidate : candidates) {
        if (HWND tab = shellTabAncestor(candidate, frame)) return tab;
        if (candidate && hasClass(candidate, L"ShellTabWindowClass")) return candidate;
    }
    return nullptr;
}

bool activeCandidate(HWND frame, HWND tab, HWND view) {
    return tab && view && IsWindow(tab) && IsWindow(view) && IsWindowVisible(tab) &&
           GetAncestor(view, GA_ROOT) == frame;
}

bool pathDisplayName(PCWSTR path, PWSTR name, UINT capacity) {
    SHFILEINFOW info{};
    if (!path || !path[0] || !SHGetFileInfoW(path, 0, &info, sizeof(info), SHGFI_DISPLAYNAME) ||
        !info.szDisplayName[0] || lstrlenW(info.szDisplayName) >= static_cast<int>(capacity)) return false;
    return SUCCEEDED(StringCchCopyW(name, capacity, info.szDisplayName));
}

TabSelectionResult selectedTabName(HWND frame, PWSTR name, UINT capacity, UINT* itemCount) {
    if (itemCount) *itemCount = 0;
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&automation)))) return TabSelectionResult::Unavailable;
    VARIANT type{};
    type.vt = VT_I4;
    type.lVal = UIA_TabItemControlTypeId;
    ComPtr<IUIAutomationCondition> tabCondition;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &tabCondition)))
        return TabSelectionResult::Unavailable;
    ComPtr<IUIAutomationElement> root;
    ComPtr<IUIAutomationElementArray> elements;
    if (FAILED(automation->ElementFromHandle(frame, &root)) || !root ||
        FAILED(root->FindAll(TreeScope_Descendants, tabCondition.Get(), &elements)) || !elements)
        return TabSelectionResult::Unavailable;
    int length = 0;
    if (FAILED(elements->get_Length(&length)) || length < 1)
        return TabSelectionResult::Unavailable;
    if (length > 128) return TabSelectionResult::Ambiguous;
    if (itemCount) *itemCount = static_cast<UINT>(length);
    WCHAR selected[260]{};
    UINT selectedCount = 0, selectionPatterns = 0, sameNameCount = 0;
    for (int i = 0; i < length; ++i) {
        ComPtr<IUIAutomationElement> element;
        ComPtr<IUIAutomationSelectionItemPattern> pattern;
        if (FAILED(elements->GetElement(i, &element)) || !element ||
            FAILED(element->GetCurrentPatternAs(UIA_SelectionItemPatternId, IID_PPV_ARGS(&pattern))) || !pattern)
            continue;
        ++selectionPatterns;
        BOOL isSelected = FALSE;
        if (FAILED(pattern->get_CurrentIsSelected(&isSelected))) continue;
        if (!isSelected) continue;
        BSTR label = nullptr;
        if (FAILED(element->get_CurrentName(&label)) || !label || !label[0] ||
            lstrlenW(label) >= static_cast<int>(ARRAYSIZE(selected))) {
            SysFreeString(label);
            continue;
        }
        ++selectedCount;
        StringCchCopyW(selected, ARRAYSIZE(selected), label);
        SysFreeString(label);
    }
    if (!selectionPatterns) return TabSelectionResult::Unavailable;
    if (selectedCount != 1) return TabSelectionResult::Ambiguous;
    for (int i = 0; i < length; ++i) {
        ComPtr<IUIAutomationElement> element;
        BSTR label = nullptr;
        if (FAILED(elements->GetElement(i, &element)) || !element || FAILED(element->get_CurrentName(&label)) || !label)
            continue;
        if (CompareStringOrdinal(label, -1, selected, -1, TRUE) == CSTR_EQUAL) ++sameNameCount;
        SysFreeString(label);
    }
    if (sameNameCount != 1 || FAILED(StringCchCopyW(name, capacity, selected)))
        return TabSelectionResult::Ambiguous;
    return TabSelectionResult::Selected;
}

struct BrowserCandidate {
    ComPtr<IShellBrowser> browser;
    HWND tab{};
    HWND view{};
    WCHAR displayName[260]{};
};

int resolveActiveCandidate(const BrowserCandidate* candidates, UINT count,
                           TabSelectionResult selection, PCWSTR selectedName,
                           HWND focusedTab, bool confirmedSingleTab) {
    if (!candidates || !count) return -1;
    if (selection == TabSelectionResult::Ambiguous) return -1;
    if (selection == TabSelectionResult::Selected) {
        if (!selectedName || !selectedName[0]) return -1;
        int match = -1;
        for (UINT i = 0; i < count; ++i) {
            if (CompareStringOrdinal(candidates[i].displayName, -1, selectedName, -1, TRUE) != CSTR_EQUAL) continue;
            if (match >= 0) return -1;
            match = static_cast<int>(i);
        }
        return match;
    }
    if (focusedTab) {
        int match = -1;
        for (UINT i = 0; i < count; ++i) {
            if (candidates[i].tab != focusedTab) continue;
            if (match >= 0) return -1;
            match = static_cast<int>(i);
        }
        if (match >= 0) return match;
    }
    return confirmedSingleTab && count == 1 ? 0 : -1;
}

FolderReadResult readFolder(HWND frame, PWSTR path) {
    if (!isExplorer(frame)) return FolderReadResult::NoFolder;
    const DWORD frameThread = GetWindowThreadProcessId(frame, nullptr);
    const bool hasMultipleHwndTabs = multipleTabs(frame);
    // Focus is a cheap first signal. Windows 11 may keep all tab and view
    // windows visible, so use UI Automation's selected TabItem name to resolve
    // a multi-tab frame when the focused HWND does not identify its tab.
    const HWND hint = focusedTabHint(frame);
    WCHAR selectedName[260]{};
    UINT uiAutomationTabCount = 0;
    const TabSelectionResult selection = selectedTabName(frame, selectedName, ARRAYSIZE(selectedName),
                                                          &uiAutomationTabCount);
    const bool hasMultipleTabs = hasMultipleHwndTabs || uiAutomationTabCount > 1;
    const bool hasSelectedName = selection == TabSelectionResult::Selected;

    // The cached browser is tied to the frame, tab and shell-view HWND. We
    // still query its current PIDL on every use, so navigation and tab changes
    // cannot return a stale path.
    // A UIA name is not a stable identity for an IShellBrowser. When UIA
    // reports a selected tab, always enumerate and resolve all candidates so
    // duplicate Shell display names cannot let a cached browser win early.
    if (selection == TabSelectionResult::Unavailable && folderCache.browser &&
        folderCache.frame == frame && folderCache.thread == frameThread &&
        IsWindow(folderCache.tab) && IsWindow(folderCache.view) &&
        (hint == folderCache.tab ||
         (!hasMultipleTabs && !hint && IsWindowVisible(folderCache.view)))) {
        HWND currentView{};
        WCHAR current[pathCapacity]{};
        if (readBrowserPath(folderCache.browser.Get(), frame, &currentView, current) &&
            currentView == folderCache.view && activeCandidate(frame, folderCache.tab, currentView)) {
            StringCchCopyW(folderCache.path, pathCapacity, current);
            StringCchCopyW(path, pathCapacity, current);
            return FolderReadResult::Ok;
        }
        folderCache.browser.Reset();
    }

    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows))))
        return FolderReadResult::NoFolder;
    long count = 0;
    if (FAILED(windows->get_Count(&count))) return FolderReadResult::NoFolder;
    std::array<BrowserCandidate, 128> candidates{};
    UINT candidateCount = 0;
    bool overflow = false;
    VARIANT index{};
    index.vt = VT_I4;
    for (; index.lVal < count; ++index.lVal) {
        ComPtr<IDispatch> item;
        ComPtr<IWebBrowserApp> app;
        SHANDLE_PTR handle{};
        if (FAILED(windows->Item(index, &item)) || !item || FAILED(item.As(&app)) ||
            FAILED(app->get_HWND(&handle)) || reinterpret_cast<HWND>(handle) != frame) continue;
        ComPtr<IServiceProvider> services;
        ComPtr<IShellBrowser> browser;
        HWND browserWindow{};
        if (FAILED(item.As(&services)) ||
            FAILED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
            FAILED(browser->GetWindow(&browserWindow))) continue;
        HWND tab = shellTabAncestor(browserWindow, frame);
        if (!tab) tab = hasClass(browserWindow, L"ShellTabWindowClass") ? browserWindow : nullptr;
        if (!tab) continue;
        HWND view{};
        WCHAR candidate[pathCapacity]{};
        if (!readBrowserPath(browser.Get(), frame, &view, candidate) ||
            !activeCandidate(frame, tab, view)) continue;
        WCHAR displayName[260]{};
        if (!pathDisplayName(candidate, displayName, ARRAYSIZE(displayName))) continue;
        if (candidateCount >= candidates.size()) { overflow = true; break; }
        candidates[candidateCount].browser = browser;
        candidates[candidateCount].tab = tab;
        candidates[candidateCount].view = view;
        StringCchCopyW(candidates[candidateCount].displayName, ARRAYSIZE(candidates[candidateCount].displayName), displayName);
        ++candidateCount;
    }
    if (overflow) return FolderReadResult::TabUnavailable;
    const int selectedIndex = resolveActiveCandidate(candidates.data(), candidateCount,
        selection, hasSelectedName ? selectedName : nullptr, hint, !hasMultipleTabs);
    if (selectedIndex < 0) return candidateCount ? FolderReadResult::TabUnavailable : FolderReadResult::NoFolder;
    BrowserCandidate& selected = candidates[static_cast<UINT>(selectedIndex)];
    HWND selectedView{};
    WCHAR selectedPath[pathCapacity]{};
    if (!readBrowserPath(selected.browser.Get(), frame, &selectedView, selectedPath) ||
        selectedView != selected.view || !activeCandidate(frame, selected.tab, selectedView))
        return FolderReadResult::TabUnavailable;

    folderCache.frame = frame;
    folderCache.tab = selected.tab;
    folderCache.view = selected.view;
    folderCache.thread = frameThread;
    folderCache.browser = selected.browser;
    StringCchCopyW(folderCache.path, pathCapacity, selectedPath);
    StringCchCopyW(path, pathCapacity, selectedPath);
    return FolderReadResult::Ok;
}

HWND addressBar(HWND dialog) {
    if (!child(dialog, L"DUIViewWndClassName")) return nullptr;
    HWND rebar = child(child(dialog, L"WorkerW"), REBARCLASSNAMEW);
    return child(child(rebar, L"Address Band Root"), PROGRESS_CLASSW);
}

HWND addressEdit(HWND bar) {
    return child(child(child(bar, WC_COMBOBOXEXW), WC_COMBOBOXW), WC_EDITW);
}

HWND focusOf(DWORD thread) {
    GUITHREADINFO info{sizeof(info)};
    return GetGUIThreadInfo(thread, &info) ? info.hwndFocus : nullptr;
}

Result goToAddress(const Transfer& request, HWND bar, PWSTR path) {
    const HWND original = focusOf(request.dialogThread);
    const HWND toolbar = child(child(bar, L"Breadcrumb Parent"), TOOLBARCLASSNAMEW);
    if (!toolbar || !IsWindowVisible(toolbar) || !request.active()) return Result::Cancelled;

    // A non-button hit switches the breadcrumb to edit mode, even on a full
    // toolbar. Neither the global cursor nor the file-name edit is involved.
    const LPARAM blank = MAKELPARAM(-2, -2);
    if (!send(toolbar, WM_LBUTTONDOWN, MK_LBUTTON, blank) ||
        !send(toolbar, WM_LBUTTONUP, 0, blank)) return Result::NoAccess;
    HWND edit = nullptr;
    for (int i = 0; i < 16; ++i) {
        if (!request.active()) return Result::Cancelled;
        edit = addressEdit(bar);
        if (edit && IsWindowVisible(edit) && focusOf(request.dialogThread) == edit) break;
        Sleep(10);
    }
    auto inAddress = [&] {
        return request.active() && edit && edit == addressEdit(bar) && IsWindowVisible(edit) &&
               GetAncestor(edit, GA_ROOT) == request.dialog && focusOf(request.dialogThread) == edit;
    };
    if (!inAddress()) return Result::NoAccess;

    // Directory-only input. Refuse to submit a truncated or altered address.
    const int size = lstrlenW(path);
    if (size && size + 1 < static_cast<int>(pathCapacity) && path[size - 1] != L'\\') {
        path[size] = L'\\';
        path[size + 1] = 0;
    }
    WCHAR actual[pathCapacity];
    DWORD_PTR written{};
    if (!send(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(path), &written) || !written ||
        !send(edit, WM_GETTEXT, pathCapacity, reinterpret_cast<LPARAM>(actual), &written) ||
        !written || lstrcmpW(actual, path) || !inAddress()) return Result::NoAccess;

    // Send directly to the validated address edit. Posting Return to the
    // dialog's message loop could trigger its default Open or Save button.
    if (!send(edit, WM_KEYDOWN, VK_RETURN, 0x001c0001)) return Result::NoAccess;
    for (int i = 0; i < 20 && inAddress(); ++i) Sleep(10);
    if (original && request.active() && IsChild(request.dialog, original) &&
        IsWindowVisible(original) && IsWindowEnabled(original) &&
        focusOf(request.dialogThread) == toolbar) {
        send(request.dialog, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(original), TRUE);
    }
    return Result::Address;
}

HWND browseTree(HWND dialog) {
    constexpr int treeId = 14145, promptId = 14146;
    if (!GetDlgItem(dialog, promptId) || !GetDlgItem(dialog, treeId)) return nullptr;
    HWND host = child(dialog, L"SHBrowseForFolder ShellNameSpace Control");
    HWND tree = host ? GetDlgItem(host, 100) : GetDlgItem(dialog, treeId);
    return hasClass(tree, WC_TREEVIEWW) && IsWindowVisible(tree) ? tree : nullptr;
}

// SHBrowseForFolder's BFFM_SETSELECTION takes a process-local pointer.
// Use scalar tree messages and marshalled accessibility names across processes.
#include "FolderTree.inl"
} // namespace

bool isExplorer(HWND window) {
    return hasClass(window, L"CabinetWClass") || hasClass(window, L"ExploreWClass");
}

bool isDialog(HWND window) {
    return hasClass(window, L"#32770");
}

namespace {
// The pre-Vista Explorer-style common dialog uses "Look in" and a shell
// view. A title like "Import" alone must never authorize navigation.
HWND classicEdit(HWND dialog) {
    if (child(dialog, L"DUIViewWndClassName") ||
        !hasClass(GetDlgItem(dialog, cmb2), WC_COMBOBOXW) ||
        !hasClass(GetDlgItem(dialog, cmb1), WC_COMBOBOXW) ||
        !hasClass(GetDlgItem(dialog, lst2), L"SHELLDLL_DefView") ||
        !hasClass(GetDlgItem(dialog, IDOK), WC_BUTTONW) ||
        !hasClass(GetDlgItem(dialog, IDCANCEL), WC_BUTTONW)) return nullptr;
    HWND host = GetDlgItem(dialog, cmb13);
    HWND edit = host ? child(child(host, WC_COMBOBOXW), WC_EDITW) : GetDlgItem(dialog, edt1);
    return hasClass(edit, WC_EDITW) && IsWindowVisible(edit) && IsWindowEnabled(edit) &&
           !(GetWindowLongPtrW(edit, GWL_STYLE) & (ES_PASSWORD | ES_READONLY)) ? edit : nullptr;
}

bool readText(HWND field, PWSTR value, UINT capacity) {
    DWORD_PTR length{}, got{};
    return send(field, WM_GETTEXTLENGTH, 0, 0, &length) && length < capacity &&
           send(field, WM_GETTEXT, capacity, reinterpret_cast<LPARAM>(value), &got) && got == length;
}

struct DialogPathCache {
    HWND dialog{};
    DWORD thread{};
    WCHAR path[pathCapacity]{};
    bool valid{};
};

thread_local DialogPathCache dialogPathCache;
void rememberDialogPath(HWND dialog, DWORD thread, PCWSTR path);

bool canonicalPathEqual(PCWSTR left, PCWSTR right) {
    if (!left || !right || !left[0] || !right[0]) return false;
    WCHAR a[pathCapacity]{}, b[pathCapacity]{};
    if (FAILED(StringCchCopyW(a, pathCapacity, left)) || FAILED(StringCchCopyW(b, pathCapacity, right))) return false;
    auto trim = [](PWSTR value) {
        UINT length = lstrlenW(value);
        while (length > 3 && value[length - 1] == L'\\') value[--length] = 0;
    };
    trim(a); trim(b);
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

bool validDirectoryPath(PCWSTR value) {
    if (!value || value[1] != L':' || value[2] != L'\\') return false;
    const DWORD attr = GetFileAttributesW(value);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool readCurrentDialogPath(HWND dialog, PWSTR path) {
    if (HWND edit = classicEdit(dialog)) {
        WCHAR value[pathCapacity]{};
        if (readText(edit, value, ARRAYSIZE(value)) && validDirectoryPath(value)) {
            StringCchCopyW(path, pathCapacity, value);
            return true;
        }
    }
    HWND bar = addressBar(dialog);
    HWND toolbar = bar ? child(child(bar, L"Breadcrumb Parent"), TOOLBARCLASSNAMEW) : nullptr;
    if (!toolbar) return false;
    WCHAR text[pathCapacity]{};
    DWORD_PTR got{};
    if (!send(toolbar, WM_GETTEXT, pathCapacity, reinterpret_cast<LPARAM>(text), &got) || !text[0]) return false;
    for (PWSTR start = text; *start; ++start) {
        if (start[1] != L':' || start[2] != L'\\') continue;
        WCHAR candidate[pathCapacity]{};
        if (FAILED(StringCchCopyW(candidate, pathCapacity, start))) break;
        while (candidate[0] && (candidate[lstrlenW(candidate) - 1] == L' ' || candidate[lstrlenW(candidate) - 1] == L'\t'))
            candidate[lstrlenW(candidate) - 1] = 0;
        if (validDirectoryPath(candidate)) {
            StringCchCopyW(path, pathCapacity, candidate);
            return true;
        }
    }
    return false;
}

bool alreadyThere(HWND dialog, DWORD thread, PCWSTR target) {
    if (dialogPathCache.dialog != dialog || dialogPathCache.thread != thread)
        dialogPathCache = {};
    WCHAR current[pathCapacity]{};
    if (!readCurrentDialogPath(dialog, current)) return false;
    const bool same = canonicalPathEqual(current, target);
    if (same) rememberDialogPath(dialog, thread, current);
    return same;
}

void rememberDialogPath(HWND dialog, DWORD thread, PCWSTR path) {
    dialogPathCache.dialog = dialog;
    dialogPathCache.thread = thread;
    dialogPathCache.valid = SUCCEEDED(StringCchCopyW(dialogPathCache.path, pathCapacity, path));
}

bool classicFolder(const Transfer& task, HWND edit, PCWSTR path) {
    const HWND dialog = task.dialog;
    WCHAR directory[MAX_PATH]{}, before[4096]{}, actual[4096]{};
    if (!path[0] || FAILED(StringCchCopyW(directory, MAX_PATH, path))) return false;
    if (directory[lstrlenW(directory) - 1] != L'\\' &&
        FAILED(StringCchCatW(directory, MAX_PATH, L"\\"))) return false;
    const DWORD attr = GetFileAttributesW(directory);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return false;

    // If real files are selected, IDOK could open them instead of navigating.
    const HWND list = child(GetDlgItem(dialog, lst2), WC_LISTVIEWW);
    auto safe = [&] {
        DWORD_PTR count{};
        return task.active() && classicEdit(dialog) == edit &&
               IsChild(dialog, list) && send(list, LVM_GETSELECTEDCOUNT, 0, 0, &count) && count == 0;
    };
    if (!safe() || !readText(edit, before, ARRAYSIZE(before))) return false;
    DWORD_PTR set{};
    if (!send(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(directory), &set) || !set) return false;
    bool navigated = false;
    if (safe() && readText(edit, actual, ARRAYSIZE(actual)) &&
        CompareStringOrdinal(directory, -1, actual, -1, FALSE) == CSTR_EQUAL && task.active()) {
        // Only the verified absolute directory ending in '\' is submitted.
        navigated = send(dialog, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED),
                         reinterpret_cast<LPARAM>(GetDlgItem(dialog, IDOK)));
    }
    // A different value belongs to the user. Never overwrite it.
    if (IsWindow(dialog) && classicEdit(dialog) == edit && readText(edit, actual, ARRAYSIZE(actual)) &&
        (!actual[0] || !lstrcmpW(actual, directory)))
        send(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(before));
    return navigated && IsWindow(dialog);
}
} // namespace

bool isFolderDialog(HWND window) {
    if (!isDialog(window) || !GetDlgItem(window, IDOK) || !GetDlgItem(window, IDCANCEL)) return false;
    return addressBar(window) || browseTree(window) || classicEdit(window);
}

HWND pointerRoot() {
    POINT point{};
    return GetCursorPos(&point) ? GetAncestor(WindowFromPoint(point), GA_ROOT) : nullptr;
}

bool pointerBusy() {
    return ((GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_LBUTTON) |
             GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON) |
             GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU)) & 0x8000) != 0;
}

bool Transfer::active() const {
    if (*currentGeneration != generation || GetWindowThreadProcessId(dialog, nullptr) != dialogThread ||
        !IsWindowEnabled(dialog) || !IsWindowVisible(dialog) || IsIconic(dialog)) return false;
    const HWND current = GetForegroundWindow();
    return hover ? current == explorer && !pointerBusy() && pointerRoot() == dialog : current == dialog;
}

Result navigate(const Transfer& transfer) {
    if (!transfer.active() || !isFolderDialog(transfer.dialog)) return Result::Cancelled;
    WCHAR path[pathCapacity]{};
    const FolderReadResult source = readFolder(transfer.explorer, path);
    if (source != FolderReadResult::Ok)
        return source == FolderReadResult::TabUnavailable ? Result::TabUnavailable : Result::NoFolder;
    if (!transfer.active()) return Result::Cancelled;
    if (alreadyThere(transfer.dialog, transfer.dialogThread, path)) return Result::AlreadyThere;
    Result result = Result::Cancelled;
    if (HWND bar = addressBar(transfer.dialog)) result = goToAddress(transfer, bar, path);
    else if (HWND tree = browseTree(transfer.dialog))
        result = FolderTree(transfer, tree).select(path) ? Result::Tree : Result::TreeUnavailable;
    else if (HWND edit = classicEdit(transfer.dialog))
        result = classicFolder(transfer, edit, path) ? Result::Address : Result::NoAccess;
    if ((result == Result::Address || result == Result::Tree) && transfer.active())
        rememberDialogPath(transfer.dialog, transfer.dialogThread, path);
    return result;
}

void clearNavigationCache() {
    folderCache.browser.Reset();
    folderCache.frame = nullptr;
    folderCache.tab = nullptr;
    folderCache.view = nullptr;
    folderCache.thread = 0;
    folderCache.path[0] = 0;
    dialogPathCache = {};
}


