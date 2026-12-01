// main.cpp - frameless topmost floating monitor window (Win32 + GDI)
//
// Left-drag anywhere to move, right-click for the Exit menu.
// Window position persists to config.json next to the exe.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <cstdio>
#include <string>

#include "config.h"
#include "metrics.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

// ------------------------------------------------------- derived geometry
// Computed from the tunable values in config.h (96-DPI design units).
constexpr int kPanelTop = kHeaderTop + kHeaderH + kGap;
constexpr int kPanelH = kPanelPadY * 2 + kRowH * 2;
constexpr int kNetTop = kPanelTop + kPanelH + kGap;  // UP row y

constexpr wchar_t kClassName[] = L"WinFloatMonitorClass";
constexpr wchar_t kAppTitle[] = L"win-float-monitor";
constexpr UINT_PTR kTimerId = 1;
constexpr int kIdExit = 1001;

// Globals (single window process)
static MetricsCollector* g_collector = nullptr;
static Metrics g_metrics;
static HFONT g_fontUi = nullptr;
static HFONT g_fontVal = nullptr;
static std::wstring g_configPath;
static int g_dpi = 96;

// Scale a 96-DPI design unit to the current DPI.
static int S(int v) { return MulDiv(v, g_dpi, 96); }

// ----------------------------------------------------------------- config
static std::wstring ExeDir() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf);
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

static void LoadPosition(int& x, int& y) {
    x = 40;
    y = 40;
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_configPath.c_str(), L"r, ccs=UTF-8") != 0 || !f) {
        return;
    }
    wchar_t line[128] = {};
    while (fgetws(line, 128, f)) {
        int v = 0;
        if (swscanf_s(line, L"x=%d", &v) == 1) {
            x = v;
        } else if (swscanf_s(line, L"y=%d", &v) == 1) {
            y = v;
        }
    }
    fclose(f);
}

static void SavePosition(HWND hwnd) {
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_configPath.c_str(), L"w, ccs=UTF-8") != 0 || !f) {
        return;
    }
    fwprintf(f, L"x=%d\ny=%d\n", rc.left, rc.top);
    fclose(f);
}

// ------------------------------------------------------------------ util
// True when another process with the same exe name is already running
// (self PID excluded). Used for the single-instance startup check.
static bool AnotherInstanceRunning() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring exePath(buf);
    const size_t pos = exePath.find_last_of(L"\\/");
    const std::wstring exeName =
        (pos == std::wstring::npos) ? exePath : exePath.substr(pos + 1);

    const DWORD selfPid = GetCurrentProcessId();
    bool found = false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return false;
    }
    PROCESSENTRY32W pe{sizeof(pe)};
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID != selfPid &&
                _wcsicmp(pe.szExeFile, exeName.c_str()) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

// Draw text with the given font/color. Named PaintText to avoid shadowing
// the Win32 API DrawTextW.
static void PaintText(HDC hdc, const std::wstring& s, RECT rc, UINT format,
                      COLORREF color, HFONT font) {
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);
    HGDIOBJ old = SelectObject(hdc, font);
    ::DrawTextW(hdc, s.c_str(), -1, &rc, format);
    SelectObject(hdc, old);
}

static void DrawBar(HDC hdc, int x, int y, double pct, COLORREF fill) {
    pct = (pct < 0.0) ? 0.0 : (pct > 100.0 ? 100.0 : pct);
    const int barW = S(kBarW);
    const int barH = S(kBarH);
    HBRUSH bg = CreateSolidBrush(kBarBg);
    RECT br{x, y, x + barW, y + barH};
    FillRect(hdc, &br, bg);
    DeleteObject(bg);

    const int fw = static_cast<int>(barW * pct / 100.0);
    if (fw > 0) {
        HBRUSH fg = CreateSolidBrush(fill);
        RECT fr{x, y, x + fw, y + barH};
        FillRect(hdc, &fr, fg);
        DeleteObject(fg);
    }
}

