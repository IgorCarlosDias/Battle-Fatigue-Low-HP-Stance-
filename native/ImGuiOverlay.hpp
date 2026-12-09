// Battle Fatigue (Low HP Stance) - Lightweight DX12 + Dear ImGui Overlay
// Original Sparking! ZERO-inspired UI: 100% resolution-independent scaling,
// crisp vector typography, modern toggle switches & steppers, zero layout bloat.
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <xinput.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx12.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace BFOverlay {

// Settings shared between the Game Thread (reads) and the input/render threads (writes)
// are std::atomic so cross-thread access is well-defined.
struct ConfigBridge {
    std::atomic<bool>*   enabled;
    std::atomic<double>* hpThreshold;
    std::atomic<bool>*   enablePlayer1;
    std::atomic<bool>*   enablePlayer2;
    std::atomic<bool>*   groundOnly;
    std::atomic<double>* idleDelaySec;
    std::atomic<double>* airTransitionDelaySec;
    std::atomic<bool>*   enableHotkeys;
    void    (*saveFn)();
    void    (*logFn)(bool force, const char* fmt, ...);
};

static ConfigBridge      g_bridge{};
static std::atomic<bool> g_menuOpen{false};
static std::atomic<int>  g_activeTab{0}; // 0 = General, 1 = Fine Tuning
static std::atomic<int>  g_selRow{0};

// Debounced INI save: input threads only mark the config dirty; the actual file write
// happens later on the render thread (hkPresent), never inside the XInput/WndProc callbacks.
static std::atomic<ULONGLONG> g_saveDueMs{0};
constexpr ULONGLONG kSaveDebounceMs = 400;

static void requestSave() {
    g_saveDueMs.store(GetTickCount64() + kSaveDebounceMs, std::memory_order_release);
}

static void flushPendingSave(bool force = false) {
    ULONGLONG due = g_saveDueMs.load(std::memory_order_acquire);
    if (due == 0) return;
    if (!force && GetTickCount64() < due) return;
    if (g_saveDueMs.compare_exchange_strong(due, 0, std::memory_order_acq_rel) && g_bridge.saveFn) {
        g_bridge.saveFn();
    }
}

// True only when the foreground window belongs to the game process, so hotkeys
// (F6/F7/F9) never fire while the user is typing in another application.
static bool isGameForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// Clean close-input release guards so Esc/B never leak to the Pause menu underneath
// Per-controller bitmasks (bit N = XInput slot N) so every connected pad is handled.
static std::atomic<uint8_t> g_swallowPadBMask{0};
static std::atomic<uint8_t> g_swallowPadAMask{0};
static std::atomic<bool> g_swallowKeyEsc{false};

// True SwapChain backbuffer dimensions (updated on init & ResizeBuffers)
static float g_viewportW = 1920.0f;
static float g_viewportH = 1080.0f;

// Single lightweight TrueType font (dynamically rasterized at crisp native scale)
static ImFont* g_fontMain = nullptr;

static void openMenu() {
    g_swallowPadAMask.store(0x0F, std::memory_order_release);
    g_menuOpen.store(true, std::memory_order_release);
}

static void closeMenu(bool fromPadB = false, bool fromEsc = false) {
    if (fromPadB) g_swallowPadBMask.store(0x0F, std::memory_order_release);
    if (fromEsc)  g_swallowKeyEsc.store(true, std::memory_order_release);
    g_menuOpen.store(false, std::memory_order_release);
}

static bool isMenuOpen() {
    return g_menuOpen.load(std::memory_order_acquire);
}

static int getTabRowCount(int tab) {
    return (tab == 0) ? 5 : 3;
}

static void resetDefaults() {
    if (!g_bridge.enabled) return;
    *g_bridge.enabled               = true;
    *g_bridge.hpThreshold           = 10000.0;
    *g_bridge.enablePlayer1         = true;
    *g_bridge.enablePlayer2         = true;
    *g_bridge.groundOnly            = false;
    *g_bridge.idleDelaySec          = 0.10;
    *g_bridge.airTransitionDelaySec = 0.25;
    *g_bridge.enableHotkeys         = true;
    requestSave();
}

static void modifyOption(int tab, int row, int dir) {
    if (!g_bridge.enabled) return;
    if (tab == 0) {
        switch (row) {
            case 0: *g_bridge.enabled = !(*g_bridge.enabled); break;
            case 1:
                *g_bridge.hpThreshold = std::clamp(*g_bridge.hpThreshold + (dir > 0 ? 1000.0 : -1000.0), 1000.0, 50000.0);
                break;
            case 2: *g_bridge.enablePlayer1 = !(*g_bridge.enablePlayer1); break;
            case 3: *g_bridge.enablePlayer2 = !(*g_bridge.enablePlayer2); break;
            case 4: *g_bridge.groundOnly    = !(*g_bridge.groundOnly);    break;
            default: return;
        }
    } else {
        switch (row) {
            case 0:
                *g_bridge.idleDelaySec = std::round(std::clamp(*g_bridge.idleDelaySec + (dir > 0 ? 0.02 : -0.02), 0.10, 0.40) * 100.0) / 100.0;
                break;
            case 1:
                *g_bridge.airTransitionDelaySec = std::round(std::clamp(*g_bridge.airTransitionDelaySec + (dir > 0 ? 0.05 : -0.05), 0.10, 0.60) * 100.0) / 100.0;
                break;
            case 2: *g_bridge.enableHotkeys = !(*g_bridge.enableHotkeys); break;
            default: return;
        }
    }
    requestSave();
}

static void handleNav(bool up, bool down, bool left, bool right,
                      bool switchTab, bool reset, bool back,
                      bool fromPadB = false, bool fromEsc = false) {
    if (back)      { closeMenu(fromPadB, fromEsc); return; }
    if (switchTab) { g_activeTab = (g_activeTab + 1) % 2; g_selRow = 0; return; }
    if (reset)     { resetDefaults(); return; }
    const int count = getTabRowCount(g_activeTab);
    if (up)    g_selRow = (g_selRow + count - 1) % count;
    if (down)  g_selRow = (g_selRow + 1) % count;
    if (left)  modifyOption(g_activeTab, g_selRow, -1);
    if (right) modifyOption(g_activeTab, g_selRow, +1);
}

// ============================================================================
// Input Hooks (WndProc + XInputGetState) — blocks Pause input while menu open
// ============================================================================
static WNDPROC          oWndProc         = nullptr;
static HWND             g_gameHwnd       = nullptr;
using FnXInputGetState = DWORD (WINAPI*)(DWORD, XINPUT_STATE*);
static FnXInputGetState oXInputGetState  = nullptr;
constexpr DWORD         kMaxPads         = 4;
static uint16_t         g_prevPadButtons[kMaxPads] = {};
static ULONGLONG        g_nextStickNavMs[kMaxPads] = {};

static LRESULT CALLBACK hkWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!isMenuOpen() && g_swallowKeyEsc.load(std::memory_order_acquire)) {
        if (wp == VK_ESCAPE && (msg == WM_KEYUP || msg == WM_SYSKEYUP)) {
            g_swallowKeyEsc.store(false, std::memory_order_release);
            return 1;
        }
        if (wp == VK_ESCAPE && msg == WM_KEYDOWN) return 1;
    }

    if (isMenuOpen()) {
        ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp);

        if (msg == WM_KEYDOWN) {
            if (wp == VK_ESCAPE) { handleNav(false, false, false, false, false, false, true, false, true); return 1; }
            if (wp == VK_UP || wp == 'W')   { handleNav(true, false, false, false, false, false, false); return 1; }
            if (wp == VK_DOWN || wp == 'S') { handleNav(false, true, false, false, false, false, false); return 1; }
            if (wp == VK_LEFT || wp == 'A') { handleNav(false, false, true, false, false, false, false); return 1; }
            if (wp == VK_RIGHT || wp == 'D' || wp == VK_RETURN || wp == VK_SPACE) {
                handleNav(false, false, false, true, false, false, false);
                return 1;
            }
            if (wp == 'Q' || wp == 'E') { handleNav(false, false, false, false, true, false, false); return 1; }
            if (wp == 'R')              { handleNav(false, false, false, false, false, true, false); return 1; }
            return 1;
        }
        if (msg == WM_KEYUP || msg == WM_CHAR || msg == WM_MOUSEMOVE ||
            msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK ||
            msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_RBUTTONDBLCLK ||
            msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP || msg == WM_MOUSEWHEEL) {
            return 1;
        }
    }
    return CallWindowProcW(oWndProc, hwnd, msg, wp, lp);
}

