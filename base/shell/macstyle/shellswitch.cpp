/*
 * LiberNT desktop shell selector.
 *
 * Selects the per-user Winlogon shell. The normal NT logon and graphics
 * infrastructure remain responsible for starting and displaying the shell.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <strsafe.h>

namespace
{
    const wchar_t KEY_PATH[] = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
    const int ID_EXPLORER = 1001;
    const int ID_MACSTYLE = 1002;

    bool WriteShell(const wchar_t* shell)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, KEY_PATH, 0, nullptr, 0,
                            KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
            return false;

        const DWORD bytes = static_cast<DWORD>((lstrlenW(shell) + 1) * sizeof(wchar_t));
        const LONG status = RegSetValueExW(key, L"Shell", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(shell), bytes);
        RegCloseKey(key);
        return status == ERROR_SUCCESS;
    }

    void SelectShell(HWND owner, const wchar_t* shell, const wchar_t* label)
    {
        wchar_t message[256];
        StringCchPrintfW(message, ARRAYSIZE(message),
            L"LiberNT will use %s the next time you sign in.\n\nSign out now to apply this desktop?", label);

        if (MessageBoxW(owner, message, L"LiberNT Desktop Mode",
                        MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
            return;

        if (!WriteShell(shell))
        {
            MessageBoxW(owner, L"Could not save the per-user desktop setting.",
                        L"LiberNT Desktop Mode", MB_ICONERROR | MB_OK);
            return;
        }

        if (!ExitWindowsEx(EWX_LOGOFF | EWX_FORCEIFHUNG,
                           SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER))
        {
            MessageBoxW(owner,
                L"The desktop preference was saved, but Windows could not sign out. "
                L"Sign out manually to apply it.",
                L"LiberNT Desktop Mode", MB_ICONWARNING | MB_OK);
        }
    }

    LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
            case WM_CREATE:
                CreateWindowExW(0, L"BUTTON", L"Native Windows desktop (Explorer)",
                    WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 24, 66, 330, 42,
                    hwnd, reinterpret_cast<HMENU>(ID_EXPLORER),
                    reinterpret_cast<LPCREATESTRUCTW>(lParam)->hInstance, nullptr);
                CreateWindowExW(0, L"BUTTON", L"macOS-inspired LiberNT desktop",
                    WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 24, 120, 330, 42,
                    hwnd, reinterpret_cast<HMENU>(ID_MACSTYLE),
                    reinterpret_cast<LPCREATESTRUCTW>(lParam)->hInstance, nullptr);
                return 0;

            case WM_COMMAND:
                switch (LOWORD(wParam))
                {
                    case ID_EXPLORER:
                        SelectShell(hwnd, L"explorer.exe", L"the native Explorer desktop");
                        return 0;
                    case ID_MACSTYLE:
                        SelectShell(hwnd, L"macstyle.exe", L"the macOS-inspired desktop");
                        return 0;
                }
                break;

            case WM_PAINT:
            {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd, &ps);
                RECT title = { 24, 18, 354, 52 };
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, RGB(35, 39, 48));
                DrawTextW(dc, L"Choose your LiberNT desktop", -1, &title,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                EndPaint(hwnd, &ps);
                return 0;
            }

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    const wchar_t className[] = L"LiberNTShellSwitcher";
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.hInstance = instance;
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassExW(&wc))
        return 1;

    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, className,
        L"LiberNT Desktop Mode", WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 390, 220, nullptr, nullptr, instance, nullptr);
    if (!hwnd)
        return 2;

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
