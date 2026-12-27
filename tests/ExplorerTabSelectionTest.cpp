#include <windows.h>
#include <cstdio>
#include "../src/Navigation.cpp"

int wmain() {
    BrowserCandidate tabs[2]{};
    tabs[0].tab = reinterpret_cast<HWND>(1);
    lstrcpyW(tabs[0].displayName, L"dist");
    tabs[1].tab = reinterpret_cast<HWND>(2);
    lstrcpyW(tabs[1].displayName, L"共享包体");

    if (resolveActiveCandidate(tabs, 2, TabSelectionResult::Selected, L"共享包体", nullptr, false) != 1 ||
        resolveActiveCandidate(tabs, 2, TabSelectionResult::Selected, L"dist", nullptr, false) != 0 ||
        resolveActiveCandidate(tabs, 2, TabSelectionResult::Unavailable, nullptr, tabs[1].tab, false) != 1 ||
        resolveActiveCandidate(tabs, 2, TabSelectionResult::Unavailable, nullptr, nullptr, false) != -1) return 1;

    // A UIA name that cannot be mapped must not fall through to focused-tab
    // selection, since the UIA result is authoritative for this frame.
    if (resolveActiveCandidate(tabs, 2, TabSelectionResult::Selected, L"missing", tabs[0].tab, false) != -1) return 2;

    lstrcpyW(tabs[1].displayName, L"dist");
    if (resolveActiveCandidate(tabs, 2, TabSelectionResult::Selected, L"dist", tabs[0].tab, false) != -1) return 3;
    if (resolveActiveCandidate(tabs, 2, TabSelectionResult::Unavailable, nullptr, tabs[0].tab, false) != 0) return 4;
    if (resolveActiveCandidate(tabs, 2, TabSelectionResult::Unavailable, nullptr, nullptr, false) != -1) return 5;
    if (resolveActiveCandidate(tabs, 1, TabSelectionResult::Unavailable, nullptr, nullptr, false) != -1) return 6;
    if (resolveActiveCandidate(tabs, 1, TabSelectionResult::Unavailable, nullptr, nullptr, true) != 0) return 7;
    if (resolveActiveCandidate(tabs, 2, TabSelectionResult::Ambiguous, nullptr, tabs[0].tab, false) != -1) return 8;
    std::puts("PASS UIA selection, mismatch rejection, focus fallback, single-tab gating and ambiguity rejection");
    return 0;
}