static DWORD WINAPI hkXInputGetState(DWORD dwUserIndex, XINPUT_STATE* pState) {
    DWORD res = oXInputGetState ? oXInputGetState(dwUserIndex, pState) : ERROR_DEVICE_NOT_CONNECTED;
    if (res != ERROR_SUCCESS || !pState || dwUserIndex >= kMaxPads) return res;
    const uint8_t slotBit = static_cast<uint8_t>(1u << dwUserIndex);

    if (!isMenuOpen()) {
        g_prevPadButtons[dwUserIndex] = pState->Gamepad.wButtons;
        if (g_swallowPadBMask.load(std::memory_order_acquire) & slotBit) {
            if (pState->Gamepad.wButtons & XINPUT_GAMEPAD_B) {
                pState->Gamepad.wButtons &= ~XINPUT_GAMEPAD_B;
            } else {
                g_swallowPadBMask.fetch_and(static_cast<uint8_t>(~slotBit), std::memory_order_acq_rel);
            }
        }
        return res;
    }

    {
        uint16_t cur = pState->Gamepad.wButtons;
        if (g_swallowPadAMask.load(std::memory_order_acquire) & slotBit) {
            if (cur & XINPUT_GAMEPAD_A) cur &= ~XINPUT_GAMEPAD_A;
            else g_swallowPadAMask.fetch_and(static_cast<uint8_t>(~slotBit), std::memory_order_acq_rel);
        }

        uint16_t prs = static_cast<uint16_t>(cur & ~g_prevPadButtons[dwUserIndex]);
        g_prevPadButtons[dwUserIndex] = cur;

        bool sUp = false, sDown = false, sLeft = false, sRight = false;
        constexpr SHORT kDeadzone = 16000;
        const ULONGLONG nowMs = GetTickCount64();
        const bool stickMoved = (std::abs(pState->Gamepad.sThumbLY) > kDeadzone) ||
                                (std::abs(pState->Gamepad.sThumbLX) > kDeadzone);
        if (stickMoved && nowMs >= g_nextStickNavMs[dwUserIndex]) {
            if (std::abs(pState->Gamepad.sThumbLY) >= std::abs(pState->Gamepad.sThumbLX)) {
                if (pState->Gamepad.sThumbLY > kDeadzone)  sUp   = true;
                if (pState->Gamepad.sThumbLY < -kDeadzone) sDown = true;
            } else {
                if (pState->Gamepad.sThumbLX < -kDeadzone) sLeft  = true;
                if (pState->Gamepad.sThumbLX > kDeadzone)  sRight = true;
            }
            g_nextStickNavMs[dwUserIndex] = nowMs + 175;
        } else if (!stickMoved) {
            g_nextStickNavMs[dwUserIndex] = 0;
        }

        handleNav(
            ((prs & XINPUT_GAMEPAD_DPAD_UP) != 0)    || sUp,
            ((prs & XINPUT_GAMEPAD_DPAD_DOWN) != 0)  || sDown,
            ((prs & XINPUT_GAMEPAD_DPAD_LEFT) != 0)  || sLeft,
            ((prs & (XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A)) != 0) || sRight,
            (prs & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) != 0,
            (prs & XINPUT_GAMEPAD_Y) != 0,
            (prs & XINPUT_GAMEPAD_B) != 0,
            true,
            false
        );
    }

    pState->Gamepad.wButtons      = 0;
    pState->Gamepad.sThumbLX      = 0;
    pState->Gamepad.sThumbLY      = 0;
    pState->Gamepad.sThumbRX      = 0;
    pState->Gamepad.sThumbRY      = 0;
    pState->Gamepad.bLeftTrigger  = 0;
    pState->Gamepad.bRightTrigger = 0;
    return res;
}

