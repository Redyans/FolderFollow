#include "Startup.h"
#include <windows.h>

namespace startup {
namespace {
constexpr WCHAR runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr WCHAR valueName[] = L"FolderFollow";

// Windows limits a Run command line to 260 characters, including both quotes.
using Command = WCHAR[261];

bool makeCommand(Command& command) {
    constexpr DWORD capacity = ARRAYSIZE(command) - 2;
    const DWORD length = GetModuleFileNameW(nullptr, command + 1, capacity);
    if (!length || length >= capacity) return false;
    command[0] = command[length + 1] = L'"';
    command[length + 2] = L'\0';
    return true;
}

bool missing(LSTATUS status) {
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}
} // namespace

State read() {
    Command stored{};
    DWORD bytes = sizeof(stored);
    const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, runKey, valueName,
        RRF_RT_REG_SZ | RRF_NOEXPAND, nullptr, stored, &bytes);
    if (missing(status)) return State::Off;
    if (status != ERROR_SUCCESS || !stored[0] ||
        bytes != (lstrlenW(stored) + 1) * sizeof(WCHAR)) return State::Error;
    Command current{};
    if (!makeCommand(current)) return State::Error;
    const int comparison = CompareStringOrdinal(stored, -1, current, -1, TRUE);
    if (!comparison) return State::Error;
    return comparison == CSTR_EQUAL ? State::On : State::Moved;
}

bool set(bool enabled) {
    if (!enabled) {
        const LSTATUS status = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, valueName);
        return status == ERROR_SUCCESS || missing(status);
    }
    Command command{};
    if (!makeCommand(command)) return false;
    const DWORD bytes = static_cast<DWORD>((lstrlenW(command) + 1) * sizeof(WCHAR));
    return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, valueName, REG_SZ, command, bytes) == ERROR_SUCCESS;
}
} // namespace startup