static COLORREF PercentColor(double pct) {
    if (pct >= 90.0) return kCrit;
    if (pct >= 75.0) return kWarn;
    return kFg;
}

// Rows needed for the NIC section (always at least one, showing "-").
static int NicRowCount() {
    return g_metrics.nics.empty() ? 1
                                  : static_cast<int>(g_metrics.nics.size());
}

// Window height for the current NIC row count.
static int WindowHeightForNicRows() {
    return S(kNetTop) + (2 + NicRowCount()) * S(kRowH) + S(kBottomPad);
}

// Close button box in client coordinates (top-right corner).
static RECT CloseBtnRect(int clientW) {
    return RECT{clientW - S(kCloseRight + kCloseBtn), S(kHeaderTop),
                clientW - S(kCloseRight), S(kHeaderTop + kCloseBtn)};
}

// 3-letter English weekday names indexed by SYSTEMTIME::wDayOfWeek (0=Sun).
static const wchar_t* const kWeekdays[7] = {L"SUN", L"MON", L"TUE", L"WED",
                                            L"THU", L"FRI", L"SAT"};

static void Paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right;
    const int h = rc.bottom;

    // Double buffer to avoid flicker.
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH bgBrush = CreateSolidBrush(kBg);
    FillRect(mem, &rc, bgBrush);
    DeleteObject(bgBrush);

    // Header: date + weekday (3-letter English), clock, close button.
    wchar_t clock[16] = {};
    wchar_t dateText[32] = {};
    SYSTEMTIME st{};
    GetLocalTime(&st);
    swprintf_s(clock, L"%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    swprintf_s(dateText, L"%04u-%02u-%02u %s", st.wYear, st.wMonth, st.wDay,
               kWeekdays[st.wDayOfWeek % 7]);

    RECT titleRc{S(kPad), S(kHeaderTop), w / 2, S(kHeaderTop + kHeaderH)};
    PaintText(mem, dateText, titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
              kFgDim, g_fontUi);
    RECT clockRc{w / 2, S(kHeaderTop), w - S(kCloseRight + kCloseBtn),
                 S(kHeaderTop + kHeaderH)};
    PaintText(mem, clock, clockRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE,
              kFgDim, g_fontVal);

    // Close button glyph.
    RECT closeRc = CloseBtnRect(w);
    PaintText(mem, L"×", closeRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE,
              kFgDim, g_fontVal);

    // CPU / MEM metric rows inside a panel
    const int panelTop = S(kPanelTop);
    const int panelH = S(kPanelH);
    RECT panel{S(kPad), panelTop, w - S(kPad), panelTop + panelH};
    HBRUSH panelBrush = CreateSolidBrush(kPanel);
    FillRect(mem, &panel, panelBrush);
    DeleteObject(panelBrush);

    auto metricRow = [&](int rowIdx, const wchar_t* name, double pct,
                         COLORREF barColor, const std::wstring& detail) {
        const int rowH = S(kRowH);
        const int y = panelTop + S(kPanelPadY) + rowIdx * rowH;
        const int x0 = S(kPad) + S(kPanelPadX);
        RECT nameRc{x0, y, x0 + S(kLabelW), y + rowH};
        PaintText(mem, name, nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
                  kFgDim, g_fontUi);

        DrawBar(mem, x0 + S(kLabelW) + S(kColGap), y + (rowH - S(kBarH)) / 2,
                pct, barColor);

        wchar_t pctText[16] = {};
        swprintf_s(pctText, L"%.0f%%", pct);
        RECT detRc{w - S(kPad) - S(kPanelPadX) - S(kDetailW), y,
                   w - S(kPad) - S(kPanelPadX), y + rowH};
        PaintText(mem, detail, detRc,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
                  kFgDim, g_fontVal);

        RECT pctRc{detRc.left - S(kColGap) - S(kPctW), y, detRc.left - S(kColGap),
                   y + rowH};
        PaintText(mem, pctText, pctRc,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE,
                  PercentColor(pct), g_fontVal);
    };

    // CPU row: cores/threads after the bar (e.g. 4C8T).
    wchar_t cpuDetail[16] = {};
    swprintf_s(cpuDetail, L"%dC%dT", g_metrics.cpuCores, g_metrics.cpuThreads);
    metricRow(0, L"CPU", g_metrics.cpuPercent, kCpu, cpuDetail);
    // MEM row: total memory after the bar (e.g. 15.6GB).
    metricRow(1, L"MEM", g_metrics.memPercent, kMem,
              FormatBytes(g_metrics.memTotalBytes));

    // Network rows
    const int netTop = S(kNetTop);
    auto netRow = [&](int rowIdx, const wchar_t* name, double bps,
                      COLORREF nameColor) {
        const int rowH = S(kRowH);
        const int y = netTop + rowIdx * rowH;
        const int x0 = S(kPad) + S(kPanelPadX);
        RECT nameRc{x0, y, x0 + S(kNetLabelW), y + rowH};
        PaintText(mem, name, nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
                  nameColor, g_fontUi);
        RECT valRc{x0 + S(kNetLabelW) + S(kColGap), y,
                   w - S(kPad) - S(kPanelPadX), y + rowH};
        PaintText(mem, FormatSpeed(bps), valRc,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE, kFg, g_fontVal);
    };
    netRow(0, L"UP", g_metrics.upBps, kUp);
    netRow(1, L"DOWN", g_metrics.downBps, kDown);

    // NIC rows: one per active adapter. IPv4 on the left (column width fits
    // the longest IP so rows align), adapter name (ellipsized) on the right.
    {
        const int rows = NicRowCount();

        // Measure the widest IP so the name column starts at a fixed x.
        int ipColW = 0;
        for (int i = 0; i < rows; ++i) {
            const std::wstring ip =
                (i < static_cast<int>(g_metrics.nics.size()) &&
                 !g_metrics.nics[i].ipV4.empty())
                    ? g_metrics.nics[i].ipV4
                    : L"-";
            SIZE ipSize{};
            HGDIOBJ oldFont = SelectObject(mem, g_fontVal);
            GetTextExtentPoint32W(mem, ip.c_str(),
                                  static_cast<int>(ip.size()), &ipSize);
            SelectObject(mem, oldFont);
            if (ipSize.cx + S(kColGap) > ipColW) {
                ipColW = ipSize.cx + S(kColGap);
            }
        }

        for (int i = 0; i < rows; ++i) {
            const int y = netTop + (2 + i) * S(kRowH);
            const int x0 = S(kPad) + S(kPanelPadX);
            const bool has = i < static_cast<int>(g_metrics.nics.size());
            const std::wstring ip = (has && !g_metrics.nics[i].ipV4.empty())
                                        ? g_metrics.nics[i].ipV4
                                        : L"-";
            const std::wstring name = (has && !g_metrics.nics[i].name.empty())
                                          ? g_metrics.nics[i].name
                                          : L"-";

            RECT ipRc{x0, y, x0 + ipColW, y + S(kRowH)};
            PaintText(mem, ip, ipRc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE, kFg, g_fontVal);

            RECT nicRc{x0 + ipColW + S(kColGap), y, w - S(kPad) - S(kPanelPadX),
                       y + S(kRowH)};
            PaintText(mem, name, nicRc,
                      DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
                      kFgDim, g_fontUi);
        }
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);

    EndPaint(hwnd, &ps);
}

