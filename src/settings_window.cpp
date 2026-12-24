#include "settings_window.h"
#include "chinese_convert.h"
#include "ime_state.h"
#include "uv_mode.h"
#include "version.h"
#include "log.h"
#include <commctrl.h>

static const wchar_t* kClassName = L"TongyuSettings";
static const int ID_RADIO0 = 1001, ID_RADIO1 = 1002, ID_RADIO2 = 1003;
static const int ID_CLOSE = 1004, ID_HANDWRITE = 1005;
static const int ID_NIGHT = 1006, ID_PUNCT = 1007;
static const int ID_UHELP = 1008, ID_VHELP = 1009, ID_ABOUT = 1010;
static const int ID_TXT0 = 1011, ID_TXT1 = 1012, ID_TXT2 = 1013;

static const int WIN_W = 360, WIN_H = 360;   // v36：删全/半角提示行后收紧

static void UpdateToggleLabels(HWND h) {
    wchar_t buf[64];
    wsprintfW(buf, L"夜间模式：%s", ImeState::NightMode() ? L"开" : L"关");
    SetWindowTextW(GetDlgItem(h, ID_NIGHT), buf);
    wsprintfW(buf, L"中文标点：%s", ImeState::ChinesePunct() ? L"开" : L"关");
    SetWindowTextW(GetDlgItem(h, ID_PUNCT), buf);
}

SettingsWindow::SettingsWindow() {}
SettingsWindow::~SettingsWindow() {
    if (hwnd_) DestroyWindow(hwnd_);
    if (font_) { DeleteObject(font_); font_ = nullptr; }
}

bool SettingsWindow::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&wc);
    // 通过 lpCreateParams 传入 this，WM_NCCREATE 时取出并写入 GWLP_USERDATA
    // （不能等 CreateWindowExW 返回后再写——WM_CREATE 在返回前就发了）
    // NOACTIVATE：输入法弹出面板不抢输入框焦点
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kClassName, L"同宇输入法设置", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_BORDER,
        0, 0, WIN_W, WIN_H, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;
    return true;
}