// ============================================================================
// Lightweight Responsive Sparking! ZERO-Themed Overlay (Zero SetCursorPos hacks)
// ============================================================================
static ImU32 u32(const ImVec4& c) {
    return ImGui::ColorConvertFloat4ToU32(c);
}

static void renderBattleFatigueImGui() {
    const ImGuiIO& io = ImGui::GetIO();
    const float vpW = (io.DisplaySize.x > 1.0f) ? io.DisplaySize.x : g_viewportW;
    const float vpH = (io.DisplaySize.y > 1.0f) ? io.DisplaySize.y : g_viewportH;

    // 100% dynamic resolution-independent scale factor (clamped >= 0.65f for Steam Deck)
    const float scale = std::clamp(vpH / 1080.0f, 0.65f, 2.50f);
    auto S  = [scale](float px) -> float { return std::round(px * scale); };
    auto Sf = [scale](float px) -> float { return px * scale; };

    // Proportional centered window (~46% of 16:9 width, ~58% height) with Ultrawide & narrow-screen guards
    const float ref16x9W = vpH * (16.0f / 9.0f);
    const float winW     = std::round(std::min(ref16x9W * 0.46f, vpW * 0.88f));
    const float winH     = std::round(std::clamp(vpH * 0.58f, S(460.0f), vpH * 0.88f));

    // Original Sparking! ZERO Palette
    const ImVec4 colBg         (0.043f, 0.063f, 0.106f, 0.93f); // #0B101B @ 93%
    const ImVec4 colCard       (0.075f, 0.106f, 0.173f, 0.72f);
    const ImVec4 colCardSel    (0.145f, 0.132f, 0.105f, 0.94f);
    const ImVec4 colCyan       (0.161f, 0.714f, 0.965f, 1.00f); // #29B6F6
    const ImVec4 colCyanBorder (0.161f, 0.714f, 0.965f, 0.62f);
    const ImVec4 colAmber      (1.000f, 0.702f, 0.000f, 1.00f); // #FFB300
    const ImVec4 colOnAccent   (0.060f, 0.780f, 0.680f, 1.00f);
    const ImVec4 colOffTrack   (0.165f, 0.200f, 0.275f, 1.00f);
    const ImVec4 colWhite      (0.980f, 0.988f, 1.000f, 1.00f);
    const ImVec4 colSubtle     (0.640f, 0.710f, 0.800f, 1.00f);
    const ImVec4 colMuted      (0.470f, 0.540f, 0.640f, 1.00f);

    // Subtle fullscreen backdrop dimmer
    ImGui::GetBackgroundDrawList()->AddRectFilled(
        ImVec2(0.0f, 0.0f), ImVec2(vpW, vpH), IM_COL32(4, 8, 16, 125));

    // Dynamic per-frame style scaling (never cumulative)
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding   = Sf(12.0f);
    st.WindowBorderSize = std::max(1.0f, Sf(1.5f));
    st.WindowPadding    = ImVec2(S(24.0f), S(20.0f));
    st.Colors[ImGuiCol_WindowBg] = colBg;
    st.Colors[ImGuiCol_Border]   = colCyanBorder;

    ImGui::SetNextWindowPos(ImVec2(vpW * 0.5f, vpH * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Always);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove     | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    if (!ImGui::Begin("##BattleFatigueMenu", nullptr, flags)) {
        ImGui::End();
        return;
    }

    ImDrawList* dl    = ImGui::GetWindowDrawList();
    ImFont*     font  = g_fontMain ? g_fontMain : ImGui::GetFont();
    const ImVec2 wPos = ImGui::GetWindowPos();
    const float  padX = st.WindowPadding.x;
    const float  padY = st.WindowPadding.y;
    const float  x0   = wPos.x + padX;
    const float  x1   = wPos.x + winW - padX;
    const float  inW  = x1 - x0;

    // 3 clean scaled typography sizes (lightweight on dynamic font atlas)
    const float szTitle = S(22.0f);
    const float szBody  = S(16.5f);
    const float szSmall = S(13.5f);

    auto measure = [&](float px, const char* txt) -> ImVec2 {
        return font->CalcTextSizeA(px, FLT_MAX, 0.0f, txt);
    };

    // Subtle top energy accent stripe
    dl->AddRectFilledMultiColor(
        ImVec2(wPos.x + Sf(12.0f), wPos.y + 1.0f),
        ImVec2(wPos.x + winW - Sf(12.0f), wPos.y + 1.0f + std::max(2.0f, S(3.0f))),
        u32(colCyan), u32(colAmber), u32(colAmber), u32(colCyan));

    float y = wPos.y + padY;

    // ------------------------------------------------------------------------
    // 1. HEADER: Title left, version badge right, subtle divider
    // ------------------------------------------------------------------------
    {
        const float r = Sf(7.5f);
        const float cx = x0 + r + Sf(1.0f);
        const float cy = y + szTitle * 0.55f;
        ImVec2 dia[4] = { {cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy} };
        dl->AddConvexPolyFilled(dia, 4, u32(colCyan));
        dl->AddCircleFilled(ImVec2(cx, cy), Sf(2.5f), u32(colAmber));

        dl->AddText(font, szTitle, ImVec2(x0 + S(24.0f), y), u32(colWhite), "BATTLE FATIGUE");

        const char* ver = "v2.2.2";
        const ImVec2 vSz = measure(szSmall, ver);
        const float pW = vSz.x + S(16.0f);
        const float pH = vSz.y + S(6.0f);
        const ImVec2 pMin(x1 - pW, y + (szTitle - pH) * 0.5f);
        const ImVec2 pMax(x1, pMin.y + pH);
        dl->AddRectFilled(pMin, pMax, u32(ImVec4(colCyan.x, colCyan.y, colCyan.z, 0.18f)), pH * 0.5f);
        dl->AddRect(pMin, pMax, u32(ImVec4(colCyan.x, colCyan.y, colCyan.z, 0.50f)), pH * 0.5f, 0, std::max(1.0f, Sf(1.0f)));
        dl->AddText(font, szSmall, ImVec2(pMin.x + S(8.0f), pMin.y + S(3.0f)), u32(colCyan), ver);

        y += szTitle + S(12.0f);
        dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), u32(ImVec4(colCyan.x, colCyan.y, colCyan.z, 0.32f)), std::max(1.0f, Sf(1.0f)));
        y += S(12.0f);
    }

    // ------------------------------------------------------------------------
    // 2. MINIMALIST PILL TABS (Q/E | LB/RB | Click)
    // ------------------------------------------------------------------------
    {
        static const char* kTabs[] = { "General", "Fine Tuning" };
        const float tabH = S(32.0f);
        float tx = x0;
        for (int t = 0; t < 2; ++t) {
            const bool active = (g_activeTab == t);
            const ImVec2 tSz = measure(szBody, kTabs[t]);
            const float tabW = tSz.x + S(28.0f);
            const ImVec2 tMin(tx, y);
            const ImVec2 tMax(tx + tabW, y + tabH);
            const bool hov = ImGui::IsMouseHoveringRect(tMin, tMax);
            if (hov && ImGui::IsMouseClicked(0)) { g_activeTab = t; g_selRow = 0; }

            if (active) {
                dl->AddRectFilled(tMin, tMax, u32(ImVec4(colCyan.x, colCyan.y, colCyan.z, 0.24f)), tabH * 0.5f);
                dl->AddRect(tMin, tMax, u32(colCyan), tabH * 0.5f, 0, std::max(1.2f, Sf(1.4f)));
            } else {
                dl->AddRectFilled(tMin, tMax, u32(hov ? ImVec4(0.12f, 0.16f, 0.24f, 0.85f) : ImVec4(0.08f, 0.11f, 0.18f, 0.65f)), tabH * 0.5f);
                dl->AddRect(tMin, tMax, u32(ImVec4(1.0f, 1.0f, 1.0f, 0.10f)), tabH * 0.5f, 0, std::max(1.0f, Sf(1.0f)));
            }
            dl->AddText(font, szBody,
                        ImVec2(tMin.x + (tabW - tSz.x) * 0.5f, tMin.y + (tabH - tSz.y) * 0.5f),
                        u32(active ? colWhite : colSubtle), kTabs[t]);
            tx += tabW + S(10.0f);
        }

        const char* hint = "Q/E  |  LB/RB";
        const ImVec2 hSz = measure(szSmall, hint);
        dl->AddText(font, szSmall, ImVec2(x1 - hSz.x, y + (tabH - hSz.y) * 0.5f), u32(colMuted), hint);
        y += tabH + S(14.0f);
    }

    // ------------------------------------------------------------------------
    // 3. OPTIONS LIST (Toggle Switches & Numeric Steppers)
    // ------------------------------------------------------------------------
    const float descH   = S(62.0f);
    const float footH   = S(28.0f);
    const float footY   = wPos.y + winH - padY - footH;
    const float descY   = footY - S(10.0f) - descH;
    const float availH  = std::max(S(180.0f), descY - S(12.0f) - y);
    const float rowGap  = S(7.0f);
    const float rowH    = std::min(S(50.0f), std::floor((availH - rowGap * 4.0f) / 5.0f));

    const char* currentDesc = "";

    auto drawCardBase = [&](int idx, const char* label, const char* desc,
                            ImVec2& rMin, ImVec2& rMax, bool& selected) {
        rMin = ImVec2(x0, y);
        rMax = ImVec2(x1, y + rowH);
        selected = (g_selRow == idx);

        if (ImGui::IsMouseHoveringRect(rMin, rMax)) {
            g_selRow = idx;
            selected = true;
        }
        if (selected) currentDesc = desc;

        const float rad = Sf(8.0f);
        dl->AddRectFilled(rMin, rMax, u32(selected ? colCardSel : colCard), rad);
        if (selected) {
            dl->AddRect(rMin, rMax, u32(ImVec4(colAmber.x, colAmber.y, colAmber.z, 0.85f)), rad, 0, std::max(1.2f, Sf(1.5f)));
            const float bw = std::max(3.0f, S(4.0f));
            dl->AddRectFilled(ImVec2(rMin.x + S(5.0f), rMin.y + S(8.0f)),
                              ImVec2(rMin.x + S(5.0f) + bw, rMax.y - S(8.0f)),
                              u32(colAmber), bw * 0.5f);
        } else {
            dl->AddRect(rMin, rMax, u32(ImVec4(1.0f, 1.0f, 1.0f, 0.06f)), rad, 0, std::max(1.0f, Sf(1.0f)));
        }

        const ImVec2 lSz = measure(szBody, label);
        dl->AddText(font, szBody,
                    ImVec2(rMin.x + S(18.0f), rMin.y + (rowH - lSz.y) * 0.5f),
                    u32(selected ? colWhite : ImVec4(0.86f, 0.90f, 0.96f, 1.0f)), label);
        y += rowH + rowGap;
    };

    auto drawToggle = [&](int idx, const char* label, bool val, const char* desc) {
        ImVec2 rMin, rMax;
        bool sel = false;
        drawCardBase(idx, label, desc, rMin, rMax, sel);
        if (ImGui::IsMouseHoveringRect(rMin, rMax) && ImGui::IsMouseClicked(0)) {
            modifyOption(g_activeTab, idx, +1);
        }

        // Modern toggle switch
        const float swW = S(44.0f);
        const float swH = S(22.0f);
        const float rx  = rMax.x - S(16.0f);
        const ImVec2 sMin(rx - swW, rMin.y + (rowH - swH) * 0.5f);
        const ImVec2 sMax(rx, sMin.y + swH);
        dl->AddRectFilled(sMin, sMax, u32(val ? colOnAccent : colOffTrack), swH * 0.5f);
        const float tR = swH * 0.5f - Sf(3.0f);
        const float tX = val ? (sMax.x - swH * 0.5f) : (sMin.x + swH * 0.5f);
        dl->AddCircleFilled(ImVec2(tX, sMin.y + swH * 0.5f), tR, u32(colWhite));

        // Colored status badge
        const char*  bTxt = val ? "ON" : "OFF";
        const ImVec2 bSz  = measure(szSmall, bTxt);
        const float  bW   = S(48.0f);
        const float  bH   = S(22.0f);
        const ImVec2 bMin(sMin.x - S(10.0f) - bW, rMin.y + (rowH - bH) * 0.5f);
        const ImVec2 bMax(bMin.x + bW, bMin.y + bH);
        dl->AddRectFilled(bMin, bMax,
                          u32(val ? ImVec4(0.06f, 0.78f, 0.68f, 0.22f) : ImVec4(0.18f, 0.22f, 0.29f, 0.55f)),
                          Sf(5.0f));
        dl->AddText(font, szSmall,
                    ImVec2(bMin.x + (bW - bSz.x) * 0.5f, bMin.y + (bH - bSz.y) * 0.5f),
                    u32(val ? ImVec4(0.45f, 0.96f, 0.90f, 1.0f) : colSubtle), bTxt);
    };

    auto drawStepper = [&](int idx, const char* label, const char* valStr, float norm01, const char* desc) {
        ImVec2 rMin, rMax;
        bool sel = false;
        drawCardBase(idx, label, desc, rMin, rMax, sel);

        const float ctrlW = S(196.0f);
        const float bSz   = S(26.0f);
        const float rx    = rMax.x - S(16.0f);
        const float lx    = rx - ctrlW;
        const float midY  = rMin.y + rowH * 0.5f;

        const ImVec2 mMin(lx, midY - bSz * 0.5f), mMax(lx + bSz, midY + bSz * 0.5f);
        const ImVec2 pMin(rx - bSz, midY - bSz * 0.5f), pMax(rx, midY + bSz * 0.5f);
        const bool hovM = ImGui::IsMouseHoveringRect(mMin, mMax);
        const bool hovP = ImGui::IsMouseHoveringRect(pMin, pMax);
        if (hovM && ImGui::IsMouseClicked(0)) modifyOption(g_activeTab, idx, -1);
        if (hovP && ImGui::IsMouseClicked(0)) modifyOption(g_activeTab, idx, +1);

        auto drawBtn = [&](const ImVec2& a, const ImVec2& b, const char* sym, bool hov) {
            dl->AddRectFilled(a, b, u32(hov ? ImVec4(colAmber.x, colAmber.y, colAmber.z, 0.28f) : ImVec4(0.11f, 0.16f, 0.25f, 0.90f)), Sf(5.0f));
            dl->AddRect(a, b, u32(hov ? colAmber : ImVec4(colCyan.x, colCyan.y, colCyan.z, 0.35f)), Sf(5.0f), 0, std::max(1.0f, Sf(1.0f)));
            const ImVec2 sSz = measure(szBody, sym);
            dl->AddText(font, szBody, ImVec2(a.x + (bSz - sSz.x) * 0.5f, a.y + (bSz - sSz.y) * 0.5f), u32(hov ? colAmber : colWhite), sym);
        };
        drawBtn(mMin, mMax, "-", hovM);
        drawBtn(pMin, pMax, "+", hovP);

        const float cL = mMax.x + S(8.0f);
        const float cR = pMin.x - S(8.0f);
        const float cW = std::max(S(36.0f), cR - cL);
        const ImVec2 vSz = measure(szBody, valStr);
        dl->AddText(font, szBody, ImVec2(cL + (cW - vSz.x) * 0.5f, rMin.y + S(7.0f)), u32(sel ? colAmber : colWhite), valStr);

        const float barH = std::max(3.0f, S(4.0f));
        const float barY = rMax.y - S(11.0f);
        dl->AddRectFilled(ImVec2(cL, barY), ImVec2(cR, barY + barH), u32(colOffTrack), barH * 0.5f);
        dl->AddRectFilled(ImVec2(cL, barY), ImVec2(cL + std::max(barH, cW * std::clamp(norm01, 0.0f, 1.0f)), barY + barH),
                          u32(sel ? colAmber : colCyan), barH * 0.5f);
    };

    char buf[48] = {};
    if (g_activeTab == 0 && g_bridge.enabled) {
        drawToggle(0, "Enable Battle Fatigue", *g_bridge.enabled,
                   "Triggers the classic BT3 exhausted idle stance when standing still on low HP (F7 toggles live).");
        const int hp = static_cast<int>(std::round(*g_bridge.hpThreshold));
        if (hp >= 1000) std::snprintf(buf, sizeof(buf), "%d,%03d HP", hp / 1000, hp % 1000);
        else            std::snprintf(buf, sizeof(buf), "%d HP", hp);
        drawStepper(1, "HP Threshold", buf, static_cast<float>((*g_bridge.hpThreshold - 1000.0) / 49000.0),
                    "Health limit to trigger the exhausted pose. 10,000 HP matches the final red health bar.");
        drawToggle(2, "Player 1", *g_bridge.enablePlayer1,
                   "Apply the exhausted idle stance to Player 1 when HP is at or below the threshold.");
        drawToggle(3, "Player 2 / CPU", *g_bridge.enablePlayer2,
                   "Apply the exhausted idle stance to Player 2 and CPU opponents when on low HP.");
        drawToggle(4, "Mid-Air Stance", !(*g_bridge.groundOnly),
                   "ON: triggers both on the ground and hovering idle in mid-air. OFF: ground only.");
    } else if (g_bridge.enabled) {
        std::snprintf(buf, sizeof(buf), "%.2f s", g_bridge.idleDelaySec->load());
        drawStepper(0, "Idle Delay", buf, static_cast<float>((*g_bridge.idleDelaySec - 0.10) / 0.30),
                    "Short stabilization wait after stopping movement before entering the exhausted pose (min 0.10s).");
        std::snprintf(buf, sizeof(buf), "%.2f s", g_bridge.airTransitionDelaySec->load());
        drawStepper(1, "Air & Landing Delay", buf, static_cast<float>((*g_bridge.airTransitionDelaySec - 0.10) / 0.50),
                    "Extra grace window after jumping, landing, or fast RT x2 descent to prevent jitter (min 0.10s).");
        drawToggle(2, "F7 Live Hotkey", *g_bridge.enableHotkeys,
                   "Allow pressing F7 during gameplay to toggle Battle Fatigue ON or OFF instantly.");
    }

    // ------------------------------------------------------------------------
    // 4. DESCRIPTION BOX
    // ------------------------------------------------------------------------
    {
        const ImVec2 dMin(x0, descY);
        const ImVec2 dMax(x1, descY + descH);
        dl->AddRectFilled(dMin, dMax, u32(ImVec4(0.055f, 0.082f, 0.140f, 0.90f)), Sf(8.0f));
        dl->AddRect(dMin, dMax, u32(ImVec4(colCyan.x, colCyan.y, colCyan.z, 0.28f)), Sf(8.0f), 0, std::max(1.0f, Sf(1.0f)));
        dl->AddRectFilled(ImVec2(dMin.x + S(6.0f), dMin.y + S(10.0f)),
                          ImVec2(dMin.x + S(9.0f), dMax.y - S(10.0f)),
                          u32(colCyan), Sf(2.0f));
        dl->AddText(font, szSmall, ImVec2(dMin.x + S(18.0f), dMin.y + S(11.0f)),
                    u32(colSubtle), currentDesc, nullptr, inW - S(30.0f));
    }

    // ------------------------------------------------------------------------
    // 5. FOOTER LEGEND + CLICKABLE RESET
    // ------------------------------------------------------------------------
    {
        const char* legend = "Up/Down: Move   Left/Right or A: Change   Q/E or LB/RB: Tabs   R/Y: Reset   Esc/B: Close";
        const ImVec2 lSz = measure(szSmall, legend);
        dl->AddText(font, szSmall, ImVec2(x0, footY + (footH - lSz.y) * 0.5f), u32(colMuted), legend);

        const char* rst = "Reset";
        const ImVec2 rSz = measure(szSmall, rst);
        const float rW = rSz.x + S(18.0f);
        const float rH = S(24.0f);
        const ImVec2 rMin(x1 - rW, footY + (footH - rH) * 0.5f);
        const ImVec2 rMax(x1, rMin.y + rH);
        if (rMin.x > x0 + lSz.x + S(10.0f)) {
            const bool hovR = ImGui::IsMouseHoveringRect(rMin, rMax);
            if (hovR && ImGui::IsMouseClicked(0)) resetDefaults();
            dl->AddRectFilled(rMin, rMax, u32(hovR ? ImVec4(colAmber.x, colAmber.y, colAmber.z, 0.22f) : ImVec4(0.10f, 0.14f, 0.22f, 0.75f)), Sf(5.0f));
            dl->AddRect(rMin, rMax, u32(hovR ? colAmber : ImVec4(1.0f, 1.0f, 1.0f, 0.16f)), Sf(5.0f), 0, std::max(1.0f, Sf(1.0f)));
            dl->AddText(font, szSmall, ImVec2(rMin.x + S(9.0f), rMin.y + (rH - rSz.y) * 0.5f), u32(hovR ? colAmber : colSubtle), rst);
        }
    }

    // Single valid item submission covering content area (zero SetCursorScreenPos calls!)
    ImGui::Dummy(ImVec2(inW, winH - padY * 2.0f));
    ImGui::End();
}

