// Feed the real tray controller simulated input and time. No desktop hooks,
// real Explorer queries, timers, process launches or registry access.
#include <windows.h>
#include <cassert>
#include <cstdio>
#include "../src/Navigation.h"

static HWND const frame = reinterpret_cast<HWND>(1);
static HWND const testDialog = reinterpret_cast<HWND>(2);
static HWND const unrelated = reinterpret_cast<HWND>(3);
static HWND const otherFrame = reinterpret_cast<HWND>(4);
static HWND top = frame, under = frame;
static bool busy;
static ULONGLONG nowMs;
static unsigned rootChecks, busyChecks, setCount[3], timeout[3];
static HWND WINAPI foreground() { return top; }
static DWORD WINAPI identity(HWND, LPDWORD) { return 42; }
static BOOL WINAPI stopTimer(HWND, UINT_PTR id) { timeout[id] = 0; return TRUE; }
static UINT_PTR WINAPI armTimer(HWND, UINT_PTR id, UINT ms, TIMERPROC) {
    ++setCount[id];
    timeout[id] = ms;
    return id;
}
static ULONGLONG WINAPI mockNow() { return nowMs; }
static BOOL WINAPI watch(PCRAWINPUTDEVICE, UINT, UINT) { return TRUE; }
static SHORT WINAPI keys(int) { return busy ? SHORT(-32768) : SHORT(0); }
void clearNavigationCache();
#define RegisterRawInputDevices watch
#define GetForegroundWindow foreground
#define GetWindowThreadProcessId identity
#define GetAsyncKeyState keys
#define GetTickCount64 mockNow
#define SetTimer armTimer
#define KillTimer stopTimer
#include "../src/FolderFollow.cpp"

bool isExplorer(HWND h) { return h == frame || h == otherFrame; }
bool isDialog(HWND h) { return h == testDialog || h == unrelated; }
bool isFolderDialog(HWND h) { return h == testDialog; }
HWND pointerRoot() { ++rootChecks; return under; }
bool pointerBusy() { ++busyChecks; return busy; }
bool Transfer::active() const { return false; }
Result navigate(const Transfer&) { assert(false); return Result::Cancelled; }
void clearNavigationCache() {}

static void fire(UINT_PTR id, UINT ms) {
    nowMs += ms;
    procedure(nullptr, WM_TIMER, id, 0);
}

static void moveTo(HWND window) {
    under = window;
    pointerMoved();
    fire(sampleTimer, sampleMs);
}

static void activate(HWND window) {
    top = window;
    onForeground(nullptr, EVENT_SYSTEM_FOREGROUND, window, OBJID_WINDOW, 0, 0, 0);
}

static bool gotTask() { return WaitForSingleObject(wake, 0) == WAIT_OBJECT_0; }

int main() {
    worker = reinterpret_cast<HANDLE>(1); // No worker is started.
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    assert(wake);
    remember(testDialog, 42);
    remember(unrelated, 42);
    activate(frame);
    assert(watching && source == frame);
    // Repeated activation of the same Explorer frame (including a tab click)
    // must retain the source handle instead of clearing it.
    activate(frame);
    assert(watching && source == frame);
    // Only one query on the trailing edge, including the final landing point.
    for (int i = 0; i < 8000; ++i) pointerMoved();
    under = testDialog;
    pointerMoved();
    assert(rootChecks == 0 && setCount[sampleTimer] == 1 && busyChecks > 0);
    fire(sampleTimer, sampleMs);
    assert(rootChecks == 1 && timerPending && timeout[hoverTimer] == 130);
    for (int i = 0; i < 7; ++i) {
        for (int n = 0; n < 128; ++n) pointerMoved();
        fire(sampleTimer, sampleMs);
    }
    assert(rootChecks == 8 && setCount[hoverTimer] == 1);
    fire(hoverTimer, 17); // Early timer from an old dwell.
    assert(timerPending && !gotTask());
    fire(hoverTimer, 1);
    assert(!timerPending && gotTask() && latest.hover && latest.dialog == testDialog && latest.explorer == frame);
    moveTo(testDialog);
    assert(!samplePending && !timerPending && !gotTask());
    // Clicking or switching tabs within the foreground frame must allow
    // a new hover, even without an EVENT_SYSTEM_FOREGROUND in between.
    moveTo(frame);
    moveTo(testDialog);
    assert(timerPending);
    fire(hoverTimer, dwellMs);
    assert(gotTask() && latest.explorer == frame);
    moveTo(unrelated);
    assert(!timerPending);
    moveTo(testDialog);
    assert(timerPending);
    moveTo(frame);
    assert(!timerPending);
    // A modifier or drag at entry, while dwelling, or just before the final
    // hit test must block the transfer, even when released before the sample.
    under = testDialog;
    busy = true;
    pointerMoved();
    busy = false;
    fire(sampleTimer, sampleMs);
    moveTo(testDialog);
    assert(!timerPending);
    moveTo(frame);
    moveTo(testDialog);
    busy = true;
    moveTo(testDialog);
    assert(!timerPending);
    busy = false;
    moveTo(frame);
    moveTo(testDialog);
    busy = true;
    pointerMoved();
    busy = false;
    fire(hoverTimer, dwellMs);
    assert(!gotTask());
    fire(sampleTimer, sampleMs);
    moveTo(frame);
    moveTo(testDialog);
    top = unrelated;
    fire(hoverTimer, dwellMs);
    assert(!timerPending && !gotTask());
    activate(frame);
    moveTo(testDialog);
    pointerMoved();
    assert(timerPending && samplePending);
    activate(otherFrame);
    assert(!timerPending && !samplePending);
    fire(hoverTimer, dwellMs);
    fire(sampleTimer, sampleMs);
    assert(!gotTask());
    moveTo(testDialog);
    fire(hoverTimer, dwellMs);
    assert(gotTask() && latest.explorer == otherFrame);
    activate(testDialog);
    assert(gotTask() && !latest.hover && latest.explorer == otherFrame && !watching);
    activate(frame);
    busy = true;
    activate(testDialog);
    assert(!gotTask());
    busy = false;
    activate(frame);
    paused = true;
    moveTo(testDialog);
    assert(!timerPending && !samplePending);
    paused = false;
    hoverEnabled = false;
    moveTo(testDialog);
    assert(!timerPending && !samplePending);
    CloseHandle(wake);
    puts("PASS hover coalescing, final position, dwell, drag/Shift, focus, same frame, pause");
}
