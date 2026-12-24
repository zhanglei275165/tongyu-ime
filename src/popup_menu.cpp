#include "popup_menu.h"
#include <windowsx.h>

namespace Popup {

int ShowMenu(HWND owner, int x, int y, const std::vector<MenuItem>& items) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return 0;
    int id = 1000;
    std::vector<int> cmdMap;
    cmdMap.push_back(0);   // 占位，与 items 下标对齐
    for (size_t i = 0; i < items.size(); ++i) {
        const MenuItem& it = items[i];
        if (it.separator) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            cmdMap.push_back(0);
            continue;
        }
        UINT flags = MF_STRING;
        if (it.checked) flags |= MF_CHECKED;
        AppendMenuW(menu, flags, (UINT)id, it.text.c_str());
        cmdMap.push_back(it.cmd);
        ++id;
    }
    // 让菜单在屏幕内
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (x + 180 > sw) x = sw - 180;
    if (y + 200 > sh) y = sh - 200;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    SetForegroundWindow(owner);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                              x, y, 0, owner, nullptr);
    DestroyMenu(menu);
    if (cmd == 0) return 0;
    // cmdMap 从 1 开始对应第一个菜单项
    int idx = (int)cmd - 1000;
    if (idx < 0 || idx >= (int)cmdMap.size()) return 0;
    return cmdMap[idx + 1];
}

} // namespace Popup

// ---------------- 表情面板 ----------------

static const wchar_t* kEmojiClass = L"TongyuEmojiPanel";
static const int kCell = 34;      // 每格尺寸
static const int kCols = 10;      // 每行列数

EmojiPanel::EmojiPanel() {
    // 常用 emoji：表情 + 手势 + 符号，覆盖日常够用
    static const wchar_t* kList[] = {
        L"\U0001F600", L"\U0001F601", L"\U0001F602", L"\U0001F603", L"\U0001F604",
        L"\U0001F605", L"\U0001F606", L"\U0001F607", L"\U0001F608", L"\U0001F609",
        L"\U0001F60A", L"\U0001F60B", L"\U0001F60C", L"\U0001F60D", L"\U0001F60E",
        L"\U0001F60F", L"\U0001F610", L"\U0001F611", L"\U0001F612", L"\U0001F613",
        L"\U0001F614", L"\U0001F615", L"\U0001F616", L"\U0001F617", L"\U0001F618",
        L"\U0001F619", L"\U0001F61A", L"\U0001F61B", L"\U0001F61C", L"\U0001F61D",
        L"\U0001F61E", L"\U0001F61F", L"\U0001F620", L"\U0001F621", L"\U0001F622",
        L"\U0001F623", L"\U0001F624", L"\U0001F625", L"\U0001F626", L"\U0001F627",
        L"\U0001F628", L"\U0001F62A", L"\U0001F62B", L"\U0001F62C", L"\U0001F62D",
        L"\U0001F62E", L"\U0001F62F", L"\U0001F630", L"\U0001F631", L"\U0001F632",
        L"\U0001F633", L"\U0001F634", L"\U0001F635", L"\U0001F636", L"\U0001F637",
        L"\U0001F638", L"\U0001F639", L"\U0001F63A", L"\U0001F63B", L"\U0001F63C",
        L"\U0001F63D", L"\U0001F63E", L"\U0001F63F", L"\U0001F640", L"\U0001F641",
        L"\U0001F642", L"\U0001F643", L"\U0001F644", L"\U0001F645", L"\U0001F646",
        L"\U0001F647", L"\U0001F648", L"\U0001F649", L"\U0001F64A", L"\U0001F64B",
        L"\U0001F64C", L"\U0001F64D", L"\U0001F64E", L"\U0001F64F", L"\U0001F680",
        L"\U0001F681", L"\U0001F682", L"\U0001F683", L"\U0001F684", L"\U0001F685",
        L"\U0001F686", L"\U0001F687", L"\U0001F688", L"\U0001F689", L"\U0001F68A",
        L"\U0001F68B", L"\U0001F68C", L"\U0001F68D", L"\U0001F68E", L"\U0001F68F",
        L"\U0001F690", L"\U0001F691", L"\U0001F692", L"\U0001F693", L"\U0001F694",
        L"\U0001F695", L"\U0001F696", L"\U0001F697", L"\U0001F698", L"\U0001F699",
        L"\U0001F44D", L"\U0001F44E", L"\U0001F44F", L"\U0001F44C", L"\U0001F44B",
        L"\U0001F44A", L"\U0001F450", L"\U0001F44D", L"\U0001F4AA", L"\U0001F4A9",
        L"\U0001F4A4", L"\U0001F4A7", L"\U0001F4A8", L"\U0001F4A5", L"\U0001F4AF",
        L"\U0001F4A6", L"\U0001F4A3", L"\U0001F4AC", L"\U0001F4A2", L"\U0001F4D6",
        L"\U0001F4DD", L"\U0001F4C8", L"\U0001F4C9", L"\U0001F4CA", L"\U0001F4CB",
        L"\U0001F4CC", L"\U0001F4CE", L"\U0001F4D7", L"\U0001F4E2", L"\U0001F4E3",
        L"\U0001F4EF", L"\U0001F514", L"\U0001F515", L"\U0001F4E1", L"\U0001F4E0",
        L"\U0001F525", L"\U0001F4A1", L"\U0001F4A2", L"\U0001F680", L"\U0001F6A2",
        L"\U0001F6B2", L"\U0001F6A5", L"\U0001F6B6", L"\U0001F6B8", L"\U0001F6BF",
        L"\U0001F6D1", L"\U0001F6D2", L"\U0001F6E0", L"\U0001F9E0", L"\U0001F9EA",
        L"\U00002724", L"\U00002728", L"\U00002605", L"\U0001F321", L"\U0001F32C",
        L"\U0001F324", L"\U0001F325", L"\U0001F326", L"\U0001F327", L"\U0001F328",
        L"\U0001F329", L"\U0001F32A", L"\U0001F32B", L"\U0001F300", L"\U0001F308",
        L"\U0001F302", L"\U0001F303", L"\U0001F304", L"\U0001F305", L"\U0001F306",
        L"\U0001F307", L"\U0001F309", L"\U0001F30A", L"\U0001F30B", L"\U0001F30C",
        L"\U0001F30D", L"\U0001F30E", L"\U0001F30F", L"\U0001F310", L"\U0001F311",
        L"\U0001F312", L"\U0001F313", L"\U0001F314", L"\U0001F315", L"\U0001F316",
        L"\U0001F317", L"\U0001F318", L"\U0001F319", L"\U0001F31A", L"\U0001F31B",
        L"\U0001F31C", L"\U0001F31D", L"\U0001F31E", L"\U0001F31F", L"\U0001F320",
        L"\U00002728", L"\U0001F32F", L"\U0001F9D0", L"\U0001F9D1", L"\U0001F9D2",
    };
    for (const wchar_t* e : kList) emoji_.push_back(e);
}

