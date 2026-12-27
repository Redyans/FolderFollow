#include <windows.h>
#include <shellapi.h>
#include <winver.h>
#include <strsafe.h>
#include <cstdio>
#include <vector>

#pragma pack(push, 1)
struct GroupIconHeader { WORD reserved, type, count; };
struct GroupIconEntry {
    BYTE width, height, colors, reserved;
    WORD planes, bits;
    DWORD bytes;
    WORD resource;
};
#pragma pack(pop)

static BOOL CALLBACK countGroupIcon(HMODULE, LPCWSTR, LPWSTR, LONG_PTR value) {
    ++*reinterpret_cast<int*>(value);
    return TRUE;
}

static bool stringValue(const std::vector<BYTE>& data, PCWSTR key, PCWSTR expected) {
    WCHAR query[128]{};
    if (FAILED(StringCchPrintfW(query, ARRAYSIZE(query), L"\\StringFileInfo\\040904b0\\%s", key))) return false;
    void* value{};
    UINT length{};
    return VerQueryValueW(data.data(), query, &value, &length) && value &&
           CompareStringOrdinal(static_cast<PCWSTR>(value), -1, expected, -1, FALSE) == CSTR_EQUAL;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    DWORD ignored{};
    const DWORD size = GetFileVersionInfoSizeW(argv[1], &ignored);
    if (!size) return 3;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(argv[1], 0, size, data.data())) return 4;
    VS_FIXEDFILEINFO* fixed{};
    UINT fixedLength{};
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&fixed), &fixedLength) ||
        fixedLength < sizeof(*fixed) || HIWORD(fixed->dwFileVersionMS) != 1 ||
        LOWORD(fixed->dwFileVersionMS) != 2 || HIWORD(fixed->dwFileVersionLS) != 2 ||
        LOWORD(fixed->dwFileVersionLS) != 0) return 5;
    if (!stringValue(data, L"ProductName", L"FolderFollow") ||
        !stringValue(data, L"FileDescription", L"FolderFollow") ||
        !stringValue(data, L"FileVersion", L"1.2.2") ||
        !stringValue(data, L"ProductVersion", L"1.2.2") ||
        !stringValue(data, L"OriginalFilename", L"FolderFollow.exe")) return 6;

    HICON largeIcon{}, smallIcon{};
    const UINT extracted = ExtractIconExW(argv[1], 0, &largeIcon, &smallIcon, 1);
    if (!extracted || !largeIcon || !smallIcon) {
        std::printf("ExtractIconEx count=%u large=%p small=%p\n", extracted, largeIcon, smallIcon);
        if (largeIcon) DestroyIcon(largeIcon);
        if (smallIcon) DestroyIcon(smallIcon);
        return 7;
    }
    DestroyIcon(largeIcon); DestroyIcon(smallIcon);
    HMODULE image = LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!image) return 8;
    int groups = 0;
    EnumResourceNamesW(image, RT_GROUP_ICON, countGroupIcon, reinterpret_cast<LONG_PTR>(&groups));
    bool valid = groups >= 2;
    for (WORD resourceId : {WORD{101}, WORD{102}}) {
        HRSRC resource = FindResourceW(image, MAKEINTRESOURCEW(resourceId), RT_GROUP_ICON);
        HGLOBAL loaded = resource ? LoadResource(image, resource) : nullptr;
        const auto* header = loaded ? static_cast<const GroupIconHeader*>(LockResource(loaded)) : nullptr;
        bool has16 = false, has20 = false, has24 = false, has32 = false, has40 = false;
        bool has48 = false, has64 = false, has128 = false, has256 = false;
        if (header && header->count >= 9) {
            const auto* entries = reinterpret_cast<const GroupIconEntry*>(header + 1);
            for (WORD i = 0; i < header->count; ++i) {
                const UINT width = entries[i].width ? entries[i].width : 256;
                const UINT height = entries[i].height ? entries[i].height : 256;
                if (width != height) continue;
                switch (width) {
                case 16: has16 = true; break;
                case 20: has20 = true; break;
                case 24: has24 = true; break;
                case 32: has32 = true; break;
                case 40: has40 = true; break;
                case 48: has48 = true; break;
                case 64: has64 = true; break;
                case 128: has128 = true; break;
                case 256: has256 = true; break;
                }
            }
        }
        const bool allSizes = has16 && has20 && has24 && has32 && has40 && has48 &&
                              has64 && has128 && has256;
        std::wprintf(L"icon resource=%u images=%u requiredSizes=%ls\n", resourceId,
                     header ? header->count : 0, allSizes ? L"PASS" : L"FAIL");
        valid = valid && allSizes;
    }
    FreeLibrary(image);
    if (!valid) return 9;
    std::wprintf(L"PASS version resources 1.2.2 and %d embedded icon groups with 9 sizes\n", groups);
    return 0;
}
