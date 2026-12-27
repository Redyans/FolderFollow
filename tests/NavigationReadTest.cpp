#include <windows.h>
#include <cstdio>
#include <clocale>
#include <vector>
#include "../src/Navigation.cpp"

static BOOL CALLBACK collectFrames(HWND window, LPARAM data) {
    if (isExplorer(window) && IsWindowVisible(window))
        reinterpret_cast<std::vector<HWND>*>(data)->push_back(window);
    return TRUE;
}

int wmain(int argc, wchar_t** argv) {
    std::setlocale(LC_ALL, ".UTF8");
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return 2;
    if (argc == 2 && !lstrcmpW(argv[1], L"--all")) {
        std::vector<HWND> frames;
        EnumWindows(collectFrames, reinterpret_cast<LPARAM>(&frames));
        UINT success = 0, unavailable = 0;
        for (HWND window : frames) {
            WCHAR name[260]{}, path[32768]{};
            UINT tabCount = 0;
            const TabSelectionResult selection = selectedTabName(window, name, ARRAYSIZE(name), &tabCount);
            const FolderReadResult result = readFolder(window, path);
            std::wprintf(L"frame=%p UIA=%u tabs=%u selected=%ls result=%u path=%ls\n", window,
                static_cast<unsigned>(selection), tabCount, name, static_cast<unsigned>(result), path);
            result == FolderReadResult::Ok ? ++success : ++unavailable;
        }
        clearNavigationCache();
        CoUninitialize();
        std::wprintf(L"Read-only frames=%zu readable=%u unavailable=%u\n", frames.size(), success, unavailable);
        return frames.empty() ? 3 : 0;
    }
    HWND frame = GetForegroundWindow();
    if (!isExplorer(frame)) {
        std::puts("SKIP: foreground window is not Explorer. Run this probe while the target Explorer window is active.");
        CoUninitialize();
        return 0;
    }
    WCHAR title[256]{}, path[32768]{};
    GetWindowTextW(frame, title, ARRAYSIZE(title));
    const FolderReadResult result = readFolder(frame, path);
    std::wprintf(L"foreground frame=%p result=%u title=%ls path=%ls\n", frame,
                 static_cast<unsigned>(result), title, path);
    clearNavigationCache();
    CoUninitialize();
    return result == FolderReadResult::Ok ? 0 : 1;
}
