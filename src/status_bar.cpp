#include "status_bar.h"
#include "ime_state.h"
#include <algorithm>
#include <windowsx.h>
#include <cmath>

static const wchar_t* kClassName = L"TongyuStatusBar";

// 枚举所有同类窗口，隐藏别的进程的那份（跨进程 ShowWindowAsync，不阻塞目标线程）
// 必须先用类名过滤：否则会把桌面 Progman / 任务栏 Shell_TrayWnd / 所有其他软件窗口一起隐藏，导致黑屏
static BOOL CALLBACK HideForeignBarProc(HWND h, LPARAM lp) {
    wchar_t cls[64] = {};
    if (GetClassNameW(h, cls, 64) != 0 && wcscmp(cls, kClassName) != 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != (DWORD)lp) ShowWindowAsync(h, SW_HIDE);
    return TRUE;
}

void HideForeignStatusBars(DWORD ownPid) {
    EnumWindows(HideForeignBarProc, (LPARAM)ownPid);
}

// 隐藏所有进程的状态栏（lp=0 时 HideForeignBarProc 会隐藏所有 pid!=0 的同类窗口，
// 包括本进程自己；只按类名过滤，不碰桌面/任务栏/其他软件）
static BOOL CALLBACK HideAllBarProc(HWND h, LPARAM) {
    wchar_t cls[64] = {};
    if (GetClassNameW(h, cls, 64) != 0 && wcscmp(cls, kClassName) == 0)
        ShowWindowAsync(h, SW_HIDE);
    return TRUE;
}
void HideAllStatusBars() {
    EnumWindows(HideAllBarProc, 0);
}

// 当前工具条背景色：图标里的"挖空"必须用同色，否则夜间模式会露白块
static COLORREF g_barBg = RGB(255, 255, 255);

// 按钮数量与尺寸（v32：文字标示，各按钮宽度按文字长短；
// v36：删全角/半角；v49：删中文/英文标点按钮，老板确认无用）
static const int kBtnCount = 4;
static const int kBtnH     = 26;   // 按钮高度
static const int kBtnW[kBtnCount] = { 28, 38, 38, 38 };  // 中 / 设置 / 表情 / 工具
static const int kPad      = 6;    // 内边距
static const int kGap      = 2;    // 按钮间距
static const int kHeight   = kBtnH + kPad * 2;   // 工具条高度

// 第 idx 个按钮的左边界
static int BtnX(int idx) {
    int x = kPad;
    for (int i = 0; i < idx && i < kBtnCount; ++i) x += kBtnW[i] + kGap;
    return x;
}

int StatusBar::BarWidth() {
    int w = kPad * 2 + (kBtnCount - 1) * kGap;
    for (int i = 0; i < kBtnCount; ++i) w += kBtnW[i];
    return w;
}

// 按钮索引（v49：去掉 BTN_PUNCT，标点开关只保留在设置窗口里）
enum {
    BTN_CNEN = 0,      // 中英切换
    BTN_SETTINGS,      // 设置
    BTN_EMOJI,         // 表情
    BTN_MORE,          // 工具
};

StatusBar::StatusBar() {}
StatusBar::~StatusBar() { if (hwnd_) DestroyWindow(hwnd_); }

bool StatusBar::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    RegisterClassExW(&wc);
    int w = BarWidth();
    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kClassName, L"同宇输入法",
        WS_POPUP | WS_BORDER,
        0, 0, w, kHeight + 2, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;
    // 圆角造型：用 SetWindowRgn 把窗口切成圆角矩形
    RECT rc;
    GetWindowRect(hwnd_, &rc);
    int ww = rc.right - rc.left, hh = rc.bottom - rc.top;
    HRGN rgn = CreateRoundRectRgn(0, 0, ww + 1, hh + 1, 14, 14);
    SetWindowRgn(hwnd_, rgn, TRUE);   // 系统接管该 region
    return true;
}