// ---------------------------------------------------------------- window
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam,
                                LPARAM lParam) {
    switch (msg) {
        case WM_NCHITTEST: {
            // Close button receives real clicks; anywhere else drags.
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            RECT closeRc = CloseBtnRect(rc.right);
            if (PtInRect(&closeRc, pt)) {
                return HTCLOSE;
            }
            const LRESULT hit = DefWindowProcW(hwnd, msg, wParam, lParam);
            return (hit == HTCLIENT) ? HTCAPTION : hit;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLOSE) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_NCLBUTTONDOWN:
            if (wParam == HTCLOSE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;

        case WM_CONTEXTMENU: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (pt.x == -1 && pt.y == -1) {
                RECT rc{};
                GetWindowRect(hwnd, &rc);
                pt.x = rc.left + 8;
                pt.y = rc.top + 8;
            }
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, kIdExit, L"Exit");
            SetMenuDefaultItem(menu, kIdExit, FALSE);
            // Required so the menu dismisses when clicking elsewhere.
            SetForegroundWindow(hwnd);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(menu);
            PostMessageW(hwnd, WM_NULL, 0, 0);
            return 0;
        }

        case WM_COMMAND:
            if (LOWORD(wParam) == kIdExit) {
                DestroyWindow(hwnd);
            }
            return 0;

        case WM_TIMER:
            if (wParam == kTimerId && g_collector) {
                g_metrics = g_collector->Sample();
                // Grow/shrink when the NIC row count changes.
                const int wantH = WindowHeightForNicRows();
                RECT wr{};
                GetWindowRect(hwnd, &wr);
                if (wr.bottom - wr.top != wantH) {
                    SetWindowPos(hwnd, nullptr, 0, 0, S(kWinW), wantH,
                                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_DPICHANGED: {
            // Moved to a monitor with a different DPI: rescale fonts/layout.
            g_dpi = HIWORD(wParam);
            if (g_fontUi) DeleteObject(g_fontUi);
            if (g_fontVal) DeleteObject(g_fontVal);
            g_fontUi = CreateFontW(-MulDiv(kFontUiPt, g_dpi, 72), 0, 0, 0,
                                   FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                   DEFAULT_PITCH, kFontUiName);
            g_fontVal = CreateFontW(-MulDiv(kFontValPt, g_dpi, 72), 0, 0, 0,
                                    FW_BOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    FIXED_PITCH | FF_MODERN, kFontValName);
            const RECT* r = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, r->left, r->top, S(kWinW),
                         WindowHeightForNicRows(), SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_PAINT:
            Paint(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;  // painted in WM_PAINT via back buffer

        case WM_DESTROY:
            SavePosition(hwnd);
            KillTimer(hwnd, kTimerId);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void RoundCorners(HWND hwnd) {
    const DWORD kRound = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &kRound,
                          sizeof(kRound));
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    // Single-instance guard: skip launch if a same-name process exists.
    if (AnotherInstanceRunning()) {
        return 0;
    }

    // Crisp text on high-DPI displays.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_dpi = GetDpiForSystem();

    g_configPath = ExeDir() + L"\\config.txt";
    MetricsCollector collector;
    g_collector = &collector;

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(kBg);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) {
        return 1;
    }

    int x = 40, y = 40;
    LoadPosition(x, y);

    // WS_EX_TOOLWINDOW hides the window from the taskbar and Alt-Tab.
    // Initial height assumes one NIC row; refit after the first Sample().
    HWND hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, kAppTitle,
        WS_POPUP, x, y, S(kWinW), WindowHeightForNicRows(), nullptr, nullptr,
        hInstance, nullptr);
    if (!hwnd) {
        return 1;
    }

    RoundCorners(hwnd);

    // Fonts (config.h faces), sized for 96-dpi points.
    g_fontUi = CreateFontW(-MulDiv(kFontUiPt, g_dpi, 72), 0, 0, 0, FW_SEMIBOLD,
                           FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, kFontUiName);
    g_fontVal = CreateFontW(-MulDiv(kFontValPt, g_dpi, 72), 0, 0, 0, FW_BOLD,
                            FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                            kFontValName);

    SetTimer(hwnd, kTimerId, kRefreshMs, nullptr);
    g_metrics = collector.Sample();
    // Fit the window to the initial NIC row count.
    SetWindowPos(hwnd, nullptr, 0, 0, S(kWinW), WindowHeightForNicRows(),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_fontUi) DeleteObject(g_fontUi);
    if (g_fontVal) DeleteObject(g_fontVal);
    return static_cast<int>(msg.wParam);
}
