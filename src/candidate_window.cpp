#include "candidate_window.h"
#include "ime_state.h"
#include <algorithm>

static const wchar_t* kClassName = L"TongyuNativeCandidate";
static const int kItemH = 40;
static const int kHintH = 22;

// v48：含 emoji（UTF-16 代理对）的候选用 Segoe UI Emoji 绘制，避免 YaHei 下显示成方框
static bool HasEmoji(const wchar_t* s) {
    for (; *s; ++s)
        if (*s >= 0xD800 && *s <= 0xDBFF) return true;
    return false;
}
static HFONT MakeItemFont(int height, bool emoji) {
    return CreateFontW(height, 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, 0, 0, emoji ? L"Segoe UI Emoji" : L"Microsoft YaHei");
}

// v51：可重入锁 RAII（同一线程里 Show→WM_PAINT/OnSelect→Show 递归加锁不会死锁）
struct CandLock {
    CRITICAL_SECTION* c;
    explicit CandLock(CRITICAL_SECTION* p) : c(p) { EnterCriticalSection(c); }
    ~CandLock() { LeaveCriticalSection(c); }
};

CandidateWindow::CandidateWindow() { InitializeCriticalSection(&cs_); }
CandidateWindow::~CandidateWindow() {
    if (hwnd_) DestroyWindow(hwnd_);
    DeleteCriticalSection(&cs_);
}

bool CandidateWindow::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&wc);
    // 通过 lpCreateParams 传入 this，WM_NCCREATE 时写入 GWLP_USERDATA
    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kClassName, L"", WS_POPUP | WS_BORDER,
        0, 0, 400, 40, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;
    return true;
}

LRESULT CALLBACK CandidateWindow::WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)l;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    CandidateWindow* self = (CandidateWindow*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!self) return DefWindowProcW(h, msg, w, l);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        CandLock lk(&self->cs_);
        RECT rc;
        GetClientRect(h, &rc);
        // 夜间模式：深色底 + 浅色字；皮肤色决定高亮色
        bool night = ImeState::NightMode();
        COLORREF bg = night ? RGB(43, 43, 43) : RGB(255, 255, 255);
        COLORREF fg = night ? RGB(230, 230, 230) : RGB(0, 0, 0);
        COLORREF hintFg = night ? RGB(150, 200, 255) : RGB(0, 90, 170);
        const COLORREF accent = RGB(0, 120, 215);   // v36：删皮肤，固定经典蓝
        HBRUSH bgBr = CreateSolidBrush(bg);
        FillRect(dc, &rc, bgBr);
        DeleteObject(bgBr);
        int top = 0;
        if (!self->hint_.empty()) {
            HFONT hf = CreateFontW(14, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                DEFAULT_CHARSET, 0, 0, 0, 0, L"Microsoft YaHei");
            HFONT old = (HFONT)SelectObject(dc, hf);
            SetTextColor(dc, hintFg);
            SetBkMode(dc, TRANSPARENT);
            TextOutW(dc, 8, 3, self->hint_.c_str(), (int)self->hint_.size());
            SelectObject(dc, old);
            DeleteObject(hf);
            HPEN sep = CreatePen(PS_SOLID, 1, night ? RGB(70, 70, 70) : RGB(220, 220, 220));
            HPEN oldP = (HPEN)SelectObject(dc, sep);
            MoveToEx(dc, 0, kHintH - 1, nullptr);
            LineTo(dc, rc.right, kHintH - 1);
            SelectObject(dc, oldP);
            DeleteObject(sep);
            top = kHintH;
        }
        // 测量与绘制必须用同一字体，否则文字宽度错位导致重叠
        HFONT old = nullptr;
        int x = 6;
        for (size_t i = 0; i < self->cands_.size() && i < 9; i++) {
            wchar_t label[256];
            if (self->letterLabels_)
                swprintf(label, 256, L"%c %ls", (wchar_t)(L'a' + i), self->cands_[i].c_str());
            else
                swprintf(label, 256, L"%d %ls", (int)(i + 1), self->cands_[i].c_str());
            HFONT font = MakeItemFont(20, HasEmoji(label));
            HFONT prev = (HFONT)SelectObject(dc, font);
            if (!old) old = prev;
            SIZE sz = {};
            GetTextExtentPoint32W(dc, label, (int)wcslen(label), &sz);
            int itemW = sz.cx + 16;                       // 每项实际宽度 + 间距
            if ((int)i == self->selected_) {
                RECT hl = {x - 2, top + 2, x + itemW - 6, top + kItemH - 4};
                HBRUSH hb = CreateSolidBrush(accent);
                FillRect(dc, &hl, hb);
                DeleteObject(hb);
                SetTextColor(dc, RGB(255, 255, 255));
            } else {
                SetTextColor(dc, fg);
            }
            SetBkMode(dc, TRANSPARENT);
            TextOutW(dc, x, top + 8, label, (int)wcslen(label));
            x += itemW;                                   // 按实际宽度推进，不再固定 70
            SelectObject(dc, prev);
            DeleteObject(font);
        }
        if (old) SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (!self->OnSelect) return 0;
        int mx = (int)(short)LOWORD(l);
        int hit = -1;
        {
            CandLock lk(&self->cs_);
            for (size_t i = 0; i + 1 < self->itemRects_.size(); ++i) {
                if (mx >= self->itemRects_[i] && mx < self->itemRects_[i + 1]) {
                    hit = (int)i;
                    break;
                }
            }
        }
        // 锁外回调：OnSelect 会重入 Show/Hide 并可能触发新一轮绘制
        if (hit >= 0) self->OnSelect(hit);
        return 0;
    }
    case WM_MOUSEMOVE:
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