// ============================================================================
// DirectX 12 Present / ExecuteCommandLists / ResizeBuffers Hook
// ============================================================================
struct FrameCtx {
    ID3D12CommandAllocator*     allocator  = nullptr;
    ID3D12Resource*             backBuffer = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{};
    UINT64                      fenceValue = 0; // GPU fence value of the last overlay submit using this allocator
};

static ID3D12Device*              g_d3dDevice   = nullptr;
static ID3D12CommandQueue*        g_cmdQueue    = nullptr;
static ID3D12DescriptorHeap*      g_rtvHeap     = nullptr;
static ID3D12DescriptorHeap*      g_srvHeap     = nullptr;
static ID3D12GraphicsCommandList* g_cmdList     = nullptr;
static std::vector<FrameCtx>      g_frames;
static uint32_t                   g_srvInc      = 0;
static bool                       g_srvUsed[64] = {};
static bool                       g_imguiInit   = false;
static std::mutex                 g_dxMutex;
static ID3D12Fence*               g_fence        = nullptr;
static HANDLE                     g_fenceEvent   = nullptr;
static UINT64                     g_fenceCounter = 0;

// Blocks until the GPU has finished the overlay work tagged with `value` (bounded wait).
// Returns false on timeout so callers can skip touching resources that are still in flight.
static bool waitForFenceValue(UINT64 value, DWORD timeoutMs = 250) {
    if (!g_fence || value == 0) return true;
    if (g_fence->GetCompletedValue() >= value) return true;
    if (!g_fenceEvent) return false;
    if (FAILED(g_fence->SetEventOnCompletion(value, g_fenceEvent))) return false;
    return WaitForSingleObject(g_fenceEvent, timeoutMs) == WAIT_OBJECT_0;
}

