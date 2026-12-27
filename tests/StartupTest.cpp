// Build this file alone. The code under test can access only an in-memory Run entry.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace mock {
std::wstring path = L"G:\\中文 空格\\FolderFollow.exe";
std::wstring registered;
bool denied = false;
bool exists = false;
unsigned writes = 0;
unsigned checks = 0;

void check(bool pass, int line) {
    if (!pass) {
        std::printf("FAILED line %d\n", line);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(condition) mock::check((condition), __LINE__)

void verify(HKEY root, PCWSTR key, PCWSTR name) {
    CHECK(root == HKEY_CURRENT_USER);
    CHECK(!lstrcmpW(key, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"));
    CHECK(!lstrcmpW(name, L"FolderFollow"));
}

DWORD module(HMODULE, PWSTR buffer, DWORD capacity) {
    if (path.size() >= capacity) return capacity;
    lstrcpynW(buffer, path.c_str(), static_cast<int>(capacity));
    return static_cast<DWORD>(path.size());
}

LSTATUS get(HKEY root, PCWSTR key, PCWSTR name, DWORD flags, DWORD*, void* data, DWORD* bytes) {
    verify(root, key, name);
    CHECK(flags == (RRF_RT_REG_SZ | RRF_NOEXPAND));
    if (denied) return ERROR_ACCESS_DENIED;
    if (!exists) return ERROR_FILE_NOT_FOUND;
    const DWORD length = static_cast<DWORD>((registered.size() + 1) * sizeof(WCHAR));
    if (*bytes < length) return ERROR_MORE_DATA;
    *bytes = length;
    CopyMemory(data, registered.c_str(), length);
    return ERROR_SUCCESS;
}

LSTATUS put(HKEY root, PCWSTR key, PCWSTR name, DWORD type, const void* data, DWORD bytes) {
    verify(root, key, name);
    if (denied) return ERROR_ACCESS_DENIED;
    CHECK(type == REG_SZ);
    registered = static_cast<PCWSTR>(data);
    CHECK(bytes == (registered.size() + 1) * sizeof(WCHAR));
    exists = true;
    ++writes;
    return ERROR_SUCCESS;
}

LSTATUS erase(HKEY root, PCWSTR key, PCWSTR name) {
    verify(root, key, name);
    if (denied) return ERROR_ACCESS_DENIED;
    if (!exists) return ERROR_PATH_NOT_FOUND;
    exists = false;
    ++writes;
    return ERROR_SUCCESS;
}
} // namespace mock

#define GetModuleFileNameW mock::module
#define RegGetValueW mock::get
#define RegSetKeyValueW mock::put
#define RegDeleteKeyValueW mock::erase
#include "../src/Startup.cpp"

int main() {
    using startup::State;
    CHECK(startup::read() == State::Off && mock::writes == 0);
    CHECK(startup::set(false) && mock::writes == 0);
    CHECK(startup::set(true));
    CHECK(mock::registered == L"\"G:\\中文 空格\\FolderFollow.exe\"");
    CHECK(startup::read() == State::On);
    mock::path[0] = L'g';
    CHECK(startup::read() == State::On);
    mock::path = L"D:\\新位置\\FolderFollow.exe";
    CHECK(startup::read() == State::Moved && mock::writes == 1);
    CHECK(startup::set(true) && startup::read() == State::On);
    mock::denied = true;
    CHECK(startup::read() == State::Error && !startup::set(true) && !startup::set(false));
    mock::denied = false;
    CHECK(mock::writes == 2 && startup::read() == State::On);
    mock::registered.push_back(L'\0');
    mock::registered.push_back(L'x');
    CHECK(startup::read() == State::Error);
    mock::path.assign(258, L'x');
    CHECK(startup::set(true) && startup::read() == State::On);
    mock::path.push_back(L'x');
    CHECK(!startup::set(true) && mock::writes == 3);
    CHECK(startup::read() == State::Error);
    mock::path.clear();
    CHECK(!startup::set(true) && startup::read() == State::Error);
    CHECK(startup::set(false) && startup::read() == State::Off);
    std::printf("%u checks passed (mock registry)\n", mock::checks);
}
