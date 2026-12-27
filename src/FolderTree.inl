// Included inside Navigation.cpp's private namespace.
// The cache is deliberately an instance member. Tree-view handles belong to
// one control/process and must never be shared with another dialog or thread.
class FolderTree {
    using Item = DWORD_PTR;
    static constexpr UINT maxChildren = 4096;
    static constexpr UINT maxWaits = 40;
    static constexpr UINT maxCachedNodes = 256;

    struct CacheEntry {
        Item item{};
        Item parent{};
        UINT itemAccId{};
        UINT parentAccId{};
        WCHAR label[260]{};
    };

    const Transfer& request;
    HWND tree{};
    DWORD treeThread{};
    DWORD treeProcess{};
    ComPtr<IAccessible> accessible;
    std::array<CacheEntry, maxCachedNodes> cache{};
    UINT cacheCount{};
    UINT cacheCursor{};
    const ULONGLONG deadline = GetTickCount64() + 4000;

    bool active() const {
        if (GetTickCount64() >= deadline || !request.active() || !tree || !IsWindow(tree)) return false;
        if (!IsChild(request.dialog, tree) || GetAncestor(tree, GA_ROOT) != request.dialog) return false;
        DWORD process{};
        return GetWindowThreadProcessId(tree, &process) == treeThread && process == treeProcess;
    }

    DWORD_PTR query(UINT message, WPARAM w, LPARAM l) const {
        DWORD_PTR value{};
        return active() && send(tree, message, w, l, &value) ? value : 0;
    }

    Item next(UINT what, Item item = 0) const {
        return query(TVM_GETNEXTITEM, what, item);
    }

    UINT accId(Item item) const {
        return item ? static_cast<UINT>(query(TVM_MAPHTREEITEMTOACCID, item, 0)) : 0;
    }

    Item fromAccId(UINT id) const {
        return id ? query(TVM_MAPACCIDTOHTREEITEM, id, 0) : 0;
    }

    bool valid(Item item, UINT expectedAccId = 0) const {
        if (!active() || !item) return false;
        const UINT actual = accId(item);
        if (!actual || (expectedAccId && actual != expectedAccId)) return false;
        // Reverse mapping prevents a recycled HTREEITEM from being accepted.
        return fromAccId(actual) == item;
    }

    bool labelMatches(Item item, PCWSTR name) const {
        if (!valid(item)) return false;
        VARIANT id{};
        id.vt = VT_I4;
        id.lVal = static_cast<LONG>(accId(item));
        BSTR label = nullptr;
        if (FAILED(accessible->get_accName(id, &label)) || !label) return false;
        const bool equal = CompareStringOrdinal(label, -1, name, -1, TRUE) == CSTR_EQUAL;
        SysFreeString(label);
        return equal;
    }

    void remember(Item parent, Item item, PCWSTR name) {
        const UINT itemId = accId(item);
        const UINT parentId = accId(parent);
        if (!itemId || lstrlenW(name) >= ARRAYSIZE(cache[0].label)) return;
        CacheEntry& entry = cache[cacheCount < maxCachedNodes ? cacheCount++ : cacheCursor++ % maxCachedNodes];
        entry.item = item;
        entry.parent = parent;
        entry.itemAccId = itemId;
        entry.parentAccId = parentId;
        lstrcpynW(entry.label, name, ARRAYSIZE(entry.label));
    }

    Item cached(Item parent, PCWSTR name) {
        const UINT parentId = accId(parent);
        for (CacheEntry& entry : cache) {
            if (!entry.item || entry.parentAccId != parentId ||
                CompareStringOrdinal(entry.label, -1, name, -1, TRUE) != CSTR_EQUAL) continue;
            if (valid(entry.parent, entry.parentAccId) && next(TVGN_PARENT, entry.item) == parent &&
                valid(entry.item, entry.itemAccId) && labelMatches(entry.item, name)) return entry.item;
            entry = {};
        }
        return 0;
    }

