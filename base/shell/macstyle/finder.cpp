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

namespace
{
    const wchar_t WINDOW_CLASS[] = L"LiberNTFinderWindow";
    const int PATH_ID = 1001;
    const int GO_ID = 1002;
    const int LIST_ID = 1003;

    HWND g_window;
    HWND g_pathEdit;
    HWND g_fileList;
    wchar_t g_path[32768];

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
        SetWindowTextW(g_pathEdit, g_path);
    }

    void AddListItem(const wchar_t* name, DWORD attributes)
    {
        LRESULT index = SendMessageW(g_fileList, LB_ADDSTRING, 0,
                                     reinterpret_cast<LPARAM>(name));
        if (index != LB_ERR && index != LB_ERRSPACE)
            SendMessageW(g_fileList, LB_SETITEMDATA, index, attributes);
    }

    void PopulateList()
    {
        SendMessageW(g_fileList, LB_RESETCONTENT, 0, 0);
        if (!g_path[0])
        {
            const DWORD drives = GetLogicalDrives();
            for (wchar_t letter = L'A'; letter <= L'Z'; ++letter)
            {
                if (!(drives & (1u << (letter - L'A'))))
                    continue;
                wchar_t drive[] = L"X:\\";
                drive[0] = letter;
                AddListItem(drive, FILE_ATTRIBUTE_DIRECTORY);
            }
            return;
        }

        AddListItem(L"..", FILE_ATTRIBUTE_DIRECTORY);
        wchar_t pattern[32768];
        if (FAILED(StringCchPrintfW(pattern, ARRAYSIZE(pattern), L"%s\\*",
                                     g_path)))
            return;

        WIN32_FIND_DATAW data = {};
        HANDLE search = FindFirstFileW(pattern, &data);
        if (search == INVALID_HANDLE_VALUE)
            return;

        do
        {
            if (!lstrcmpW(data.cFileName, L".") ||
                !lstrcmpW(data.cFileName, L".."))
                continue;
            AddListItem(data.cFileName, data.dwFileAttributes);
        } while (FindNextFileW(search, &data));
        FindClose(search);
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
            if (slash[1] == L'\\0')
                g_path[0] = L'\\0';
            else
                slash[1] = L'\\0';
        }
        else if (slash == g_path)
            g_path[1] = L'\0';
        else
            *slash = L'\0';

        SetWindowTextW(g_pathEdit, g_path);
        PopulateList();
    }

    void NavigateToSelection()
    {
        LRESULT selected = SendMessageW(g_fileList, LB_GETCURSEL, 0, 0);
        if (selected == LB_ERR)
            return;

        wchar_t name[32768];
        if (SendMessageW(g_fileList, LB_GETTEXT, selected,
                         reinterpret_cast<LPARAM>(name)) == LB_ERR)
            return;

        DWORD attributes = static_cast<DWORD>(
            SendMessageW(g_fileList, LB_GETITEMDATA, selected, 0));
        if (!lstrcmpW(name, L".."))
        {
            NavigateUp();
            return;
        }

        if (!g_path[0] && lstrlenW(name) == 3 && name[1] == L':')
        {
            SetCurrentPath(name);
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
            PopulateList();
        }
        else
        {
            ShellExecuteW(g_window, L"open", target, nullptr, nullptr,
                          SW_SHOWNORMAL);
        }
    }

    void LayoutControls(HWND hwnd)
    {
        RECT client;
        GetClientRect(hwnd, &client);
        const int margin = 12;
        const int buttonWidth = 64;
        const int pathHeight = 28;
        MoveWindow(g_pathEdit, margin, margin,
                   client.right - margin * 3 - buttonWidth, pathHeight, TRUE);
        MoveWindow(GetDlgItem(hwnd, GO_ID),
                   client.right - margin - buttonWidth, margin,
                   buttonWidth, pathHeight, TRUE);
        MoveWindow(g_fileList, margin, margin * 2 + pathHeight,
                   client.right - margin * 2,
                   client.bottom - margin * 3 - pathHeight, TRUE);
    }

    LRESULT CALLBACK FinderProc(HWND hwnd, UINT message,
                                WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
            case WM_CREATE:
            {
                HINSTANCE instance =
                    reinterpret_cast<LPCREATESTRUCTW>(lParam)->hInstance;
                g_pathEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(PATH_ID),
                    instance, nullptr);
                CreateWindowExW(0, L"BUTTON", L"Go",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(GO_ID),
                    instance, nullptr);
                g_fileList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                    LBS_NOTIFY | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(LIST_ID),
                    instance, nullptr);
                if (!g_pathEdit || !g_fileList || !GetDlgItem(hwnd, GO_ID))
                    return -1;

                SetCurrentPath(L".");
                LayoutControls(hwnd);
                PopulateList();
                return 0;
            }
            case WM_SIZE:
                if (g_pathEdit && g_fileList)
                    LayoutControls(hwnd);
                return 0;
            case WM_COMMAND:
                if (LOWORD(wParam) == GO_ID && HIWORD(wParam) == BN_CLICKED)
                {
                    wchar_t path[32768];
                    GetWindowTextW(g_pathEdit, path, ARRAYSIZE(path));
                    if (!path[0])
                        g_path[0] = L'\0';
                    else
                        SetCurrentPath(path);
                    SetWindowTextW(g_pathEdit, g_path);
                    PopulateList();
                    return 0;
                }
                if (LOWORD(wParam) == LIST_ID &&
                    HIWORD(wParam) == LBN_DBLCLK)
                {
                    NavigateToSelection();
                    return 0;
                }
                break;
            case WM_DESTROY:
                g_window = nullptr;
                g_pathEdit = nullptr;
                g_fileList = nullptr;
                return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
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
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 760, 520,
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