static void waitForOverlayGpuIdle() {
    waitForFenceValue(g_fenceCounter, 1000);
}

using FnPresent             = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT);
using FnResizeBuffers       = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using FnExecuteCommandLists = void    (STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

static FnPresent             oPresent             = nullptr;
static FnResizeBuffers       oResizeBuffers       = nullptr;
static FnExecuteCommandLists oExecuteCommandLists = nullptr;

static void srvAlloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
    for (int i = 0; i < 64; ++i) {
        if (!g_srvUsed[i]) {
            g_srvUsed[i] = true;
            auto cpu = g_srvHeap->GetCPUDescriptorHandleForHeapStart();
            auto gpu = g_srvHeap->GetGPUDescriptorHandleForHeapStart();
            cpu.ptr += static_cast<SIZE_T>(i) * g_srvInc;
            gpu.ptr += static_cast<UINT64>(i) * g_srvInc;
            *outCpu = cpu;
            *outGpu = gpu;
            return;
        }
    }
}

static void srvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
    auto base = g_srvHeap->GetCPUDescriptorHandleForHeapStart();
    if (cpu.ptr >= base.ptr && g_srvInc > 0) {
        size_t idx = (cpu.ptr - base.ptr) / g_srvInc;
        if (idx < 64) g_srvUsed[idx] = false;
    }
}

