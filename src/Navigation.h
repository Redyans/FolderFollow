#pragma once

#include <windows.h>
#include <atomic>

enum class Result : UINT {
    Ready, Paused, Address, Tree, NoFolder, NoAccess, TreeUnavailable, HoverUnavailable,
    AlreadyThere, TabUnavailable, Cancelled
};

struct Transfer {
    HWND explorer;
    HWND dialog;
    DWORD dialogThread;
    LONG generation;
    const std::atomic<LONG>* currentGeneration;

    bool hover = false;

    bool active() const;
};

bool isExplorer(HWND window);
bool isDialog(HWND window);
bool isFolderDialog(HWND window);
HWND pointerRoot();
bool pointerBusy();
Result navigate(const Transfer& transfer);
void clearNavigationCache();
