/*
 * LiberNT macOS-inspired desktop shell.
 *
 * This is a user-mode shell layered on the existing NT window manager and
 * graphics stack. It deliberately does not implement a display driver,
 * compositor, task scheduler, or replacement window manager.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <windowsx.h>
#include <strsafe.h>
#include <math.h>
#include <stdlib.h>
#include <wchar.h>

namespace
{
    const wchar_t CLASS_NAME[] = L"LiberNTMacStyleDesktop";
    const int MENU_HEIGHT = 32;
    const int DOCK_HEIGHT = 104;
    const int DOCK_ITEMS = 5;
    const int DOCK_HIDDEN_OFFSET = DOCK_HEIGHT + 8;
    const UINT_PTR CLOCK_TIMER = 1;
    const UINT_PTR DOCK_TIMER = 2;

    enum Panel
    {
        PanelNone,
        PanelApplications,
        PanelCalendar,
        PanelControlCenter
    };

    HWND g_window;
    Panel g_panel = PanelNone;
    SYSTEMTIME g_time = {};
    int g_hoverDockItem = -1;
    int g_dockPointerX = -1;
    int g_dockOffset = DOCK_HIDDEN_OFFSET;
    POINT g_cursorPoint = { -1, -1 };
    HICON g_dockIcons[DOCK_ITEMS] = {};

    RECT MenuRect() { RECT r = {}; r.right = GetSystemMetrics(SM_CXSCREEN); r.bottom = MENU_HEIGHT; return r; }
    RECT DockRect()
    {
        const int screenWidth = GetSystemMetrics(SM_CXSCREEN);
        const int screenHeight = GetSystemMetrics(SM_CYSCREEN);
        const int width = min(520, screenWidth - 24);
        RECT r = { (screenWidth - width) / 2, screenHeight - DOCK_HEIGHT - 12,
                   (screenWidth + width) / 2, screenHeight - 12 };
        return r;
    }

    RECT DockDisplayRect()
    {
        RECT r = DockRect();
        OffsetRect(&r, 0, g_dockOffset);
        return r;
    }

    int DockItemAt(POINT point)
    {
        RECT dock = DockDisplayRect();
        if (!PtInRect(&dock, point)) return -1;
        const int slotWidth = (dock.right - dock.left) / DOCK_ITEMS;
        const int slot = (point.x - dock.left) / slotWidth;
        return min(slot, DOCK_ITEMS - 1);
    }

    HICON LoadDockIcon(const wchar_t* executable)
    {
        wchar_t path[MAX_PATH] = {};
        DWORD length = SearchPathW(nullptr, executable, nullptr,
                                   ARRAYSIZE(path), path, nullptr);

        if (length == 0 || length >= ARRAYSIZE(path))
        {
            wchar_t modulePath[MAX_PATH] = {};
            if (GetModuleFileNameW(nullptr, modulePath, ARRAYSIZE(modulePath)))
            {
                wchar_t* separator = wcsrchr(modulePath, L'\\');
                if (separator)
                {
                    *(separator + 1) = L'\\0';
                    if (SUCCEEDED(StringCchCatW(modulePath, ARRAYSIZE(modulePath), executable)))
                        StringCchCopyW(path, ARRAYSIZE(path), modulePath);
                }
            }
        }

        if (path[0] && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            path[0] = L'\0';

        if (!path[0])
        {
            wchar_t systemDirectory[MAX_PATH] = {};
            const UINT systemLength = GetSystemDirectoryW(systemDirectory, ARRAYSIZE(systemDirectory));
            if (systemLength && systemLength < ARRAYSIZE(systemDirectory))
                StringCchPrintfW(path, ARRAYSIZE(path), L"%s\\%s", systemDirectory, executable);
        }

        SHFILEINFOW fileInfo = {};
        if (path[0] && SHGetFileInfoW(path, 0, &fileInfo, sizeof(fileInfo),
                                     SHGFI_ICON | SHGFI_LARGEICON) && fileInfo.hIcon)
            return fileInfo.hIcon;
        return nullptr;
    }

    void LoadDockIcons()
    {
        const wchar_t* executables[DOCK_ITEMS] = {
            L"finder.exe", L"cmd.exe", L"control.exe", L"timedate.cpl", L"explorer.exe"
        };
        for (int i = 0; i < DOCK_ITEMS; ++i)
            g_dockIcons[i] = LoadDockIcon(executables[i]);
    }

    void DestroyDockIcons()
    {
        for (int i = 0; i < DOCK_ITEMS; ++i)
        {
            if (g_dockIcons[i])
            {
                DestroyIcon(g_dockIcons[i]);
                g_dockIcons[i] = nullptr;
            }
        }
    }

    void Launch(const wchar_t* target)
    {
        ShellExecuteW(g_window, L"open", target, nullptr, nullptr, SW_SHOWNORMAL);
    }

    void LaunchFileManager()
    {
        /* Launch the native LiberNT Finder application. */
        ShellExecuteW(g_window, L"open", L"finder.exe",
                      nullptr, nullptr, SW_SHOWNORMAL);
    }

    void SwitchToExplorer()
    {
        HKEY key = nullptr;
        const wchar_t subkey[] = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
        if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0,
                            KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
            return;

        const wchar_t shell[] = L"explorer.exe";
        const LONG result = RegSetValueExW(key, L"Shell", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(shell), sizeof(shell));
        RegCloseKey(key);

        if (result == ERROR_SUCCESS)
            ExitWindowsEx(EWX_LOGOFF | EWX_FORCEIFHUNG,
                           SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER);
    }

    void Fill(HDC dc, const RECT& rect, COLORREF color, int radius = 0)
    {
        HBRUSH brush = CreateSolidBrush(color);
        HBRUSH old = static_cast<HBRUSH>(SelectObject(dc, brush));
        if (radius)
            RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius, radius);
        else
            FillRect(dc, &rect, brush);
        SelectObject(dc, old);
        DeleteObject(brush);
    }

    void Text(HDC dc, const wchar_t* value, RECT rect, COLORREF color,
              int size = 14, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE)
    {
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, color);
        HFONT font = CreateFontW(-size, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        HFONT old = static_cast<HFONT>(SelectObject(dc, font));
        DrawTextW(dc, value, -1, &rect, flags);
        SelectObject(dc, old);
        DeleteObject(font);
    }

    void DrawPanel(HDC dc, const RECT& client)
    {
        RECT panel = { client.right - 310, MENU_HEIGHT + 8,
                       client.right - 12, MENU_HEIGHT + 330 };
        if (g_panel == PanelCalendar)
        {
            Fill(dc, panel, RGB(250, 250, 252), 16);
            wchar_t heading[80], date[80];
            GetDateFormatW(LOCALE_USER_DEFAULT, DATE_LONGDATE, &g_time, nullptr, date, 80);
            GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &g_time, nullptr, heading, 80);
            RECT r = { panel.left + 20, panel.top + 18, panel.right - 20, panel.top + 48 };
            Text(dc, heading, r, RGB(35, 35, 42), 22);
            r.top += 42; r.bottom += 42;
            Text(dc, date, r, RGB(95, 95, 105), 13);
            r.top += 48; r.bottom += 48;
            Text(dc, L"Calendar", r, RGB(35, 35, 42), 16);
            r.top += 36; r.bottom += 36;
            wchar_t month[80];
            GetDateFormatW(LOCALE_USER_DEFAULT, 0, &g_time, L"MMMM yyyy", month, ARRAYSIZE(month));
            Text(dc, month, r, RGB(55, 55, 65), 13);
            SYSTEMTIME firstDay = g_time;
            firstDay.wDay = 1;
            FILETIME firstFileTime;
            if (SystemTimeToFileTime(&firstDay, &firstFileTime))
                FileTimeToSystemTime(&firstFileTime, &firstDay);
            const bool leapYear = ((g_time.wYear % 4) == 0 && (g_time.wYear % 100) != 0) ||
                                  ((g_time.wYear % 400) == 0);
            const int monthDays[] = { 31, leapYear ? 29 : 28, 31, 30, 31, 30,
                                      31, 31, 30, 31, 30, 31 };
            const int days = monthDays[g_time.wMonth - 1];
            const wchar_t* weekdays[] = { L"Su", L"Mo", L"Tu", L"We", L"Th", L"Fr", L"Sa" };
            RECT grid = { panel.left + 18, panel.top + 180, panel.right - 18, panel.top + 316 };
            const int cellWidth = (grid.right - grid.left) / 7;
            RECT cell = {};
            for (int column = 0; column < 7; ++column)
            {
                cell.left = grid.left + column * cellWidth;
                cell.right = cell.left + cellWidth;
                cell.top = grid.top;
                cell.bottom = grid.top + 22;
                Text(dc, weekdays[column], cell, RGB(115, 115, 125), 11,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            for (int day = 1; day <= days; ++day)
            {
                const int index = firstDay.wDayOfWeek + day - 1;
                const int column = index % 7;
                const int row = index / 7;
                cell.left = grid.left + column * cellWidth;
                cell.right = cell.left + cellWidth;
                cell.top = grid.top + 24 + row * 21;
                cell.bottom = cell.top + 20;
                if (day == g_time.wDay)
                    Fill(dc, cell, RGB(45, 115, 210), 8);
                wchar_t dayText[4];
                StringCchPrintfW(dayText, ARRAYSIZE(dayText), L"%d", day);
                Text(dc, dayText, cell, day == g_time.wDay ? RGB(255, 255, 255) : RGB(45, 45, 55),
                     11, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        else if (g_panel == PanelControlCenter)
        {
            Fill(dc, panel, RGB(245, 246, 250), 16);
            RECT r = { panel.left + 18, panel.top + 16, panel.right - 18, panel.top + 44 };
            Text(dc, L"Control Center", r, RGB(30, 30, 38), 18);
            SYSTEM_POWER_STATUS power = {};
            wchar_t battery[80] = L"Battery status unavailable";
            if (GetSystemPowerStatus(&power) && power.BatteryLifePercent != 255)
                StringCchPrintfW(battery, 80, L"Battery: %u%%", power.BatteryLifePercent);
            r.top += 48; r.bottom += 48;
            Fill(dc, r, RGB(225, 229, 238), 10);
            Text(dc, L"Wi-Fi and network settings", r, RGB(35, 35, 42), 13);
            r.top += 48; r.bottom += 48;
            Fill(dc, r, RGB(225, 229, 238), 10);
            Text(dc, L"Sound and display settings", r, RGB(35, 35, 42), 13);
            r.top += 48; r.bottom += 48;
            Text(dc, battery, r, RGB(65, 65, 75), 13);
            r.top += 36; r.bottom += 36;
            Text(dc, L"Open system settings", r, RGB(35, 100, 190), 13);
        }
        else if (g_panel == PanelApplications)
        {
            Fill(dc, panel, RGB(250, 250, 252), 16);
            RECT r = { panel.left + 18, panel.top + 14, panel.right - 18, panel.top + 42 };
            Text(dc, L"LiberNT", r, RGB(30, 30, 38), 18);
            const wchar_t* items[] = { L"File Manager", L"Terminal", L"System Settings",
                                       L"Calendar", L"Switch to Windows desktop", L"Desktop Mode" };
            for (int i = 0; i != 6; ++i)
            {
                r.top = panel.top + 54 + i * 38;
                r.bottom = r.top + 32;
                Fill(dc, r, RGB(235, 237, 242), 7);
                Text(dc, items[i], r, RGB(40, 40, 48), 13);
            }
        }
    }

    void DrawFallbackDockIcon(HDC dc, int centerX, int top, int size, int app)
    {
        RECT icon = { centerX - size / 2, top, centerX + size / 2, top + size };
        const COLORREF fills[DOCK_ITEMS] = {
            RGB(75, 151, 225), RGB(48, 53, 65), RGB(115, 125, 145),
            RGB(225, 105, 112), RGB(72, 132, 190)
        };
        Fill(dc, icon, fills[app], max(8, size / 5));
        HPEN pen = CreatePen(PS_SOLID, max(2, size / 16), RGB(255, 255, 255));
        HPEN oldPen = static_cast<HPEN>(SelectObject(dc, pen));
        HBRUSH oldBrush = static_cast<HBRUSH>(SelectObject(dc, GetStockObject(NULL_BRUSH)));
        const int cx = centerX, cy = top + size / 2;
        if (app == 0)
        {
            RECT face = { cx - size / 3, cy - size / 3, cx + size / 3, cy + size / 3 };
            RoundRect(dc, face.left, face.top, face.right, face.bottom, size / 7, size / 7);
            MoveToEx(dc, cx, face.top, nullptr); LineTo(dc, cx, face.bottom);
            MoveToEx(dc, cx - size / 5, cy - size / 8, nullptr); LineTo(dc, cx - size / 12, cy - size / 8);
            MoveToEx(dc, cx + size / 12, cy - size / 8, nullptr); LineTo(dc, cx + size / 5, cy - size / 8);
        }
        else if (app == 1)
        {
            MoveToEx(dc, cx - size / 4, cy - size / 8, nullptr); LineTo(dc, cx - size / 12, cy);
            LineTo(dc, cx - size / 4, cy + size / 8);
            MoveToEx(dc, cx, cy + size / 8, nullptr); LineTo(dc, cx + size / 4, cy + size / 8);
        }
        else if (app == 2)
        {
            Ellipse(dc, cx - size / 5, cy - size / 5, cx + size / 5, cy + size / 5);
            for (int i = 0; i < 8; ++i)
            {
                const double angle = i * 3.141592653589793 / 4.0;
                MoveToEx(dc, cx + static_cast<int>(cos(angle) * size / 5),
                         cy + static_cast<int>(sin(angle) * size / 5), nullptr);
                LineTo(dc, cx + static_cast<int>(cos(angle) * size / 3),
                       cy + static_cast<int>(sin(angle) * size / 3));
            }
        }
        else if (app == 3)
        {
            RECT page = { cx - size / 4, cy - size / 3, cx + size / 4, cy + size / 3 };
            Rectangle(dc, page.left, page.top, page.right, page.bottom);
            MoveToEx(dc, page.left, cy - size / 10, nullptr); LineTo(dc, page.right, cy - size / 10);
            for (int row = 0; row < 2; ++row)
                for (int col = 0; col < 3; ++col)
                    SetPixel(dc, page.left + size / 10 + col * size / 7,
                             cy + size / 30 + row * size / 7, RGB(255, 255, 255));
        }
        else
        {
            RECT screen = { cx - size / 3, cy - size / 5, cx + size / 3, cy + size / 5 };
            RoundRect(dc, screen.left, screen.top, screen.right, screen.bottom, 4, 4);
            MoveToEx(dc, cx, screen.bottom, nullptr); LineTo(dc, cx, screen.bottom + size / 8);
            MoveToEx(dc, cx - size / 6, screen.bottom + size / 8, nullptr);
            LineTo(dc, cx + size / 6, screen.bottom + size / 8);
        }
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }

    void DrawDockIcon(HDC dc, int centerX, int top, int size, int app)
    {
        if (g_dockIcons[app])
            DrawIconEx(dc, centerX - size / 2, top, g_dockIcons[app],
                       size, size, 0, nullptr, DI_NORMAL);
        else
            DrawFallbackDockIcon(dc, centerX, top, size, app);
    }

    void DrawDock(HDC dc)
    {
        RECT dock = DockDisplayRect();
        Fill(dc, dock, RGB(236, 238, 244), 22);
        const wchar_t* apps[DOCK_ITEMS] = { L"Finder", L"Terminal", L"Settings", L"Calendar", L"Desktop" };
        const int slotWidth = (dock.right - dock.left) / DOCK_ITEMS;
        const int baseSize = min(52, DOCK_HEIGHT / 2);
        for (int i = 0; i < DOCK_ITEMS; ++i)
        {
            const int centerX = dock.left + slotWidth * i + slotWidth / 2;
            int size = baseSize;
            if (g_dockPointerX >= 0)
            {
                const double distance = fabs(static_cast<double>(g_dockPointerX - centerX));
                const double influence = min(1.0, distance / (slotWidth * 1.5));
                const double magnification = (1.0 + cos(influence * 3.141592653589793)) * 0.5;
                size += static_cast<int>(18.0 * magnification + 0.5);
            }
            DrawDockIcon(dc, centerX, dock.top + 8 + (baseSize + 18 - size), size, i);
            RECT label = { centerX - slotWidth / 2, dock.bottom - 25,
                           centerX + slotWidth / 2, dock.bottom - 5 };
            Text(dc, apps[i], label, RGB(38, 40, 48), 11, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    void Paint(HWND hwnd)
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT client;
        GetClientRect(hwnd, &client);

        Fill(dc, client, RGB(44, 58, 78));

        /* Menu bar: a shell-owned surface, not an Explorer taskbar extension. */
        RECT menu = MenuRect();
        Fill(dc, menu, RGB(242, 243, 246));
        RECT r = { 16, 0, 58, MENU_HEIGHT };
        Text(dc, L"L", r, RGB(35, 35, 42), 18);
        r = { 66, 0, 150, MENU_HEIGHT };
        Text(dc, L"LiberNT", r, RGB(28, 28, 34), 13);
        r = { 160, 0, 220, MENU_HEIGHT };
        Text(dc, L"File", r, RGB(45, 45, 52), 13);
        r = { 220, 0, 280, MENU_HEIGHT };
        Text(dc, L"Edit", r, RGB(45, 45, 52), 13);
        r = { 280, 0, 340, MENU_HEIGHT };
        Text(dc, L"View", r, RGB(45, 45, 52), 13);
        r = { client.right - 250, 0, client.right - 170, MENU_HEIGHT };
        Text(dc, L"Control Center", r, RGB(45, 45, 52), 12);
        r = { client.right - 164, 0, client.right - 92, MENU_HEIGHT };
        Text(dc, L"Calendar", r, RGB(45, 45, 52), 12);
        wchar_t clock[32];
        GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &g_time, nullptr, clock, 32);
        r = { client.right - 88, 0, client.right - 12, MENU_HEIGHT };
        Text(dc, clock, r, RGB(35, 35, 42), 12, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        /* Icon dock with pointer magnification, independent of Explorer. */
        DrawDock(dc);

        if (g_panel != PanelNone)
            DrawPanel(dc, client);
        EndPaint(hwnd, &ps);
    }

    void HandleClick(POINT point)
    {
        RECT dock = DockDisplayRect();
        if (point.y < MENU_HEIGHT)
        {
            if (point.x > GetSystemMetrics(SM_CXSCREEN) - 170)
                g_panel = point.x > GetSystemMetrics(SM_CXSCREEN) - 95
                    ? PanelCalendar : PanelControlCenter;
            else
                g_panel = g_panel == PanelApplications ? PanelNone : PanelApplications;
        }
        else if (PtInRect(&dock, point))
        {
            const int slot = DockItemAt(point);
            switch (slot)
            {
                case 0: LaunchFileManager(); break;
                case 1: Launch(L"cmd.exe"); break;
                case 2: Launch(L"control.exe"); break;
                case 3: g_panel = PanelCalendar; break;
                case 4: g_panel = PanelApplications; break;
            }
        }
        else if (g_panel == PanelApplications)
        {
            RECT panel = { GetSystemMetrics(SM_CXSCREEN) - 310, MENU_HEIGHT + 8,
                           GetSystemMetrics(SM_CXSCREEN) - 12, MENU_HEIGHT + 330 };
            if (PtInRect(&panel, point))
            {
                const int firstItemTop = panel.top + 54;
                const int itemCount = 6;
                if (point.y < firstItemTop || point.y >= firstItemTop + itemCount * 38)
                {
                    g_panel = PanelNone;
                    InvalidateRect(g_window, nullptr, FALSE);
                    return;
                }
                const int item = (point.y - firstItemTop) / 38;
                switch (item)
                {
                    case 0: LaunchFileManager(); break;
                    case 1: Launch(L"cmd.exe"); break;
                    case 2: Launch(L"control.exe"); break;
                    case 3: g_panel = PanelCalendar; break;
                    case 4: SwitchToExplorer(); break;
                    case 5: Launch(L"shellswitch.exe"); break;
                }
            }
            else
                g_panel = PanelNone;
        }
        else if (g_panel == PanelControlCenter)
        {
            RECT panel = { GetSystemMetrics(SM_CXSCREEN) - 310, MENU_HEIGHT + 8,
                           GetSystemMetrics(SM_CXSCREEN) - 12, MENU_HEIGHT + 270 };
            if (PtInRect(&panel, point))
            {
                const int firstRowTop = panel.top + 64;
                if (point.y < firstRowTop || point.y >= firstRowTop + 3 * 48)
                {
                    g_panel = PanelNone;
                    InvalidateRect(g_window, nullptr, FALSE);
                    return;
                }
                const int row = (point.y - firstRowTop) / 48;
                if (row == 0)
                    Launch(L"ncpa.cpl");
                else if (row == 1)
                    Launch(L"mmsys.cpl");
                else if (row == 2)
                    Launch(L"control.exe");
            }
            else
                g_panel = PanelNone;
        }
        else
            g_panel = PanelNone;

        InvalidateRect(g_window, nullptr, FALSE);
    }

    LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
            case WM_CREATE:
                SetTimer(hwnd, CLOCK_TIMER, 1000, nullptr);
                SetTimer(hwnd, DOCK_TIMER, 16, nullptr);
                GetLocalTime(&g_time);
                GetCursorPos(&g_cursorPoint);
                LoadDockIcons();
                return 0;
            case WM_TIMER:
                if (wParam == CLOCK_TIMER)
                {
                    GetLocalTime(&g_time);
                    RECT menu = MenuRect();
                    InvalidateRect(hwnd, &menu, FALSE);
                    return 0;
                }
                if (wParam == DOCK_TIMER)
                {
                    RECT oldDock = DockDisplayRect();
                    RECT revealArea = oldDock;
                    InflateRect(&revealArea, 12, 24);
                    const int screenHeight = GetSystemMetrics(SM_CYSCREEN);
                    const bool shouldShow = g_panel != PanelNone ||
                        g_cursorPoint.y >= screenHeight - 4 ||
                        PtInRect(&revealArea, g_cursorPoint);
                    const int targetOffset = shouldShow ? 0 : DOCK_HIDDEN_OFFSET;
                    const int oldOffset = g_dockOffset;
                    if (g_dockOffset < targetOffset)
                        g_dockOffset = min(targetOffset, g_dockOffset + 8);
                    else if (g_dockOffset > targetOffset)
                        g_dockOffset = max(targetOffset, g_dockOffset - 8);

                    RECT newDock = DockDisplayRect();
                    const int oldHover = g_hoverDockItem;
                    const int oldPointerX = g_dockPointerX;
                    g_hoverDockItem = DockItemAt(g_cursorPoint);
                    g_dockPointerX = g_hoverDockItem >= 0 ? g_cursorPoint.x : -1;

                    if (oldOffset != g_dockOffset ||
                        oldHover != g_hoverDockItem || oldPointerX != g_dockPointerX)
                    {
                        RECT dirty = {};
                        UnionRect(&dirty, &oldDock, &newDock);
                        InvalidateRect(hwnd, &dirty, FALSE);
                    }
                    return 0;
                }
                return 0;
            case WM_MOUSEMOVE:
            {
                TRACKMOUSEEVENT tracking = { sizeof(tracking), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tracking);
                POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                g_cursorPoint = point;
                const int item = DockItemAt(point);
                const int nextPointerX = item >= 0 ? point.x : -1;
                if (item != g_hoverDockItem || nextPointerX != g_dockPointerX)
                {
                    g_hoverDockItem = item;
                    g_dockPointerX = nextPointerX;
                    RECT dockRect = DockDisplayRect();
                    InflateRect(&dockRect, 12, 24);
                    InvalidateRect(hwnd, &dockRect, FALSE);
                }
                return 0;
            }
            case WM_MOUSELEAVE:
                g_cursorPoint.x = -1;
                g_cursorPoint.y = -1;
                if (g_hoverDockItem != -1 || g_dockPointerX != -1)
                {
                    g_hoverDockItem = -1;
                    g_dockPointerX = -1;
                    RECT dockRect = DockDisplayRect();
                    InvalidateRect(hwnd, &dockRect, FALSE);
                }
                return 0;
            case WM_LBUTTONUP:
            {
                POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                HandleClick(point);
                return 0;
            }
            case WM_KEYDOWN:
                if (wParam == VK_ESCAPE && g_panel != PanelNone)
                {
                    g_panel = PanelNone;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_PAINT:
                Paint(hwnd);
                return 0;
            case WM_DESTROY:
                KillTimer(hwnd, CLOCK_TIMER);
                KillTimer(hwnd, DOCK_TIMER);
                DestroyDockIcons();
                PostQuitMessage(0);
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
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    if (!RegisterClassExW(&wc))
        return 1;

    const int width = GetSystemMetrics(SM_CXSCREEN);
    const int height = GetSystemMetrics(SM_CYSCREEN);
    g_window = CreateWindowExW(WS_EX_APPWINDOW, CLASS_NAME, L"LiberNT Desktop",
        WS_POPUP | WS_VISIBLE, 0, 0, width, height, nullptr, nullptr, instance, nullptr);
    if (!g_window)
        return 2;

    ShowWindow(g_window, SW_SHOW);
    UpdateWindow(g_window);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