static void releaseRenderTargets() {
    waitForOverlayGpuIdle(); // our last command list may still reference these back buffers
    for (auto& f : g_frames) {
        if (f.backBuffer) { f.backBuffer->Release(); f.backBuffer = nullptr; }
    }
}

static bool createRenderTargets(IDXGISwapChain3* sc) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sc->GetDesc(&sd);
    UINT count = sd.BufferCount;
    if (count == 0 || count > 8) return false;

    if (sd.BufferDesc.Width > 0 && sd.BufferDesc.Height > 0) {
        g_viewportW = static_cast<float>(sd.BufferDesc.Width);
        g_viewportH = static_cast<float>(sd.BufferDesc.Height);
    }

    if (g_frames.size() != count) {
        waitForOverlayGpuIdle();
        for (auto& f : g_frames) {
            if (f.allocator) f.allocator->Release();
            if (f.backBuffer) f.backBuffer->Release();
        }
        g_frames.assign(count, FrameCtx{});
        for (UINT i = 0; i < count; ++i) {
            if (FAILED(g_d3dDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_frames[i].allocator)))) {
                return false;
            }
        }
    }

    if (!g_rtvHeap) {
        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = count;
        rtvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(g_d3dDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_rtvHeap)))) return false;
    }

    UINT rtvInc = g_d3dDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE handle = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < count; ++i) {
        if (FAILED(sc->GetBuffer(i, IID_PPV_ARGS(&g_frames[i].backBuffer)))) return false;
        if (i == 0 && g_frames[0].backBuffer) {
            D3D12_RESOURCE_DESC bd = g_frames[0].backBuffer->GetDesc();
            if (bd.Width > 0 && bd.Height > 0) {
                g_viewportW = static_cast<float>(bd.Width);
                g_viewportH = static_cast<float>(bd.Height);
            }
        }
        g_d3dDevice->CreateRenderTargetView(g_frames[i].backBuffer, nullptr, handle);
        g_frames[i].rtvHandle = handle;
        handle.ptr += rtvInc;
    }
    return true;
}