void StatusBar::Show(int x, int y) {
    // v30：激活线程退出会销毁它创建的窗口；旧 hwnd_ 失效后 SetWindowPos 静默失败 → 重建
    if (!hwnd_ || !IsWindow(hwnd_)) {
        hwnd_ = nullptr;
        if (!Create(hInst_)) return;
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void StatusBar::Hide() {
    if (hwnd_ && IsWindow(hwnd_) && visible_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

// 显示守卫：窗口被别的进程 HideAllStatusBars 藏掉后，若本进程仍在激活态则自动恢复
static const UINT_PTR kGuardTimerId = 1;
static const UINT kGuardStepMs = 200;
static const int kGuardChecks = 5;   // 5 × 200ms ≈ 1 秒覆盖

void StatusBar::ArmShowGuard(std::function<bool()> stillWanted) {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    guard_ = std::move(stillWanted);
    guardLeft_ = kGuardChecks;
    SetTimer(hwnd_, kGuardTimerId, kGuardStepMs, nullptr);
}

void StatusBar::Refresh() {
    if (hwnd_ && IsWindow(hwnd_) && visible_) InvalidateRect(hwnd_, nullptr, TRUE);
}

// ---------- 图标绘制 ----------

void StatusBar::DrawIcon(HDC dc, int idx, int cx, int cy, bool active, bool hover) {
    // v32：图形符号改成中文文字标示（老板反馈图标看不懂）
    const COLORREF accent = RGB(0, 120, 215);   // v36：删皮肤(无入口)，固定经典蓝
    bool night = ImeState::NightMode();
    COLORREF c = active ? accent : (night ? RGB(175, 175, 175) : RGB(140, 140, 140));
    if (hover) c = accent;   // 悬停提示可点击

    const wchar_t* label = L"";
    switch (idx) {
    case BTN_CNEN:      label = ImeState::ChineseMode() ? L"中" : L"英"; break;
    case BTN_SETTINGS:  label = L"设置"; break;
    case BTN_EMOJI:     label = L"表情"; break;
    case BTN_MORE:      label = L"工具"; break;
    }

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    HFONT f = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, 0, 0, L"Microsoft YaHei");
    HGDIOBJ old = SelectObject(dc, f);
    RECT r = { cx - kBtnW[idx] / 2, cy - 13, cx + kBtnW[idx] / 2, cy + 13 };
    DrawTextW(dc, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(f);
}

void StatusBar::Paint(HDC dc) {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    // 夜间模式：深色工具条 + 浅色图标
    bool night = ImeState::NightMode();
    g_barBg = night ? RGB(43, 43, 43) : RGB(255, 255, 255);
    COLORREF idleFg = night ? RGB(170, 170, 170) : RGB(140, 140, 140);
    HBRUSH bg = CreateSolidBrush(g_barBg);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    // 底部品牌色分隔线
    RECT line = {0, rc.bottom - 1, rc.right, rc.bottom};
    HBRUSH lb = CreateSolidBrush(RGB(0, 120, 215));   // v36：固定经典蓝
    FillRect(dc, &line, lb);
    DeleteObject(lb);

    for (int i = 0; i < kBtnCount; i++) {
        int bx = BtnX(i);
        int by = kPad;
        int bw = kBtnW[i];
        int bh = kBtnH;
        int cx = bx + bw / 2;
        int cy = by + bh / 2;

        // 悬停/按下高亮底
        if (i == hoverIdx_ || i == pressedIdx_) {
            COLORREF hc = night ? RGB(60, 60, 60) : RGB(235, 242, 252);
            if (i == pressedIdx_) hc = night ? RGB(85, 85, 85) : RGB(210, 225, 245);
            HBRUSH hb = CreateSolidBrush(hc);
            RECT hr = { bx, by, bx + bw, by + bh };
            FillRect(dc, &hr, hb);
            DeleteObject(hb);
        }

        // 每个图标的"激活"语义
        bool active = false;
        switch (i) {
        case BTN_CNEN:      active = ImeState::ChineseMode(); break;
        default: break;
        }
        DrawIcon(dc, i, cx, cy, active, i == hoverIdx_);
    }
}

LRESULT CALLBACK StatusBar::WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)l;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    StatusBar* self = (StatusBar*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!self) return DefWindowProcW(h, msg, w, l);
    switch (msg) {
    case WM_TIMER: {
        if (w == kGuardTimerId) {
            // 仍处于激活态却被藏了（被旧进程 Deactivate 的全局隐藏误伤）→ 重新显示
            if (self->guard_ && self->guard_()) {
                if (!IsWindowVisible(h)) {
                    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                    self->visible_ = true;
                    InvalidateRect(h, nullptr, TRUE);
                }
                if (--self->guardLeft_ > 0) return 0;
            }
            KillTimer(h, kGuardTimerId);
            self->guardLeft_ = 0;
            return 0;
        }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        self->Paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        // PrintWindow 会发 WM_PRINTCLIENT；不处理的话截图会丢图元
        HDC dc = (HDC)w;
        if (dc) self->Paint(dc);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        int idx = -1;
        for (int i = 0; i < kBtnCount; i++) {
            int bx = BtnX(i);
            if (x >= bx && x < bx + kBtnW[i] && y >= kPad && y < kPad + kBtnH) { idx = i; break; }
        }
        if (idx != self->hoverIdx_) {
            self->hoverIdx_ = idx;
            InvalidateRect(h, nullptr, FALSE);
            TRACKMOUSEEVENT tme = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE: {
        self->hoverIdx_ = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        for (int i = 0; i < kBtnCount; i++) {
            int bx = BtnX(i);
            if (x >= bx && x < bx + kBtnW[i] && y >= kPad && y < kPad + kBtnH) {
                self->pressedIdx_ = i;
                SetCapture(h);
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        int idx = self->pressedIdx_;
        self->pressedIdx_ = -1;
        ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        // v30：只有松手仍在原按钮上才算点击，拖出按钮再松手不触发
        if (idx >= 0 && self->OnButton) {
            int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
            int bx = BtnX(idx);
            if (x >= bx && x < bx + kBtnW[idx] && y >= kPad && y < kPad + kBtnH)
                self->OnButton(idx);
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;   // 自己画背景
    }
    return DefWindowProcW(h, msg, w, l);
}