    Item findChild(Item parent, PCWSTR name) {
        if (!active() || !valid(parent)) return 0;
        if (Item cachedItem = cached(parent, name)) return cachedItem;

        if (!query(TVM_GETITEMSTATE, parent, TVIS_EXPANDED) || !next(TVGN_CHILD, parent))
            query(TVM_EXPAND, TVE_EXPAND, parent);
        Item first = next(TVGN_CHILD, parent);
        for (UINT wait = 0; !first && wait < maxWaits && active(); ++wait) {
            Sleep(15);
            first = next(TVGN_CHILD, parent);
        }
        UINT scanned = 0;
        for (Item node = first; node && scanned++ < maxChildren && active(); node = next(TVGN_NEXT, node)) {
            if (!valid(node) || next(TVGN_PARENT, node) != parent) break;
            if (labelMatches(node, name)) {
                remember(parent, node, name);
                return node;
            }
        }
        return 0;
    }

    static bool nameFromId(PCIDLIST_ABSOLUTE id, PWSTR value, UINT capacity) {
        SHFILEINFOW info{};
        if (SHGetFileInfoW(reinterpret_cast<PCWSTR>(id), 0, &info, sizeof(info),
                SHGFI_PIDL | SHGFI_DISPLAYNAME) && info.szDisplayName[0] &&
            lstrlenW(info.szDisplayName) < static_cast<int>(capacity)) {
            lstrcpyW(value, info.szDisplayName);
            return true;
        }
        PWSTR name = nullptr;
        const HRESULT result = SHGetNameFromIDList(id, SIGDN_NORMALDISPLAY, &name);
        if (FAILED(result) || !name || lstrlenW(name) >= static_cast<int>(capacity)) {
            CoTaskMemFree(name);
            return false;
        }
        lstrcpyW(value, name);
        CoTaskMemFree(name);
        return true;
    }

    static bool nameFromPath(PCWSTR path, PWSTR value, UINT capacity) {
        PIDLIST_ABSOLUTE id = nullptr;
        const HRESULT result = SHParseDisplayName(path, nullptr, &id, 0, nullptr);
        const bool validPath = SUCCEEDED(result) && id && nameFromId(id, value, capacity);
        CoTaskMemFree(id);
        return validPath;
    }

    bool selectFinal(Item node) {
        if (!valid(node) || !active()) return false;
        query(TVM_ENSUREVISIBLE, 0, node);
        if (!active()) return false;
        if (next(TVGN_CARET) == node) return true;

        if (GetParent(tree) == request.dialog) {
            query(TVM_SELECTITEM, TVGN_CARET, node);
        } else {
            // The namespace host must receive the tree's own notification.
            // Select the visible predecessor and move down once.
            const Item previous = next(TVGN_PREVIOUSVISIBLE, node);
            if (!valid(previous) || next(TVGN_NEXTVISIBLE, previous) != node ||
                !query(TVM_SELECTITEM, TVGN_CARET, previous) || !active()) return false;
            query(WM_KEYDOWN, VK_DOWN, 0x01500001);
            query(WM_KEYUP, VK_DOWN, 0xc1500001);
        }
        return valid(node) && next(TVGN_CARET) == node;
    }

public:
    FolderTree(const Transfer& source, HWND target) : request(source), tree(target) {
        treeThread = GetWindowThreadProcessId(tree, &treeProcess);
    }

    bool select(PWSTR path) {
        if (!path || path[1] != L':' || path[2] != L'\\' || !active() ||
            FAILED(AccessibleObjectFromWindow(tree, static_cast<DWORD>(OBJID_CLIENT), IID_PPV_ARGS(&accessible))) ||
            !accessible) return false;

        Item node = next(TVGN_ROOT);
        if (!node) return false;
        PIDLIST_ABSOLUTE computer = nullptr;
        if (FAILED(SHGetKnownFolderIDList(FOLDERID_ComputerFolder, 0, nullptr, &computer))) return false;
        WCHAR computerName[260]{};
        const bool named = nameFromId(computer, computerName, ARRAYSIZE(computerName));
        CoTaskMemFree(computer);
        if (!named) return false;
        if (!labelMatches(node, computerName)) node = findChild(node, computerName);

        PWSTR end = path + 3;
        UINT segments = 0;
        while (node && active() && segments++ < maxChildren) {
            const WCHAR separator = *end;
            *end = 0;
            WCHAR segmentName[260]{};
            const bool segmentNamed = nameFromPath(path, segmentName, ARRAYSIZE(segmentName));
            *end = separator;
            if (!segmentNamed) return false;
            node = findChild(node, segmentName);
            if (!separator) break;
            if (separator == L'\\') ++end;
            while (*end && *end != L'\\') ++end;
        }
        return node && segments <= maxChildren && selectFinal(node);
    }
};