static void loadCleanFont(ImGuiIO& io) {
    char winDir[MAX_PATH] = {};
    UINT len = GetWindowsDirectoryA(winDir, MAX_PATH);
    auto tryLoad = [&](const char* rel) -> ImFont* {
        if (len == 0 || len >= MAX_PATH - 32) return nullptr;
        char full[MAX_PATH] = {};
        std::snprintf(full, sizeof(full), "%s\\Fonts\\%s", winDir, rel);
        if (GetFileAttributesA(full) == INVALID_FILE_ATTRIBUTES) return nullptr;
        return io.Fonts->AddFontFromFileTTF(full, 18.0f);
    };

    g_fontMain = tryLoad("seguisb.ttf");
    if (!g_fontMain) g_fontMain = tryLoad("segoeui.ttf");
    if (!g_fontMain) g_fontMain = tryLoad("arial.ttf");
    if (!g_fontMain) g_fontMain = io.Fonts->AddFontDefault();
    io.FontDefault = g_fontMain;
}

static bool initImGuiDX12(IDXGISwapChain3* sc) {
    if (!g_cmdQueue) return false;
    if (FAILED(sc->GetDevice(IID_PPV_ARGS(&g_d3dDevice))) || !g_d3dDevice) return false;

    DXGI_SWAP_CHAIN_DESC sd{};
    sc->GetDesc(&sd);
    g_gameHwnd = sd.OutputWindow;

    if (!createRenderTargets(sc)) return false;

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 64;
    srvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g_d3dDevice->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_srvHeap)))) return false;
    g_srvInc = g_d3dDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    if (FAILED(g_d3dDevice->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_frames[0].allocator, nullptr, IID_PPV_ARGS(&g_cmdList)))) {
        return false;
    }
    g_cmdList->Close();

    if (FAILED(g_d3dDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) return false;
    g_fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (!g_fenceEvent) return false;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    loadCleanFont(io);

    ImGui_ImplWin32_Init(g_gameHwnd);

    ImGui_ImplDX12_InitInfo initInfo{};
    initInfo.Device               = g_d3dDevice;
    initInfo.CommandQueue         = g_cmdQueue;
    initInfo.NumFramesInFlight    = static_cast<int>(sd.BufferCount);
    initInfo.RTVFormat            = sd.BufferDesc.Format;
    initInfo.DSVFormat            = DXGI_FORMAT_UNKNOWN;
    initInfo.SrvDescriptorHeap    = g_srvHeap;
    initInfo.SrvDescriptorAllocFn = &srvAlloc;
    initInfo.SrvDescriptorFreeFn  = &srvFree;
    if (!ImGui_ImplDX12_Init(&initInfo)) return false;

    if (g_gameHwnd && !oWndProc) {
        oWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hkWndProc)));
    }

    g_imguiInit = true;
    if (g_bridge.logFn) {
        g_bridge.logFn(true, "ImGui DX12 overlay ready (%.0fx%.0f, buffers=%u, fmt=%d)",
                       g_viewportW, g_viewportH, sd.BufferCount, static_cast<int>(sd.BufferDesc.Format));
    }
    return true;
}

static void STDMETHODCALLTYPE hkExecuteCommandLists(ID3D12CommandQueue* queue, UINT num, ID3D12CommandList* const* lists) {
    if (!g_cmdQueue && queue) {
        D3D12_COMMAND_QUEUE_DESC desc = queue->GetDesc();
        if (desc.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            g_cmdQueue = queue;
        }
    }
    oExecuteCommandLists(queue, num, lists);
}

static HRESULT STDMETHODCALLTYPE hkResizeBuffers(IDXGISwapChain3* sc, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    std::lock_guard<std::mutex> lk(g_dxMutex);
    if (w > 0 && h > 0) {
        g_viewportW = static_cast<float>(w);
        g_viewportH = static_cast<float>(h);
    }
    if (g_imguiInit) releaseRenderTargets();
    return oResizeBuffers(sc, count, w, h, fmt, flags);
}

static bool g_f6PrevDown = false;

static HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain3* sc, UINT sync, UINT flags) {
    flushPendingSave();
    bool f6Now = (GetAsyncKeyState(VK_F6) & 0x8000) != 0 && isGameForeground();
    if (f6Now && !g_f6PrevDown) {
        if (isMenuOpen()) closeMenu();
        else              openMenu();
    }
    g_f6PrevDown = f6Now;

    if (isMenuOpen() && g_cmdQueue) {
        std::lock_guard<std::mutex> lk(g_dxMutex);
        if (!g_imguiInit) {
            initImGuiDX12(sc);
        }
        if (g_imguiInit) {
            UINT idx = sc->GetCurrentBackBufferIndex();
            if (idx < g_frames.size()) {
                if (!g_frames[idx].backBuffer) createRenderTargets(sc);
                FrameCtx& fc = g_frames[idx];
                // Never reset an allocator the GPU may still be executing (prevents DEVICE_REMOVED
                // with frame generation / deep frame queues). On timeout, skip the overlay this frame.
                if (fc.backBuffer && fc.allocator && g_cmdList && waitForFenceValue(fc.fenceValue)) {
                    ImGui_ImplDX12_NewFrame();
                    ImGui_ImplWin32_NewFrame();

                    ImGuiIO& io = ImGui::GetIO();
                    if (g_viewportW > 1.0f && g_viewportH > 1.0f) {
                        if (io.DisplaySize.x > 1.0f && io.DisplaySize.y > 1.0f &&
                            (std::fabs(io.DisplaySize.x - g_viewportW) > 1.0f || std::fabs(io.DisplaySize.y - g_viewportH) > 1.0f)) {
                            if (io.MousePos.x > -FLT_MAX && io.MousePos.y > -FLT_MAX) {
                                io.MousePos.x *= (g_viewportW / io.DisplaySize.x);
                                io.MousePos.y *= (g_viewportH / io.DisplaySize.y);
                            }
                        }
                        io.DisplaySize = ImVec2(g_viewportW, g_viewportH);
                    }

                    ImGui::NewFrame();
                    renderBattleFatigueImGui();
                    ImGui::Render();

                    fc.allocator->Reset();
                    g_cmdList->Reset(fc.allocator, nullptr);

                    D3D12_RESOURCE_BARRIER barrier{};
                    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    barrier.Transition.pResource   = fc.backBuffer;
                    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
                    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
                    g_cmdList->ResourceBarrier(1, &barrier);

                    g_cmdList->OMSetRenderTargets(1, &fc.rtvHandle, FALSE, nullptr);
                    g_cmdList->SetDescriptorHeaps(1, &g_srvHeap);
                    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_cmdList);

                    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
                    g_cmdList->ResourceBarrier(1, &barrier);

                    g_cmdList->Close();
                    ID3D12CommandList* cl = g_cmdList;
                    oExecuteCommandLists(g_cmdQueue, 1, &cl);
                    if (g_fence && SUCCEEDED(g_cmdQueue->Signal(g_fence, g_fenceCounter + 1))) {
                        fc.fenceValue = ++g_fenceCounter;
                    }
                }
            }
        }
    }
    return oPresent(sc, sync, flags);
}

static bool installDX12Hooks(const ConfigBridge& bridge) {
    g_bridge = bridge;

    HMODULE xmod = GetModuleHandleA("xinput1_4.dll");
    if (!xmod) xmod = LoadLibraryA("xinput1_4.dll");
    if (!xmod) xmod = LoadLibraryA("xinput1_3.dll");
    if (xmod) {
        void* fnXI = reinterpret_cast<void*>(GetProcAddress(xmod, "XInputGetState"));
        if (fnXI) {
            MH_CreateHook(fnXI, reinterpret_cast<void*>(&hkXInputGetState), reinterpret_cast<void**>(&oXInputGetState));
        }
    }

    WNDCLASSEXA wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = DefWindowProcA;
    wc.hInstance     = GetModuleHandleA(nullptr);
    wc.lpszClassName = "BFDummyDX12Wnd";
    RegisterClassExA(&wc);
    HWND dummyWnd = CreateWindowExA(0, wc.lpszClassName, "", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummyWnd) return false;

    HMODULE d3d12Mod = GetModuleHandleA("d3d12.dll");
    if (!d3d12Mod) d3d12Mod = LoadLibraryA("d3d12.dll");
    HMODULE dxgiMod  = GetModuleHandleA("dxgi.dll");
    if (!dxgiMod) dxgiMod = LoadLibraryA("dxgi.dll");

    auto pCreateDevice = d3d12Mod ? reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(reinterpret_cast<void*>(GetProcAddress(d3d12Mod, "D3D12CreateDevice"))) : nullptr;
    using FnCreateDXGIFactory = HRESULT (WINAPI*)(REFIID, void**);
    auto pCreateFactory = dxgiMod ? reinterpret_cast<FnCreateDXGIFactory>(reinterpret_cast<void*>(GetProcAddress(dxgiMod, "CreateDXGIFactory1"))) : nullptr;

    IDXGIFactory4* factory = nullptr;
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGISwapChain* sc = nullptr;
    bool ok = false;

    if (pCreateDevice && pCreateFactory &&
        SUCCEEDED(pCreateFactory(IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(pCreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) {
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (SUCCEEDED(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) {
            DXGI_SWAP_CHAIN_DESC sd{};
            sd.BufferCount       = 2;
            sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.SwapEffect        = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sd.OutputWindow      = dummyWnd;
            sd.SampleDesc.Count  = 1;
            sd.Windowed          = TRUE;
            if (SUCCEEDED(factory->CreateSwapChain(queue, &sd, &sc))) {
                void** scVt = *reinterpret_cast<void***>(sc);
                void** qVt  = *reinterpret_cast<void***>(queue);
                MH_CreateHook(scVt[8],  reinterpret_cast<void*>(&hkPresent),             reinterpret_cast<void**>(&oPresent));
                MH_CreateHook(scVt[13], reinterpret_cast<void*>(&hkResizeBuffers),       reinterpret_cast<void**>(&oResizeBuffers));
                MH_CreateHook(qVt[10],  reinterpret_cast<void*>(&hkExecuteCommandLists), reinterpret_cast<void**>(&oExecuteCommandLists));
                MH_EnableHook(MH_ALL_HOOKS);
                ok = true;
                if (g_bridge.logFn) g_bridge.logFn(true, "DX12 hooks installed (Present=%p, Resize=%p, Exec=%p)", scVt[8], scVt[13], qVt[10]);
            }
        }
    }

    if (sc)      sc->Release();
    if (queue)   queue->Release();
    if (dev)     dev->Release();
    if (factory) factory->Release();
    DestroyWindow(dummyWnd);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    return ok;
}

static void shutdown() {
    closeMenu();
    flushPendingSave(true);
    if (g_gameHwnd && oWndProc) {
        SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(oWndProc));
        oWndProc = nullptr;
    }
}

} // namespace BFOverlay
