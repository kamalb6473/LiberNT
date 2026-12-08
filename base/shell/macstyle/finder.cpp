/*
 * LiberNT Finder: a native Win32 file browser for the macOS-inspired shell.
 * Built on the existing NT and Win32 infrastructure; it does not replace
 * the file system or the desktop window manager.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <strsafe.h>
#include <wchar.h>
#include <shlobj.h>
#include <commctrl.h>
#include <windowsx.h>

namespace
{
    const wchar_t WINDOW_CLASS[] = L"LiberNTFinderWindow";
    const int TITLEBAR_HEIGHT = 42;
    const int PATH_ID = 1001;
    const int GO_ID = 1002;
    const int LIST_ID = 1003;
    const int STATUS_ID = 1004;
    const int HOME_ID = 1010;
    const int DESKTOP_ID = 1011;
    const int DOCUMENTS_ID = 1012;
    const int DOWNLOADS_ID = 1013;
    const int UP_ID = 1014;
    const int REFRESH_ID = 1015;
    const int BACK_ID = 1016;
    const int FORWARD_ID = 1017;
    const int SEARCH_ID = 1018;
    const int ICON_VIEW_ID = 1019;
    const int LIST_VIEW_ID = 1020;
    const UINT IDM_OPEN = 2001;
    const UINT IDM_COPY_PATH = 2002;
    const UINT IDM_DELETE = 2003;
    const UINT IDM_RENAME = 2004;
    const UINT IDM_COPY_FILES = 2005;
    const UINT IDM_CUT_FILES = 2006;
    const UINT IDM_PASTE_FILES = 2007;
    const UINT IDM_NEW_FOLDER = 2008;

    struct FinderItemData
    {
        DWORD attributes;
        ULONGLONG size;
        FILETIME modified;
        wchar_t typeName[80];
        wchar_t name[1];
    };
    int g_sortColumn = 0;
    bool g_sortAscending = true;
    bool g_showHiddenFiles = false;
    HFONT g_uiFont;
    HBRUSH g_sidebarBrush;
    HBRUSH g_editBrush;
    HBRUSH g_listBrush;
    HBRUSH g_sidebarActiveBrush;
    int g_activeSidebar = -1;
    void SetFinderView(int view)
    {
        if (!g_fileList) return;
        ListView_SetView(g_fileList, view);
        SendMessageW(g_iconViewButton, BM_SETCHECK,
                     view == LV_VIEW_ICON ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_listViewButton, BM_SETCHECK,
                     view == LV_VIEW_DETAILS ? BST_CHECKED : BST_UNCHECKED, 0);
        if (view == LV_VIEW_ICON)
        {
            ListView_SetIconSpacing(g_fileList, 112, 104);
            ListView_Arrange(g_fileList, LVA_DEFAULT);
        }
    }


    HWND g_window;
    HWND g_pathEdit;
    HWND g_fileList;
    HWND g_emptyStateText;
    HWND g_statusText;
    HIMAGELIST g_systemImages;
    HWND g_sidebar[4];
    HWND g_upButton;
    HWND g_refreshButton;
    HWND g_backButton;
    HWND g_forwardButton;
    HWND g_searchEdit;
    HWND g_iconViewButton;
    HWND g_listViewButton;
    HIMAGELIST g_largeSystemImages;
    wchar_t g_searchText[260];
    wchar_t g_path[32768];
    wchar_t g_history[64][32768];
    int g_historyCount = 0;
    int g_historyIndex = -1;


    bool MatchesSearch(const wchar_t* name)
    {
        if (!g_searchText[0]) return true;
        const int nameLength = lstrlenW(name);
        const int searchLength = lstrlenW(g_searchText);
        if (searchLength > nameLength) return false;
        for (int i = 0; i <= nameLength - searchLength; ++i)
            if (CompareStringOrdinal(name + i, searchLength,
                                     g_searchText, searchLength, TRUE) == CSTR_EQUAL)
                return true;
        return false;
    }

    void SetCurrentPath(const wchar_t* path)
    {
        if (!path || !*path)
            return;

        wchar_t fullPath[32768];
        DWORD length = GetFullPathNameW(path, ARRAYSIZE(fullPath), fullPath, nullptr);
        if (!length || length >= ARRAYSIZE(fullPath))
            return;

        DWORD attributes = GetFileAttributesW(fullPath);
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            !(attributes & FILE_ATTRIBUTE_DIRECTORY))
            return;

        StringCchCopyW(g_path, ARRAYSIZE(g_path), fullPath);
        g_activeSidebar = -1;
        SetWindowTextW(g_pathEdit, g_path);
    }

    void UpdateStatusText()
    {
        if (!g_statusText || !g_fileList) return;
        int itemCount = ListView_GetItemCount(g_fileList);
        if (g_path[0])
        {
            for (int row = 0; row < ListView_GetItemCount(g_fileList); ++row)
            {
                wchar_t name[8] = {};
                ListView_GetItemText(g_fileList, row, 0, name, ARRAYSIZE(name));
                if (!lstrcmpW(name, L"..")) { --itemCount; break; }
            }
        }
        int selectedCount = 0;
        for (int row = ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED);
             row >= 0; row = ListView_GetNextItem(g_fileList, row, LVNI_SELECTED))
            ++selectedCount;

        if (g_emptyStateText)
        {
            if (itemCount == 0)
            {
                const wchar_t* message = !g_path[0] ? L"No drives available" :
                    (g_searchText[0] ? L"No items match your search" : L"This folder is empty");
                SetWindowTextW(g_emptyStateText, message);
                ShowWindow(g_emptyStateText, SW_SHOW);
            }
            else
                ShowWindow(g_emptyStateText, SW_HIDE);
        }

        wchar_t status[160] = {};
        if (selectedCount && g_showHiddenFiles)
            StringCchPrintfW(status, ARRAYSIZE(status),
                             L"%d items     %d selected     Hidden files shown",
                             itemCount, selectedCount);
        else if (selectedCount)
            StringCchPrintfW(status, ARRAYSIZE(status), L"%d items     %d selected",
                             itemCount, selectedCount);
        else if (g_showHiddenFiles)
            StringCchPrintfW(status, ARRAYSIZE(status),
                             L"%d items     Hidden files shown", itemCount);
        else
            StringCchPrintfW(status, ARRAYSIZE(status), L"%d items", itemCount);
        SetWindowTextW(g_statusText, status);
    }

    void ClearListItems()
    {
        for (int i = 0; i < ListView_GetItemCount(g_fileList); ++i)
        {
            LVITEMW item = {};
            item.iItem = i;
            item.mask = LVIF_PARAM;
            if (ListView_GetItem(g_fileList, &item) && item.lParam)
                HeapFree(GetProcessHeap(), 0, reinterpret_cast<void*>(item.lParam));
        }
        ListView_DeleteAllItems(g_fileList);
    }

    int CALLBACK CompareFinderItems(LPARAM leftValue, LPARAM rightValue, LPARAM)
    {
        const FinderItemData* left = reinterpret_cast<const FinderItemData*>(leftValue);
        const FinderItemData* right = reinterpret_cast<const FinderItemData*>(rightValue);
        if (!left || !right) return 0;
        int result = 0;
        const bool leftDirectory = (left->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const bool rightDirectory = (right->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        // Keep the synthetic parent entry first, then folders before files,
        // independently of the selected sort direction.
        const bool leftParent = lstrcmpW(left->name, L"..") == 0;
        const bool rightParent = lstrcmpW(right->name, L"..") == 0;
        if (leftParent != rightParent)
            return leftParent ? -1 : 1;
        if (leftDirectory != rightDirectory)
            return leftDirectory ? -1 : 1;

        if (g_sortColumn == 0)
            result = lstrcmpiW(left->name, right->name);
        else if (g_sortColumn == 1)
            result = CompareStringOrdinal(left->typeName, -1,
                                          right->typeName, -1, TRUE) - CSTR_EQUAL;
        else if (g_sortColumn == 2)
            result = left->size < right->size ? -1 : left->size > right->size ? 1 : 0;
        else
            result = CompareFileTime(&left->modified, &right->modified);
        return g_sortAscending ? result : -result;
    }

    void UpdateSortHeader()
    {
        if (!g_fileList) return;
        HWND header = ListView_GetHeader(g_fileList);
        if (!header) return;
        const int columnCount = Header_GetItemCount(header);
        for (int index = 0; index < columnCount; ++index)
        {
            HDITEMW item = {};
            item.mask = HDI_FORMAT;
            if (!Header_GetItem(header, index, &item)) continue;
            item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
            if (index == g_sortColumn)
                item.fmt |= g_sortAscending ? HDF_SORTUP : HDF_SORTDOWN;
            Header_SetItem(header, index, &item);
        }
    }

    void SortList(int column)
    {
        if (g_sortColumn == column) g_sortAscending = !g_sortAscending;
        else { g_sortColumn = column; g_sortAscending = true; }
        ListView_SortItems(g_fileList, CompareFinderItems, 0);
        UpdateSortHeader();
    }

    void ApplyCurrentSort()
    {
        if (!g_fileList) return;
        ListView_SortItems(g_fileList, CompareFinderItems, 0);
        UpdateSortHeader();
    }

    void FormatFileSize(ULONGLONG bytes, wchar_t* text, size_t textCount)
    {
        static const wchar_t* units[] = { L"bytes", L"KB", L"MB", L"GB", L"TB" };
        if (bytes < 1024)
        {
            StringCchPrintfW(text, textCount, L"%I64u bytes", bytes);
            return;
        }

        double value = static_cast<double>(bytes);
        int unit = 0;
        do
        {
            value /= 1024.0;
            ++unit;
        } while (value >= 1024.0 && unit < 4);
        StringCchPrintfW(text, textCount, L"%.1f %s", value, units[unit]);
    }

    void AddListItem(const wchar_t* name, DWORD attributes, const wchar_t* fullPath, ULONGLONG size, const FILETIME& modified)
    {
        SHFILEINFOW info = {};
        UINT flags = SHGFI_SYSICONINDEX | SHGFI_SMALLICON;
        int imageIndex = 0;
        if (SHGetFileInfoW(fullPath, attributes, &info, sizeof(info),
                           flags | SHGFI_TYPENAME))
            imageIndex = info.iIcon;

        const size_t nameBytes = (lstrlenW(name) + 1) * sizeof(wchar_t);
        FinderItemData* data = static_cast<FinderItemData*>(HeapAlloc(
            GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(FinderItemData) + nameBytes));
        if (!data) return;
        data->attributes = attributes;
        data->size = size;
        data->modified = modified;
        StringCchCopyW(data->typeName, ARRAYSIZE(data->typeName),
                       info.szTypeName[0] ? info.szTypeName :
                       ((attributes & FILE_ATTRIBUTE_DIRECTORY) ? L"Folder" : L"File"));
        StringCchCopyW(data->name, nameBytes / sizeof(wchar_t), name);

        LVITEMW item = {};
        item.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        item.iItem = ListView_GetItemCount(g_fileList);
        item.iImage = imageIndex;
        item.lParam = reinterpret_cast<LPARAM>(data);
        item.pszText = const_cast<LPWSTR>(name);
        int row = ListView_InsertItem(g_fileList, &item);
        if (row >= 0)
        {
            ListView_SetItemText(g_fileList, row, 1, data->typeName);
            wchar_t sizeText[48] = L"";
            if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
                FormatFileSize(size, sizeText, ARRAYSIZE(sizeText));
            ListView_SetItemText(g_fileList, row, 2, sizeText);
            SYSTEMTIME utc = {}, local = {};
            wchar_t dateText[64] = L"";
            if ((modified.dwLowDateTime || modified.dwHighDateTime) &&
                FileTimeToSystemTime(&modified, &utc) &&
                SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
                GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &local,
                               nullptr, dateText, ARRAYSIZE(dateText));
            ListView_SetItemText(g_fileList, row, 3, dateText);
        }
        else
            HeapFree(GetProcessHeap(), 0, data);
    }

    void PopulateList()
    {
        ClearListItems();
        if (!g_path[0])
        {
            const DWORD drives = GetLogicalDrives();
            for (wchar_t letter = L'A'; letter <= L'Z'; ++letter)
            {
                if (!(drives & (1u << (letter - L'A'))))
                    continue;
                wchar_t drive[] = L"X:\\";
                drive[0] = letter;
                if (MatchesSearch(drive))
                {
                    FILETIME empty = {};
                    AddListItem(drive, FILE_ATTRIBUTE_DIRECTORY, drive, 0, empty);
                }
            }
            ApplyCurrentSort();
            UpdateStatusText();
            return;
        }

        { FILETIME empty = {}; AddListItem(L"..", FILE_ATTRIBUTE_DIRECTORY, g_path, 0, empty); }
        wchar_t pattern[32768];
        if (FAILED(StringCchPrintfW(pattern, ARRAYSIZE(pattern), L"%s\\*",
                                     g_path)))
        {
            UpdateStatusText();
            return;
        }

        WIN32_FIND_DATAW data = {};
        HANDLE search = FindFirstFileW(pattern, &data);
        if (search == INVALID_HANDLE_VALUE)
        {
            ApplyCurrentSort();
            UpdateStatusText();
            return;
        }

        do
        {
            if (!lstrcmpW(data.cFileName, L".") ||
                !lstrcmpW(data.cFileName, L".."))
                continue;

            const bool hidden = (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0 ||
                                data.cFileName[0] == L'.';
            if ((hidden && !g_showHiddenFiles) ||
                !MatchesSearch(data.cFileName))
                continue;
            wchar_t fullPath[32768];
            if (FAILED(StringCchPrintfW(fullPath, ARRAYSIZE(fullPath),
                                         L"%s\\%s", g_path, data.cFileName)))
                continue;
            ULONGLONG size = (static_cast<ULONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
            AddListItem(data.cFileName, data.dwFileAttributes, fullPath, size, data.ftLastWriteTime);
        } while (FindNextFileW(search, &data));
        FindClose(search);
        ApplyCurrentSort();
        UpdateStatusText();
    }

    void RecordNavigation()
    {
        if (g_historyIndex >= 0 && g_historyIndex < g_historyCount &&
            lstrcmpiW(g_history[g_historyIndex], g_path) == 0)
            return;
        if (g_historyIndex + 1 < g_historyCount)
            g_historyCount = g_historyIndex + 1;
        if (g_historyCount == 64) {
            for (int i = 1; i < 64; ++i)
                StringCchCopyW(g_history[i - 1], ARRAYSIZE(g_history[i - 1]), g_history[i]);
            --g_historyCount;
        }
        StringCchCopyW(g_history[g_historyCount], ARRAYSIZE(g_history[0]), g_path);
        g_historyIndex = g_historyCount++;
    }

    void NavigateHistory(int direction)
    {
        int next = g_historyIndex + direction;
        if (next < 0 || next >= g_historyCount) return;
        g_historyIndex = next;
        SetCurrentPath(g_history[g_historyIndex]);
        SetWindowTextW(g_pathEdit, g_path);
        PopulateList();
    }

    void NavigateUp()
    {
        if (!g_path[0])
            return;

        wchar_t* slash = wcsrchr(g_path, L'\\');
        if (!slash)
            g_path[0] = L'\0';
        else if (slash == g_path + 2 && g_path[1] == L':')
        {
            if (slash[1] == L'\0')
                g_path[0] = L'\0';
            else
                slash[1] = L'\0';
        }
        else if (slash == g_path)
            g_path[1] = L'\0';
        else
            *slash = L'\0';

        RecordNavigation();
        SetWindowTextW(g_pathEdit, g_path);
        PopulateList();
    }

    void NavigateToSelection()
    {
        int selected = ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED);
        if (selected < 0)
            return;

        wchar_t name[32768];
        LVITEMW item = {};
        item.iItem = selected;
        item.iSubItem = 0;
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.pszText = name;
        item.cchTextMax = ARRAYSIZE(name);
        if (!ListView_GetItem(g_fileList, &item))
            return;

        FinderItemData* selectedData = reinterpret_cast<FinderItemData*>(item.lParam);
        DWORD attributes = selectedData ? selectedData->attributes : 0;
        if (!lstrcmpW(name, L".."))
        {
            NavigateUp();
            return;
        }

        if (!g_path[0] && lstrlenW(name) == 3 && name[1] == L':')
        {
            SetCurrentPath(name);
            RecordNavigation();
            PopulateList();
            return;
        }

        wchar_t target[32768];
        if (FAILED(StringCchPrintfW(target, ARRAYSIZE(target), L"%s\\%s",
                                     g_path, name)))
            return;

        if (attributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            SetCurrentPath(target);
            RecordNavigation();
            PopulateList();
        }
        else
        {
            ShellExecuteW(g_window, L"open", target, nullptr, nullptr,
                          SW_SHOWNORMAL);
        }
    }

    void SetActiveSidebar(int controlId)
    {
        g_activeSidebar = controlId;
        for (int i = 0; i < 4; ++i)
            InvalidateRect(g_sidebar[i], nullptr, TRUE);
    }

    void NavigateSpecialFolder(int folder, int controlId)
    {
        wchar_t path[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(nullptr, folder, nullptr,
                                       SHGFP_TYPE_CURRENT, path)))
        {
            SetCurrentPath(path);
            SetActiveSidebar(controlId);
            RecordNavigation();
            SetWindowTextW(g_pathEdit, g_path);
            PopulateList();
        }
    }

    bool GetSelectedPath(wchar_t* target, size_t targetCount)
    {
        int selected = ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED);
        if (selected < 0 || !g_path[0]) return false;
        wchar_t name[32768] = {};
        LVITEMW item = {};
        item.iItem = selected;
        item.mask = LVIF_TEXT;
        item.pszText = name;
        item.cchTextMax = ARRAYSIZE(name);
        if (!ListView_GetItem(g_fileList, &item) || !name[0] ||
            !lstrcmpW(name, L"..")) return false;
        return SUCCEEDED(StringCchPrintfW(target, targetCount, L"%s\\%s", g_path, name));
    }

    void CopySelectedPath()
    {
        wchar_t path[32768] = {};
        if (!GetSelectedPath(path, ARRAYSIZE(path))) return;
        if (!OpenClipboard(g_window)) return;
        EmptyClipboard();
        const size_t bytes = (lstrlenW(path) + 1) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (memory)
        {
            void* data = GlobalLock(memory);
            if (data)
            {
                CopyMemory(data, path, bytes);
                GlobalUnlock(memory);
                if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
            }
            else GlobalFree(memory);
        }
        CloseClipboard();
    }

    void DeleteSelectedItem()
    {
        // Drive-root browsing has no parent directory to delete from.
        if (!g_path[0]) return;
        const int selectedCount = ListView_GetSelectedCount(g_fileList);
        if (selectedCount <= 0) return;

        // SHFileOperation expects a double-NUL-terminated list of paths.
        // Allocate enough space for every selected path plus its terminator.
        const size_t charsPerPath = ARRAYSIZE(g_path) + 1;
        if (static_cast<size_t>(selectedCount) >
            (static_cast<size_t>(-1) / (charsPerPath * sizeof(wchar_t))))
            return;
        const size_t bufferBytes = (static_cast<size_t>(selectedCount) *
                                    charsPerPath + 1) * sizeof(wchar_t);
        wchar_t* operationPaths = static_cast<wchar_t*>(HeapAlloc(
            GetProcessHeap(), HEAP_ZERO_MEMORY, bufferBytes));
        if (!operationPaths) return;

        size_t used = 0;
        bool valid = true;
        for (int row = ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED);
             row >= 0; row = ListView_GetNextItem(g_fileList, row, LVNI_SELECTED))
        {
            wchar_t name[32768] = {};
            ListView_GetItemText(g_fileList, row, 0, name, ARRAYSIZE(name));
            if (!name[0] || !lstrcmpW(name, L".."))
            {
                valid = false;
                break;
            }
            wchar_t path[32768] = {};
            if (FAILED(StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\%s",
                                         g_path, name)))
            {
                valid = false;
                break;
            }
            const size_t length = lstrlenW(path) + 1;
            if (used + length + 1 > bufferBytes / sizeof(wchar_t))
            {
                valid = false;
                break;
            }
            CopyMemory(operationPaths + used, path, length * sizeof(wchar_t));
            used += length;
        }

        if (valid && used)
        {
            SHFILEOPSTRUCTW operation = {};
            operation.hwnd = g_window;
            operation.wFunc = FO_DELETE;
            operation.pFrom = operationPaths;
            operation.fFlags = FOF_ALLOWUNDO | FOF_NOERRORUI;
            if (SHFileOperationW(&operation) == 0 &&
                !operation.fAnyOperationsAborted)
                PopulateList();
        }
        HeapFree(GetProcessHeap(), 0, operationPaths);
    }

    bool TransferSelectedFiles(bool move)
    {
        if (!g_path[0]) return false;
        const int selectedCount = ListView_GetSelectedCount(g_fileList);
        if (selectedCount <= 0) return false;

        const size_t charsPerPath = ARRAYSIZE(g_path) + 1;
        if (static_cast<size_t>(selectedCount) >
            (static_cast<size_t>(-1) / (charsPerPath * sizeof(wchar_t))))
            return false;
        const size_t pathBufferBytes =
            (static_cast<size_t>(selectedCount) * charsPerPath + 1) * sizeof(wchar_t);
        wchar_t* paths = static_cast<wchar_t*>(HeapAlloc(
            GetProcessHeap(), HEAP_ZERO_MEMORY, pathBufferBytes));
        if (!paths) return false;

        size_t used = 0;
        bool valid = true;
        for (int row = ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED);
             row >= 0; row = ListView_GetNextItem(g_fileList, row, LVNI_SELECTED))
        {
            wchar_t name[32768] = {};
            ListView_GetItemText(g_fileList, row, 0, name, ARRAYSIZE(name));
            if (!name[0] || !lstrcmpW(name, L".."))
            {
                valid = false;
                break;
            }
            wchar_t path[32768] = {};
            if (FAILED(StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\%s",
                                         g_path, name)))
            {
                valid = false;
                break;
            }
            const size_t length = lstrlenW(path) + 1;
            if (used + length + 1 > pathBufferBytes / sizeof(wchar_t))
            {
                valid = false;
                break;
            }
            CopyMemory(paths + used, path, length * sizeof(wchar_t));
            used += length;
        }
        if (!valid || !used)
        {
            HeapFree(GetProcessHeap(), 0, paths);
            return false;
        }

        const size_t dropBytes = sizeof(DROPFILES) + (used + 1) * sizeof(wchar_t);
        HGLOBAL dropMemory = GlobalAlloc(GHND, dropBytes);
        HGLOBAL effectMemory = GlobalAlloc(GHND, sizeof(DWORD));
        if (!dropMemory || !effectMemory)
        {
            if (dropMemory) GlobalFree(dropMemory);
            if (effectMemory) GlobalFree(effectMemory);
            HeapFree(GetProcessHeap(), 0, paths);
            return false;
        }

        DROPFILES* drop = static_cast<DROPFILES*>(GlobalLock(dropMemory));
        if (!drop)
        {
            GlobalFree(dropMemory);
            GlobalFree(effectMemory);
            HeapFree(GetProcessHeap(), 0, paths);
            return false;
        }
        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        CopyMemory(reinterpret_cast<BYTE*>(drop) + sizeof(DROPFILES),
                   paths, (used + 1) * sizeof(wchar_t));
        GlobalUnlock(dropMemory);
        HeapFree(GetProcessHeap(), 0, paths);

        DWORD* effect = static_cast<DWORD*>(GlobalLock(effectMemory));
        if (!effect)
        {
            GlobalFree(dropMemory);
            GlobalFree(effectMemory);
            return false;
        }
        *effect = move ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
        GlobalUnlock(effectMemory);

        if (!OpenClipboard(g_window))
        {
            GlobalFree(dropMemory);
            GlobalFree(effectMemory);
            return false;
        }
        EmptyClipboard();
        const UINT preferredEffect = RegisterClipboardFormatW(L"Preferred DropEffect");
        const bool dropSet = SetClipboardData(CF_HDROP, drop) != nullptr;
        const bool effectSet = preferredEffect &&
                               SetClipboardData(preferredEffect, effectMemory) != nullptr;
        CloseClipboard();
        if (!dropSet) GlobalFree(dropMemory);
        if (!effectSet) GlobalFree(effectMemory);
        return dropSet;
    }

    void PasteFiles()
    {
        if (!g_path[0] || !OpenClipboard(g_window)) return;
        HDROP drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
        if (!drop)
        {
            CloseClipboard();
            return;
        }

        bool move = false;
        const UINT preferredEffect = RegisterClipboardFormatW(L"Preferred DropEffect");
        if (preferredEffect)
        {
            HGLOBAL effectMemory = static_cast<HGLOBAL>(GetClipboardData(preferredEffect));
            if (effectMemory)
            {
                const DWORD* effect = static_cast<const DWORD*>(GlobalLock(effectMemory));
                if (effect)
                {
                    move = (*effect & DROPEFFECT_MOVE) != 0;
                    GlobalUnlock(effectMemory);
                }
            }
        }

        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        size_t requiredChars = 1;
        for (UINT index = 0; index < count; ++index)
            requiredChars += DragQueryFileW(drop, index, nullptr, 0) + 1;
        if (!count || requiredChars > static_cast<size_t>(-1) / sizeof(wchar_t))
        {
            CloseClipboard();
            return;
        }
        wchar_t* paths = static_cast<wchar_t*>(HeapAlloc(
            GetProcessHeap(), HEAP_ZERO_MEMORY, requiredChars * sizeof(wchar_t)));
        if (!paths)
        {
            CloseClipboard();
            return;
        }
        size_t used = 0;
        bool valid = true;
        for (UINT index = 0; index < count; ++index)
        {
            const UINT length = DragQueryFileW(drop, index, paths + used,
                                                static_cast<UINT>(requiredChars - used));
            if (!length)
            {
                valid = false;
                break;
            }
            used += length + 1;
        }
        CloseClipboard();

        if (valid && used)
        {
            SHFILEOPSTRUCTW operation = {};
            operation.hwnd = g_window;
            operation.wFunc = move ? FO_MOVE : FO_COPY;
            operation.pFrom = paths;
            operation.pTo = g_path;
            operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
            if (SHFileOperationW(&operation) == 0 &&
                !operation.fAnyOperationsAborted)
                PopulateList();
        }
        HeapFree(GetProcessHeap(), 0, paths);
    }

    void CreateNewFolder()
    {
        if (!g_path[0]) return;
        wchar_t folderPath[32768] = {};
        wchar_t folderName[128] = L"untitled folder";
        bool created = false;
        for (unsigned int suffix = 1; suffix <= 9999; ++suffix)
        {
            if (suffix == 1)
                StringCchCopyW(folderName, ARRAYSIZE(folderName), L"untitled folder");
            else
                StringCchPrintfW(folderName, ARRAYSIZE(folderName),
                                 L"untitled folder %u", suffix);
            if (FAILED(StringCchPrintfW(folderPath, ARRAYSIZE(folderPath),
                                         L"%s\\%s", g_path, folderName)))
                return;
            if (CreateDirectoryW(folderPath, nullptr))
            {
                created = true;
                break;
            }
            if (GetLastError() != ERROR_ALREADY_EXISTS)
                return;
        }
        if (!created) return;

        PopulateList();
        for (int row = 0; row < ListView_GetItemCount(g_fileList); ++row)
        {
            wchar_t name[128] = {};
            ListView_GetItemText(g_fileList, row, 0, name, ARRAYSIZE(name));
            if (!lstrcmpW(name, folderName))
            {
                ListView_SetItemState(g_fileList, -1, 0, LVIS_SELECTED);
                ListView_SetItemState(g_fileList, row,
                                      LVIS_SELECTED | LVIS_FOCUSED,
                                      LVIS_SELECTED | LVIS_FOCUSED);
                ListView_EnsureVisible(g_fileList, row, FALSE);
                ListView_EditLabel(g_fileList, row);
                break;
            }
        }
    }

    void ShowListContextMenu(POINT point)
    {
        if (point.x == -1 && point.y == -1)
        {
            RECT bounds = {};
            GetClientRect(g_fileList, &bounds);
            point.x = bounds.left + 24;
            point.y = bounds.top + 24;
            ClientToScreen(g_fileList, &point);
        }
        else
        {
            POINT clientPoint = point;
            ScreenToClient(g_fileList, &clientPoint);
            LVHITTESTINFO hit = {};
            hit.pt = clientPoint;
            int row = ListView_HitTest(g_fileList, &hit);
            if (row >= 0)
            {
                ListView_SetItemState(g_fileList, -1, 0, LVIS_SELECTED);
                ListView_SetItemState(g_fileList, row, LVIS_SELECTED | LVIS_FOCUSED,
                                      LVIS_SELECTED | LVIS_FOCUSED);
            }
        }
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, IDM_NEW_FOLDER, L"New Folder");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, IDM_OPEN, L"Open");
        AppendMenuW(menu, MF_STRING, IDM_RENAME, L"Rename");
        AppendMenuW(menu, MF_STRING, IDM_COPY_PATH, L"Copy Path");
        AppendMenuW(menu, MF_STRING, IDM_COPY_FILES, L"Copy");
        AppendMenuW(menu, MF_STRING, IDM_CUT_FILES, L"Cut");
        AppendMenuW(menu, MF_STRING, IDM_PASTE_FILES, L"Paste");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, IDM_DELETE, L"Move to Recycle Bin");
        UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                      point.x, point.y, 0, g_window, nullptr);
        DestroyMenu(menu);
        switch (command)
        {
            case IDM_NEW_FOLDER: CreateNewFolder(); break;
            case IDM_OPEN: NavigateToSelection(); break;
            case IDM_RENAME: ListView_EditLabel(g_fileList, ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED)); break;
            case IDM_COPY_PATH: CopySelectedPath(); break;
            case IDM_COPY_FILES: TransferSelectedFiles(false); break;
            case IDM_CUT_FILES: TransferSelectedFiles(true); break;
            case IDM_PASTE_FILES: PasteFiles(); break;
            case IDM_DELETE: DeleteSelectedItem(); break;
        }
    }

    void LayoutControls(HWND hwnd)
    {
        RECT client;
        GetClientRect(hwnd, &client);
        const int margin = 12;
        const int buttonWidth = 58;
        const int pathHeight = 28;
        const int sidebarWidth = 148;
        const int toolbarTop = TITLEBAR_HEIGHT + 8;
        MoveWindow(g_backButton, margin, toolbarTop, 54, pathHeight, TRUE);
        MoveWindow(g_forwardButton, margin + 58, toolbarTop, 62, pathHeight, TRUE);
        MoveWindow(g_upButton, margin + 124, toolbarTop, 42, pathHeight, TRUE);
        MoveWindow(g_refreshButton, margin + 170, toolbarTop, 76, pathHeight, TRUE);
        const int rightControlsWidth = buttonWidth + 8 + 150 + 8 + 54 + 4 + 54;
        const int goLeft = client.right - margin - rightControlsWidth;
        MoveWindow(g_pathEdit, margin + 252, toolbarTop,
                   max(80, goLeft - (margin + 252) - 8),
                   pathHeight, TRUE);
        MoveWindow(GetDlgItem(hwnd, GO_ID), goLeft, toolbarTop,
                   buttonWidth, pathHeight, TRUE);
        MoveWindow(g_searchEdit, goLeft + buttonWidth + 8, toolbarTop, 150, pathHeight, TRUE);
        MoveWindow(g_iconViewButton, goLeft + buttonWidth + 8 + 150 + 8,
                   toolbarTop, 54, pathHeight, TRUE);
        MoveWindow(g_listViewButton, goLeft + buttonWidth + 8 + 150 + 8 + 58,
                   toolbarTop, 54, pathHeight, TRUE);
        for (int i = 0; i < 4; ++i)
            MoveWindow(g_sidebar[i], margin, toolbarTop + pathHeight + 18 + i * 38,
                       sidebarWidth, 30, TRUE);
        MoveWindow(g_fileList, margin * 2 + sidebarWidth,
                   toolbarTop + pathHeight + 12,
                   client.right - sidebarWidth - margin * 3,
                   client.bottom - toolbarTop - margin * 4 - pathHeight - 24, TRUE);
        RECT listClient = {};
        GetClientRect(g_fileList, &listClient);
        if (g_emptyStateText)
            MoveWindow(g_emptyStateText, 0, 0, listClient.right, listClient.bottom, TRUE);
        MoveWindow(g_statusText, margin * 2 + sidebarWidth,
                   client.bottom - margin - 20,
                   client.right - sidebarWidth - margin * 3, 20, TRUE);
    }

    LRESULT CALLBACK FinderProc(HWND hwnd, UINT message,
                                WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
            case WM_NCHITTEST:
            {
                LRESULT hit = DefWindowProcW(hwnd, message, wParam, lParam);
                if (hit != HTCLIENT) return hit;
                POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                ScreenToClient(hwnd, &point);
                if (point.y >= 0 && point.y < TITLEBAR_HEIGHT && point.x >= 92)
                    return HTCAPTION;
                return HTCLIENT;
            }
            case WM_LBUTTONUP:
            {
                POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                if (point.y >= 0 && point.y < TITLEBAR_HEIGHT)
                {
                    if (point.x >= 14 && point.x <= 30) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }
                    if (point.x >= 38 && point.x <= 54) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
                    if (point.x >= 62 && point.x <= 78)
                    {
                        ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                        return 0;
                    }
                }
                break;
            }
            case WM_PAINT:
            {
                PAINTSTRUCT paint = {};
                HDC dc = BeginPaint(hwnd, &paint);
                RECT header = { 0, 0, 32768, TITLEBAR_HEIGHT };
                HBRUSH background = CreateSolidBrush(RGB(242, 243, 247));
                FillRect(dc, &header, background);
                DeleteObject(background);
                const COLORREF colors[3] = { RGB(255, 95, 86), RGB(255, 189, 46), RGB(39, 201, 63) };
                for (int i = 0; i < 3; ++i)
                {
                    HBRUSH light = CreateSolidBrush(colors[i]);
                    HBRUSH old = static_cast<HBRUSH>(SelectObject(dc, light));
                    HPEN pen = CreatePen(PS_SOLID, 1, colors[i]);
                    HPEN oldPen = static_cast<HPEN>(SelectObject(dc, pen));
                    Ellipse(dc, 14 + i * 24, 13, 26 + i * 24, 25);
                    SelectObject(dc, oldPen); DeleteObject(pen);
                    SelectObject(dc, old); DeleteObject(light);
                }
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, RGB(55, 58, 67));
                HFONT oldFont = static_cast<HFONT>(SelectObject(dc, g_uiFont));
                RECT title = { 0, 0, 32768, TITLEBAR_HEIGHT };
                DrawTextW(dc, L"Finder", -1, &title, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                if (oldFont) SelectObject(dc, oldFont);
                EndPaint(hwnd, &paint);
                return 0;
            }
            case WM_CREATE:
            {
                HINSTANCE instance =
                    reinterpret_cast<LPCREATESTRUCTW>(lParam)->hInstance;
                g_pathEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(PATH_ID),
                    instance, nullptr);
                CreateWindowExW(0, L"BUTTON", L"Go",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | BS_FLAT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(GO_ID),
                    instance, nullptr);
                g_upButton = CreateWindowExW(0, L"BUTTON", L"Up",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | BS_FLAT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(UP_ID),
                    instance, nullptr);
                g_backButton = CreateWindowExW(0, L"BUTTON", L"Back",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(BACK_ID), instance, nullptr);
                g_forwardButton = CreateWindowExW(0, L"BUTTON", L"Forward",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(FORWARD_ID), instance, nullptr);
                g_searchEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(SEARCH_ID), instance, nullptr);
                g_iconViewButton = CreateWindowExW(0, L"BUTTON", L"Icons",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_GROUP,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(ICON_VIEW_ID), instance, nullptr);
                g_listViewButton = CreateWindowExW(0, L"BUTTON", L"List",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(LIST_VIEW_ID), instance, nullptr);
                g_refreshButton = CreateWindowExW(0, L"BUTTON", L"Refresh",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(REFRESH_ID),
                    instance, nullptr);
                g_sidebar[0] = CreateWindowExW(0, L"BUTTON", L"Home",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | BS_FLAT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(HOME_ID),
                    instance, nullptr);
                g_sidebar[1] = CreateWindowExW(0, L"BUTTON", L"Desktop",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | BS_FLAT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(DESKTOP_ID),
                    instance, nullptr);
                g_sidebar[2] = CreateWindowExW(0, L"BUTTON", L"Documents",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | BS_FLAT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(DOCUMENTS_ID),
                    instance, nullptr);
                g_sidebar[3] = CreateWindowExW(0, L"BUTTON", L"Downloads",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | BS_FLAT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(DOWNLOADS_ID),
                    instance, nullptr);
                g_fileList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, nullptr,
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                    LVS_REPORT | LVS_EDITLABELS | LVS_SHOWSELALWAYS | LVS_AUTOARRANGE,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(LIST_ID),
                    instance, nullptr);
                g_emptyStateText = CreateWindowExW(0, L"STATIC", L"This folder is empty",
                    WS_CHILD | SS_CENTER | SS_CENTERIMAGE,
                    0, 0, 0, 0, g_fileList, nullptr, instance, nullptr);
                g_statusText = CreateWindowExW(0, L"STATIC", L"0 items",
                    WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(STATUS_ID), instance, nullptr);
                if (!g_pathEdit || !g_fileList || !g_emptyStateText || !g_statusText || !GetDlgItem(hwnd, GO_ID) ||
                    !g_upButton || !g_refreshButton || !g_backButton || !g_forwardButton ||
                    !g_searchEdit || !g_iconViewButton || !g_listViewButton || !g_sidebar[0] ||
                    !g_sidebar[1] || !g_sidebar[2] || !g_sidebar[3])
                    return -1;

                g_sidebarBrush = CreateSolidBrush(RGB(242, 243, 247));
                g_sidebarActiveBrush = CreateSolidBrush(RGB(220, 231, 249));
                g_editBrush = CreateSolidBrush(RGB(255, 255, 255));
                g_listBrush = CreateSolidBrush(RGB(255, 255, 255));
                g_uiFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
                SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                ListView_SetExtendedListViewStyle(g_fileList,
                    LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
                LVCOLUMNW column = {};
                column.mask = LVCF_TEXT | LVCF_WIDTH;
                column.pszText = const_cast<LPWSTR>(L"Name");
                column.cx = 390;
                ListView_InsertColumn(g_fileList, 0, &column);
                column.pszText = const_cast<LPWSTR>(L"Type");
                column.cx = 110;
                ListView_InsertColumn(g_fileList, 1, &column);
                column.pszText = const_cast<LPWSTR>(L"Size");
                column.cx = 120;
                ListView_InsertColumn(g_fileList, 2, &column);
                column.pszText = const_cast<LPWSTR>(L"Date Modified");
                column.cx = 140;
                ListView_InsertColumn(g_fileList, 3, &column);
                UpdateSortHeader();
                for (int controlIndex = 0; controlIndex < 4; ++controlIndex)
                    SendMessageW(g_sidebar[controlIndex], WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_pathEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_statusText, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_emptyStateText, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(GetDlgItem(hwnd, GO_ID), WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_upButton, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_refreshButton, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_backButton, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_forwardButton, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_searchEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_iconViewButton, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SendMessageW(g_listViewButton, WM_SETFONT, reinterpret_cast<WPARAM>(g_uiFont), TRUE);
                SHFILEINFOW imageInfo = {};
                g_systemImages = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(
                    L"C:\\", 0, &imageInfo, sizeof(imageInfo),
                    SHGFI_SYSICONINDEX | SHGFI_SMALLICON));
                if (g_systemImages)
                    ListView_SetImageList(g_fileList, g_systemImages, LVSIL_SMALL);
                SHFILEINFOW largeImageInfo = {};
                g_largeSystemImages = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(
                    L"C:\\", 0, &largeImageInfo, sizeof(largeImageInfo),
                    SHGFI_SYSICONINDEX | SHGFI_LARGEICON));
                if (g_largeSystemImages)
                    ListView_SetImageList(g_fileList, g_largeSystemImages, LVSIL_NORMAL);
                wchar_t homePath[MAX_PATH] = {};
                if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROFILE, nullptr,
                                               SHGFP_TYPE_CURRENT, homePath)))
                {
                    SetCurrentPath(homePath);
                    SetActiveSidebar(HOME_ID);
                }
                else
                    SetCurrentPath(L".");
                if (g_path[0]) RecordNavigation();
                SetFinderView(LV_VIEW_DETAILS);
                LayoutControls(hwnd);
                PopulateList();
                return 0;
            }
            case WM_CTLCOLORBTN:
            {
                HDC dc = reinterpret_cast<HDC>(wParam);
                HWND button = reinterpret_cast<HWND>(lParam);
                const bool active = GetDlgCtrlID(button) == g_activeSidebar;
                SetBkColor(dc, active ? RGB(220, 231, 249) : RGB(242, 243, 247));
                SetTextColor(dc, active ? RGB(28, 65, 116) : RGB(45, 48, 58));
                return reinterpret_cast<LRESULT>(active ? g_sidebarActiveBrush : g_sidebarBrush);
            }
            case WM_CTLCOLORSTATIC:
            {
                HDC dc = reinterpret_cast<HDC>(wParam);
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, RGB(105, 109, 120));
                return reinterpret_cast<LRESULT>(g_listBrush);
            }
            case WM_CTLCOLOREDIT:
            {
                HDC dc = reinterpret_cast<HDC>(wParam);
                SetBkColor(dc, RGB(255, 255, 255));
                SetTextColor(dc, RGB(35, 38, 46));
                return reinterpret_cast<LRESULT>(g_editBrush);
            }
            case WM_SIZE:
                if (g_pathEdit && g_fileList)
                    LayoutControls(hwnd);
                return 0;
            case WM_COMMAND:
                if (HIWORD(wParam) == BN_CLICKED)
                {
                    switch (LOWORD(wParam))
                    {
                        case UP_ID: NavigateUp(); return 0;
                        case REFRESH_ID: PopulateList(); return 0;
                        case BACK_ID: NavigateHistory(-1); return 0;
                        case FORWARD_ID: NavigateHistory(1); return 0;
                        case ICON_VIEW_ID: SetFinderView(LV_VIEW_ICON); return 0;
                        case LIST_VIEW_ID: SetFinderView(LV_VIEW_DETAILS); return 0;
                        case HOME_ID: NavigateSpecialFolder(CSIDL_PROFILE, HOME_ID); return 0;
                        case DESKTOP_ID: NavigateSpecialFolder(CSIDL_DESKTOPDIRECTORY, DESKTOP_ID); return 0;
                        case DOCUMENTS_ID: NavigateSpecialFolder(CSIDL_PERSONAL, DOCUMENTS_ID); return 0;
                        case DOWNLOADS_ID:
                        {
                            wchar_t profile[MAX_PATH] = {};
                            wchar_t downloads[MAX_PATH] = {};
                            if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROFILE, nullptr,
                                                           SHGFP_TYPE_CURRENT, profile)) &&
                                SUCCEEDED(StringCchPrintfW(downloads, ARRAYSIZE(downloads),
                                                           L"%s\\Downloads", profile)))
                            {
                                const DWORD attributes = GetFileAttributesW(downloads);
                                if (attributes != INVALID_FILE_ATTRIBUTES &&
                                    (attributes & FILE_ATTRIBUTE_DIRECTORY))
                                {
                                    SetCurrentPath(downloads);
                                    SetActiveSidebar(DOWNLOADS_ID);
                                    RecordNavigation();
                                    SetWindowTextW(g_pathEdit, g_path);
                                    PopulateList();
                                }
                            }
                            return 0;
                        }
                    }
                }
                if (LOWORD(wParam) == SEARCH_ID && HIWORD(wParam) == EN_CHANGE)
                {
                    GetWindowTextW(g_searchEdit, g_searchText, ARRAYSIZE(g_searchText));
                    PopulateList();
                    return 0;
                }
                if (LOWORD(wParam) == GO_ID && HIWORD(wParam) == BN_CLICKED)
                {
                    wchar_t path[32768];
                    GetWindowTextW(g_pathEdit, path, ARRAYSIZE(path));
                    if (!path[0])
                        g_path[0] = L'\0';
                    else {
                        SetCurrentPath(path);
                        RecordNavigation();
                    }
                    SetWindowTextW(g_pathEdit, g_path);
                    PopulateList();
                    return 0;
                }
                break;
            case WM_KEYDOWN:
                if (wParam == VK_F2 && GetFocus() == g_fileList)
                {
                    int row = ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED);
                    if (row >= 0) ListView_EditLabel(g_fileList, row);
                    return 0;
                }
                break;
            case WM_CONTEXTMENU:
                if (reinterpret_cast<HWND>(wParam) == g_fileList)
                {
                    POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                    ShowListContextMenu(point);
                    return 0;
                }
                break;
            case WM_NOTIFY:
                if (reinterpret_cast<LPNMHDR>(lParam)->idFrom == LIST_ID &&
                    reinterpret_cast<LPNMHDR>(lParam)->code == LVN_KEYDOWN)
                {
                    NMLVKEYDOWN* key = reinterpret_cast<NMLVKEYDOWN*>(lParam);
                    if ((key->wVKey == VK_OEM_PERIOD || key->wVKey == VK_DECIMAL) &&
                        (GetKeyState(VK_CONTROL) & 0x8000) &&
                        (GetKeyState(VK_SHIFT) & 0x8000))
                    {
                        g_showHiddenFiles = !g_showHiddenFiles;
                        PopulateList();
                        return 0;
                    }
                    if (key->wVKey == VK_F2)
                    {
                        int row = ListView_GetNextItem(g_fileList, -1, LVNI_SELECTED);
                        if (row >= 0) ListView_EditLabel(g_fileList, row);
                        return 0;
                    }
                    if (key->wVKey == VK_RETURN) { NavigateToSelection(); return 0; }
                    if (key->wVKey == VK_BACK) { NavigateUp(); return 0; }
                    if (key->wVKey == VK_DELETE) { DeleteSelectedItem(); return 0; }
                    if ((GetKeyState(VK_CONTROL) & 0x8000) &&
                        (GetKeyState(VK_SHIFT) & 0x8000) && key->wVKey == 'N')
                    {
                        CreateNewFolder();
                        return 0;
                    }
                    if ((GetKeyState(VK_CONTROL) & 0x8000) && key->wVKey == 'C')
                    {
                        TransferSelectedFiles(false);
                        return 0;
                    }
                    if ((GetKeyState(VK_CONTROL) & 0x8000) && key->wVKey == 'X')
                    {
                        TransferSelectedFiles(true);
                        return 0;
                    }
                    if ((GetKeyState(VK_CONTROL) & 0x8000) && key->wVKey == 'V')
                    {
                        PasteFiles();
                        return 0;
                    }
                    if (key->wVKey == 'A' && (GetKeyState(VK_CONTROL) & 0x8000))
                    {
                        ListView_SetItemState(g_fileList, -1, LVIS_SELECTED,
                                              LVIS_SELECTED);
                        return 0;
                    }
                }
                if (reinterpret_cast<LPNMHDR>(lParam)->idFrom == LIST_ID &&
                    reinterpret_cast<LPNMHDR>(lParam)->code == NM_CUSTOMDRAW)
                {
                    NMLVCUSTOMDRAW* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(lParam);
                    if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                    if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
                    {
                        if (draw->nmcd.uItemState & CDIS_SELECTED)
                        {
                            draw->clrText = RGB(25, 45, 75);
                            draw->clrTextBk = RGB(205, 224, 250);
                        }
                        else
                        {
                            draw->clrText = RGB(42, 45, 53);
                            draw->clrTextBk = RGB(255, 255, 255);
                        }
                        return CDRF_NEWFONT;
                    }
                }
                if (reinterpret_cast<LPNMHDR>(lParam)->idFrom == LIST_ID &&
                    reinterpret_cast<LPNMHDR>(lParam)->code == LVN_ITEMCHANGED)
                {
                    UpdateStatusText();
                    break;
                }
                if (reinterpret_cast<LPNMHDR>(lParam)->idFrom == LIST_ID &&
                    reinterpret_cast<LPNMHDR>(lParam)->code == LVN_COLUMNCLICK)
                {
                    NMLISTVIEW* click = reinterpret_cast<NMLISTVIEW*>(lParam);
                    SortList(click->iSubItem);
                    return 0;
                }
                if (reinterpret_cast<LPNMHDR>(lParam)->idFrom == LIST_ID &&
                    reinterpret_cast<LPNMHDR>(lParam)->code == LVN_ENDLABELEDITW)
                {
                    NMLVDISPINFOW* edit = reinterpret_cast<NMLVDISPINFOW*>(lParam);
                    if (edit->item.pszText && edit->item.pszText[0] &&
                        !wcschr(edit->item.pszText, L'\\') &&
                        !wcschr(edit->item.pszText, L'/') &&
                        !wcschr(edit->item.pszText, L':'))
                    {
                        int row = edit->item.iItem;
                        wchar_t oldName[32768] = {};
                        ListView_GetItemText(g_fileList, row, 0, oldName, ARRAYSIZE(oldName));
                        LVITEMW selected = {};
                        selected.iItem = row; selected.mask = LVIF_PARAM;
                        if (ListView_GetItem(g_fileList, &selected))
                        {
                            wchar_t oldPath[32768] = {}, newPath[32768] = {};
                            if (g_path[0] && SUCCEEDED(StringCchPrintfW(oldPath, ARRAYSIZE(oldPath), L"%s\\%s", g_path, oldName)) &&
                                SUCCEEDED(StringCchPrintfW(newPath, ARRAYSIZE(newPath), L"%s\\%s", g_path, edit->item.pszText)) &&
                                MoveFileW(oldPath, newPath)) PopulateList();
                        }
                    }
                    return 0;
                }
                if (reinterpret_cast<LPNMHDR>(lParam)->idFrom == LIST_ID &&
                    reinterpret_cast<LPNMHDR>(lParam)->code == NM_DBLCLK)
                {
                    NavigateToSelection();
                    return 0;
                }
                break;
            case WM_DESTROY:
                if (g_fileList) ClearListItems();
                if (g_uiFont) { DeleteObject(g_uiFont); g_uiFont = nullptr; }
                if (g_sidebarBrush) { DeleteObject(g_sidebarBrush); g_sidebarBrush = nullptr; }
                if (g_sidebarActiveBrush) { DeleteObject(g_sidebarActiveBrush); g_sidebarActiveBrush = nullptr; }
                if (g_editBrush) { DeleteObject(g_editBrush); g_editBrush = nullptr; }
                if (g_listBrush) { DeleteObject(g_listBrush); g_listBrush = nullptr; }
                g_window = nullptr;
                g_pathEdit = nullptr;
                g_fileList = nullptr;
                g_emptyStateText = nullptr;
                g_statusText = nullptr;
                g_upButton = nullptr;
                g_refreshButton = nullptr;
                g_backButton = nullptr;
                g_forwardButton = nullptr;
                g_searchEdit = nullptr;
                g_iconViewButton = nullptr;
                g_listViewButton = nullptr;
                g_largeSystemImages = nullptr;
                for (int i = 0; i < 4; ++i) g_sidebar[i] = nullptr;
                return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    INITCOMMONCONTROLSEX controls = {};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&controls);
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.hInstance = instance;
    wc.lpfnWndProc = FinderProc;
    wc.lpszClassName = WINDOW_CLASS;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassExW(&wc))
        return 1;

    g_window = CreateWindowExW(WS_EX_APPWINDOW, WINDOW_CLASS, L"Finder - LiberNT",
        WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, 900, 620,
        nullptr, nullptr, instance, nullptr);
    if (!g_window)
        return 2;

    ShowWindow(g_window, SW_SHOWNORMAL);
    UpdateWindow(g_window);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