void CandidateWindow::Show(const std::vector<std::wstring>& cands, int selected, int x, int y,
                           bool letterLabels, const std::wstring& hint) {
    CandLock lk(&cs_);
    if (!hwnd_ || !IsWindow(hwnd_)) {
        hwnd_ = nullptr;
        if (!Create(hInst_)) return;
    }
    cands_ = cands;
    selected_ = selected;
    letterLabels_ = letterLabels;
    hint_ = hint;
    int count = (int)std::min<size_t>(cands.size(), 9);
    // 用与绘制一致的字体测量每项实际宽度，累加得窗口宽度，避免长词溢出重叠
    int width = 200;
    itemRects_.clear();
    if (count > 0) {
        HDC dc = GetDC(hwnd_);
        HFONT old = nullptr;
        int total = 6;
        int cur = 6;
        itemRects_.push_back(0);
        for (int i = 0; i < count; i++) {
            wchar_t label[256];
            if (letterLabels_)
                swprintf(label, 256, L"%c %ls", (wchar_t)(L'a' + i), cands[i].c_str());
            else
                swprintf(label, 256, L"%d %ls", i + 1, cands[i].c_str());
            HFONT font = MakeItemFont(20, HasEmoji(label));
            HFONT prev = (HFONT)SelectObject(dc, font);
            if (!old) old = prev;
            SIZE sz = {};
            GetTextExtentPoint32W(dc, label, (int)wcslen(label), &sz);
            int itemW = sz.cx + 16;
            total += itemW;
            cur += itemW;
            itemRects_.push_back(cur);
            SelectObject(dc, prev);
            DeleteObject(font);
        }
        width = total + 6;
        if (old) SelectObject(dc, old);
        ReleaseDC(hwnd_, dc);
    }
    // 防止窗口超出屏幕右边
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    if (x + width > screenW) width = screenW - x;
    if (width < 120) width = 120;
    int height = hint.empty() ? kItemH : (kItemH + kHintH);
    int winY = hint.empty() ? (y + 24) : (y + 24 - kHintH);
    SetWindowPos(hwnd_, HWND_TOPMOST, x, winY, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, TRUE);
    visible_ = true;
}

void CandidateWindow::Hide() {
    CandLock lk(&cs_);
    if (hwnd_ && IsWindow(hwnd_) && visible_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}