LRESULT CALLBACK SettingsWindow::WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)l;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    SettingsWindow* self = (SettingsWindow*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!self) return DefWindowProcW(h, msg, w, l);
    switch (msg) {
    case WM_CREATE: {
        HFONT font = CreateFontW(18, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, 0, 0, 0, 0, L"Microsoft YaHei");
        self->font_ = font;   // v51：记下来，窗口销毁时释放
        int mode = ChineseConvert::Mode();
        CreateWindowW(L"Button", L"简体（默认）", WS_CHILD|WS_VISIBLE|BS_AUTORADIOBUTTON,
            20, 16, 300, 28, h, (HMENU)ID_RADIO0, self->hInst_, nullptr);
        CreateWindowW(L"Button", L"候选简体 / 上屏繁体", WS_CHILD|WS_VISIBLE|BS_AUTORADIOBUTTON,
            20, 50, 300, 28, h, (HMENU)ID_RADIO1, self->hInst_, nullptr);
        CreateWindowW(L"Button", L"候选与上屏都繁体", WS_CHILD|WS_VISIBLE|BS_AUTORADIOBUTTON,
            20, 84, 300, 28, h, (HMENU)ID_RADIO2, self->hInst_, nullptr);
        CheckRadioButton(h, ID_RADIO0, ID_RADIO2, ID_RADIO0 + mode);
        CreateWindowW(L"Static", L"手写输入：Ctrl + . 打开手写面板", WS_CHILD|WS_VISIBLE|SS_LEFT,
            20, 118, 330, 22, h, (HMENU)ID_TXT0, self->hInst_, nullptr);
        CreateWindowW(L"Static", L"查字典：  Ctrl + ; 查当前候选字", WS_CHILD|WS_VISIBLE|SS_LEFT,
            20, 142, 330, 22, h, (HMENU)ID_TXT1, self->hInst_, nullptr);
        CreateWindowW(L"Static", L"中英切换：Shift 空按；大写：Caps Lock", WS_CHILD|WS_VISIBLE|SS_LEFT,
            20, 166, 330, 22, h, (HMENU)ID_TXT2, self->hInst_, nullptr);
        // v33：原本在“工具”菜单里的功能全部归到设置
        CreateWindowW(L"Button", L"夜间模式：关", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
            20, 198, 150, 30, h, (HMENU)ID_NIGHT, self->hInst_, nullptr);
        CreateWindowW(L"Button", L"中文标点：开", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
            190, 198, 150, 30, h, (HMENU)ID_PUNCT, self->hInst_, nullptr);
        CreateWindowW(L"Button", L"U 模式（五笔画）", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
            20, 234, 150, 30, h, (HMENU)ID_UHELP, self->hInst_, nullptr);
        CreateWindowW(L"Button", L"V 模式（符号）", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
            190, 234, 150, 30, h, (HMENU)ID_VHELP, self->hInst_, nullptr);
        CreateWindowW(L"Button", L"关于同宇输入法", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
            20, 270, 150, 30, h, (HMENU)ID_ABOUT, self->hInst_, nullptr);
        CreateWindowW(L"Button", L"关闭", WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
            190, 270, 150, 30, h, (HMENU)ID_CLOSE, self->hInst_, nullptr);
        // 统一字体
        for (int id = ID_RADIO0; id <= ID_TXT2; ++id) {
            HWND c = GetDlgItem(h, id);
            if (c) SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
        }
        UpdateToggleLabels(h);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id >= ID_RADIO0 && id <= ID_RADIO2) {
            ChineseConvert::SetMode(id - ID_RADIO0);
        } else if (id == ID_NIGHT) {
            ImeState::SetNightMode(!ImeState::NightMode());
            UpdateToggleLabels(h);
            if (self->OnStateChanged) self->OnStateChanged();
        } else if (id == ID_PUNCT) {
            // v37：英文模式下点「中文标点」= 切回中文并开中文标点，不做无效点击
            if (!ImeState::ChineseMode()) {
                ImeState::SetChineseMode(true);
                ImeState::SetChinesePunct(true);
            } else {
                ImeState::SetChinesePunct(!ImeState::ChinesePunct());
            }
            UpdateToggleLabels(h);
            if (self->OnStateChanged) self->OnStateChanged();
        } else if (id == ID_UHELP) {
            MessageBoxW(h, UvMode::UHelp(), L"U 模式 · 五笔画", MB_OK | MB_ICONINFORMATION);
        } else if (id == ID_VHELP) {
            MessageBoxW(h, UvMode::VHelp(), L"V 模式 · 符号/金额", MB_OK | MB_ICONINFORMATION);
        } else if (id == ID_ABOUT) {
            MessageBoxW(h, L"同宇输入法 " TONGYU_VER L"\n\n"
                           L"原生 C++ TSF 输入法 · 本地运行 · 不联网\n"
                           L"词库 55 万条 · U/V 模式 · 习惯记忆 · 手写 · 字彙字典",
                        L"关于同宇输入法", MB_OK | MB_ICONINFORMATION);
        } else if (id == ID_CLOSE) {
            self->Hide();
            if (self->OnClose) self->OnClose();
        }
        return 0;
    }
    case WM_CLOSE:
        self->Hide();
        if (self->OnClose) self->OnClose();
        return 0;
    case WM_NCDESTROY:
        if (self->font_) { DeleteObject(self->font_); self->font_ = nullptr; }
        self->hwnd_ = nullptr;
        return DefWindowProcW(h, msg, w, l);
    }
    return DefWindowProcW(h, msg, w, l);
}

void SettingsWindow::Show(int x, int y) {
    // v30：TSF 激活线程退出会连带销毁它创建的窗口，旧 hwnd_ 失效后 SetWindowPos 静默失败
    // → 表现为“设置窗不是每次都能出来”。失效就重新创建。
    if (!hwnd_ || !IsWindow(hwnd_)) {
        hwnd_ = nullptr;
        if (!Create(hInst_)) { tyLog("设置窗 Show: Create 失败"); return; }
        tyLog("设置窗 Show: 已重建窗口");
    }
    UpdateToggleLabels(hwnd_);
    // v30：尺寸与 Create 保持一致，且按工作区（避开任务栏和状态栏）定位，
    // 不要盖住右下角状态栏让扳手点不到。
    RECT wa = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int maxY = wa.bottom - WIN_H - 44;   // 44 = 状态栏高度 + 边框留白
    if (x + WIN_W > wa.right) x = wa.right - WIN_W - 8;
    if (y > maxY) y = maxY;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, WIN_W, WIN_H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
    InvalidateRect(hwnd_, nullptr, TRUE);
    tyLog("设置窗 Show (%d,%d) ok=%d", x, y, IsWindowVisible(hwnd_) ? 1 : 0);
}
void SettingsWindow::Hide() {
    if (hwnd_ && IsWindow(hwnd_) && visible_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}
