// config.h - user-tunable settings for win-float-monitor
//
// Edit any value below and rebuild (build.bat) to apply. All layout values
// are 96-DPI design units; they are scaled to the actual display DPI at
// runtime via S(), so they look identical on 100% / 125% / 150% screens.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// ------------------------------------------------------------------ theme
// Background / foreground colors (RGB).
constexpr COLORREF kBg = RGB(0x1e, 0x1e, 0x2e);      // window background
constexpr COLORREF kPanel = RGB(0x28, 0x28, 0x3a);   // CPU/MEM panel background
constexpr COLORREF kFg = RGB(0xcd, 0xd6, 0xf4);      // primary text
constexpr COLORREF kFgDim = RGB(0x7f, 0x84, 0x9c);   // dimmed labels
constexpr COLORREF kBarBg = RGB(0x3b, 0x3b, 0x52);   // progress bar track
constexpr COLORREF kCpu = RGB(0x89, 0xb4, 0xfa);     // CPU bar / UP label color
constexpr COLORREF kMem = RGB(0xa6, 0xe3, 0xa1);     // MEM bar color
constexpr COLORREF kUp = RGB(0xf9, 0xe2, 0xaf);      // UP label color
constexpr COLORREF kDown = RGB(0x94, 0xe2, 0xd5);    // DOWN label color
constexpr COLORREF kWarn = RGB(0xfa, 0xb3, 0x87);    // >= 75% warning
constexpr COLORREF kCrit = RGB(0xf3, 0x8b, 0xa8);    // >= 90% critical

// ----------------------------------------------------------------- layout
// Spacing / sizing (96-DPI design units).
constexpr int kWinW = 320;        // window width
constexpr int kPad = 12;          // window edge padding
constexpr int kHeaderTop = 5;     // top margin above the date/clock line
constexpr int kHeaderH = 18;      // header band height (date + clock + X)
constexpr int kGap = 6;           // vertical gap between sections
constexpr int kPanelPadY = 5;     // CPU/MEM panel vertical inner padding
constexpr int kPanelPadX = 8;     // row content inset (left & right)
constexpr int kRowH = 20;         // row pitch (CPU/MEM/UP/DOWN/NIC rows)
constexpr int kBottomPad = 4;     // bottom margin below the last row
constexpr int kBarW = 110;        // progress bar width
constexpr int kBarH = 7;          // progress bar height
constexpr int kLabelW = 44;       // CPU/MEM label column width
constexpr int kNetLabelW = 52;    // plain UP/DOWN label column width
constexpr int kProcessNameW = 120; // process name / "UP < threshold" label width
constexpr int kColGap = 4;        // gap between columns
constexpr int kPctW = 50;         // percent column width ("100%")
constexpr int kDetailW = 52;      // detail column width ("4C8T" / "15.6GB")
constexpr int kCloseBtn = 24;     // close button box size
constexpr int kCloseRight = 8;    // close button inset from the right edge
constexpr int kSettingsBtn = 24;  // settings button box size
constexpr int kSaveBtn = 24;      // save button box size
constexpr int kBtnGap = 4;        // gap between header buttons

// ------------------------------------------------------------------ fonts
// Point sizes (scaled with DPI) and typefaces.
constexpr int kFontUiPt = 9;                // label / header font size
constexpr int kFontValPt = 10;              // value font size
constexpr wchar_t kFontUiName[] = L"Segoe UI";    // label / header face
constexpr wchar_t kFontValName[] = L"Consolas";   // value face (monospace)

// --------------------------------------------------------------- behavior
constexpr UINT kRefreshMs = 1000;  // metrics refresh interval (milliseconds)
// Default rate (bytes/sec) at/above which the top process name replaces the
// UP/DOWN label; overridden at runtime by upThresholdBps=/downThresholdBps= in
// config.txt (the settings dialog edits them in Mb/s).
constexpr double kDownProcessThresholdBps = 1.0 * 1024 * 1024;

// ----------------------------------------------------------------- version
constexpr wchar_t kVersion[] = L"v0.1.3";  // shown at the bottom of Settings