EmojiPanel::~EmojiPanel() { if (hwnd_) DestroyWindow(hwnd_); }

bool EmojiPanel::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kEmojiClass;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    RegisterClassExW(&wc);
    int rows = ((int)emoji_.size() + kCols - 1) / kCols;
    int w = kCols * kCell + 8, h = rows * kCell + 8;
    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kEmojiClass, L"表情",
        WS_POPUP | WS_BORDER,
        0, 0, w, h, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;
    RECT rc;
    GetWindowRect(hwnd_, &rc);
    int ww = rc.right - rc.left, hh = rc.bottom - rc.top;
    HRGN rgn = CreateRoundRectRgn(0, 0, ww + 1, hh + 1, 12, 12);
    SetWindowRgn(hwnd_, rgn, TRUE);
    return true;
}

void EmojiPanel::Show(int x, int y) {
    if (!hwnd_ || !IsWindow(hwnd_)) {
        hwnd_ = nullptr;
        if (!Create(hInst_)) return;
    }
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    RECT rc;
    GetWindowRect(hwnd_, &rc);
    int ww = rc.right - rc.left, hh = rc.bottom - rc.top;
    if (x + ww > sw) x = sw - ww;
    if (y + hh > sh) y = sh - hh;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void EmojiPanel::Hide() {
    if (hwnd_ && IsWindow(hwnd_) && visible_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

void EmojiPanel::Paint(HDC dc) {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);

    HFONT f = CreateFontW(22, 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI Emoji");
    HGDIOBJ old = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    for (size_t i = 0; i < emoji_.size(); i++) {
        int col = (int)i % kCols, row = (int)i / kCols;
        int x = 4 + col * kCell, y = 4 + row * kCell;
        if ((int)i == hover_) {
            HBRUSH hb = CreateSolidBrush(RGB(235, 242, 252));
            RECT hr = { x, y, x + kCell, y + kCell };
            FillRect(dc, &hr, hb);
            DeleteObject(hb);
        }
        SIZE sz = {};
        GetTextExtentPoint32W(dc, emoji_[i].c_str(), (int)emoji_[i].size(), &sz);
        TextOutW(dc, x + (kCell - sz.cx) / 2, y + (kCell - sz.cy) / 2,
                 emoji_[i].c_str(), (int)emoji_[i].size());
    }
    SelectObject(dc, old);
    DeleteObject(f);
}

LRESULT CALLBACK EmojiPanel::WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)l;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    EmojiPanel* self = (EmojiPanel*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!self) return DefWindowProcW(h, msg, w, l);
    switch (msg) {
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
        int col = (x - 4) / kCell, row = (y - 4) / kCell;
        if (x >= 4 && y >= 4 && col >= 0 && col < kCols && row >= 0) {
            int cand = row * kCols + col;
            if (cand >= 0 && cand < (int)self->emoji_.size()) idx = cand;
        }
        if (idx != self->hover_) {
            self->hover_ = idx;
            InvalidateRect(h, nullptr, FALSE);
            TRACKMOUSEEVENT tme = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        self->hover_ = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        int col = (x - 4) / kCell, row = (y - 4) / kCell;
        if (x >= 4 && y >= 4 && col >= 0 && col < kCols && row >= 0) {
            int cand = row * kCols + col;
            if (cand >= 0 && cand < (int)self->emoji_.size()) {
                std::wstring e = self->emoji_[cand];
                self->Hide();
                if (self->OnPick) self->OnPick(e);
            }
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProcW(h, msg, w, l);
}
