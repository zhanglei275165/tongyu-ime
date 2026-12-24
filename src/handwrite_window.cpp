#include "handwrite_window.h"
#include "stroke_recognizer.h"
#include <windowsx.h>
#include <algorithm>

static const wchar_t* kClassName = L"TongyuHandwrite";
// 总高需容纳标题栏 + 画布(208) + 底部按钮行(216~246)，客户区至少 254
static const int WIDTH = 420, HEIGHT = 290;
static const int CANVAS_X = 8, CANVAS_Y = 8, CANVAS_W = 200, CANVAS_H = 200;
static const int CAND_X = 216, CAND_Y = 8, CAND_W = 196, CAND_CELL = 40;

HandwriteWindow::HandwriteWindow() {}
HandwriteWindow::~HandwriteWindow() { if (hwnd_) DestroyWindow(hwnd_); }

bool HandwriteWindow::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&wc);
    // NOACTIVATE：点击手写面板不抢走输入框焦点，否则打字被打断
    // 通过 lpCreateParams 传入 this，WM_NCCREATE 时写入 GWLP_USERDATA
    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kClassName, L"同宇手写输入",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_BORDER,
        0, 0, WIDTH, HEIGHT, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;
    return true;
}

void HandwriteWindow::Paint(HDC dc) {
    RECT rc; GetClientRect(hwnd_, &rc);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));

    // 画布边框 + 田字格
    HPEN gridPen = CreatePen(PS_DOT, 1, RGB(200, 200, 200));
    HPEN oldPen = (HPEN)SelectObject(dc, gridPen);
    Rectangle(dc, CANVAS_X, CANVAS_Y, CANVAS_X + CANVAS_W, CANVAS_Y + CANVAS_H);
    MoveToEx(dc, CANVAS_X + CANVAS_W/2, CANVAS_Y, nullptr);
    LineTo(dc, CANVAS_X + CANVAS_W/2, CANVAS_Y + CANVAS_H);
    MoveToEx(dc, CANVAS_X, CANVAS_Y + CANVAS_H/2, nullptr);
    LineTo(dc, CANVAS_X + CANVAS_W, CANVAS_Y + CANVAS_H/2);
    MoveToEx(dc, CANVAS_X, CANVAS_Y, nullptr);
    LineTo(dc, CANVAS_X + CANVAS_W, CANVAS_Y + CANVAS_H);
    SelectObject(dc, oldPen);
    DeleteObject(gridPen);

    // 笔迹
    HPEN inkPen = CreatePen(PS_SOLID, 3, RGB(30, 80, 160));
    oldPen = (HPEN)SelectObject(dc, inkPen);
    auto drawStroke = [&](const std::vector<POINT>& pts) {
        if (pts.size() < 2) return;
        MoveToEx(dc, pts[0].x, pts[0].y, nullptr);
        for (size_t i = 1; i < pts.size(); ++i) LineTo(dc, pts[i].x, pts[i].y);
    };
    for (auto& s : strokes_) drawStroke(s);
    if (!points_.empty()) drawStroke(points_);
    SelectObject(dc, oldPen);
    DeleteObject(inkPen);

    // 候选格（右侧 5 行）
    HFONT font = CreateFontW(20, 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, 0, 0, L"Microsoft YaHei");
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    if (cands_.empty()) {
        // 无候选时不要画蓝色高亮空块——那是"识别失败"的视觉假象。
        // 给出明确提示，并引导用户按五笔画规则逐笔书写。
        SetTextColor(dc, RGB(150, 150, 150));
        SetBkMode(dc, TRANSPARENT);
        TextOutW(dc, CAND_X + 10, CAND_Y + 16, L"未识别到候选", 6);
        SetTextColor(dc, RGB(170, 170, 170));
        TextOutW(dc, CAND_X + 10, CAND_Y + 48, L"请按笔顺逐笔书写", 8);
        TextOutW(dc, CAND_X + 10, CAND_Y + 80, L"(横竖撇捺折)", 7);
    } else {
        for (int i = 0; i < 5; ++i) {
            int cy = CAND_Y + i * CAND_CELL;
            RECT cell = { CAND_X, cy, CAND_X + CAND_W, cy + CAND_CELL };
            if (i == selected_) {
                HBRUSH hb = CreateSolidBrush(RGB(0, 120, 215));
                FillRect(dc, &cell, hb);
                DeleteObject(hb);
                SetTextColor(dc, RGB(255,255,255));
            } else {
                SetTextColor(dc, RGB(0,0,0));
            }
            SetBkMode(dc, TRANSPARENT);
            if (i < (int)cands_.size()) {
                TextOutW(dc, CAND_X + 8, cy + 8, cands_[i].c_str(), (int)cands_[i].size());
            }
        }
    }
    SelectObject(dc, oldFont);

    // 底部按钮（沿用同一字体，避免宋体显示）
    SelectObject(dc, font);
    Rectangle(dc, 8, 216, 90, 242);
    Rectangle(dc, 98, 216, 180, 242);
    Rectangle(dc, 188, 216, 408, 242);
    SetTextColor(dc, RGB(0,0,0));
    TextOutW(dc, 16, 220, L"退一笔", 3);
    TextOutW(dc, 106, 220, L"重写", 2);
    TextOutW(dc, 196, 220, L"输错了？用拼音输入", 10);
    SelectObject(dc, oldFont);
    DeleteObject(font);
}

LRESULT CALLBACK HandwriteWindow::WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)l;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    HandwriteWindow* self = (HandwriteWindow*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!self) return DefWindowProcW(h, msg, w, l);
    // v30：用带符号的坐标提取，避免鼠标拖出窗口左侧/上方时 LOWORD 变成 655xx
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        self->Paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (x >= CANVAS_X && x <= CANVAS_X + CANVAS_W && y >= CANVAS_Y && y <= CANVAS_Y + CANVAS_H) {
            self->drawing_ = true;
            self->points_.clear();
            self->points_.push_back({x, y});
            InvalidateRect(h, nullptr, FALSE);
        } else if (y >= 216 && y <= 242) {
            if (x >= 8 && x <= 90) self->UndoStroke();
            else if (x >= 98 && x <= 180) self->ClearCanvas();
            if (self->OnRecognize) self->OnRecognize(self->CurrentCode());
        } else if (x >= CAND_X && x <= CAND_X + CAND_W && y >= CAND_Y && y < CAND_Y + 5*CAND_CELL) {
            int idx = (y - CAND_Y) / CAND_CELL;
            if (idx < (int)self->cands_.size() && self->OnCommit) {
                self->OnCommit(self->cands_[idx]);
            }
        }
        return 0;
    case WM_MOUSEMOVE:
        if (self->drawing_ && (w & MK_LBUTTON)) {
            // 拖出画布时夹回画布边界，防止轨迹点跑到窗口外干扰识别
            int px = x < CANVAS_X ? CANVAS_X : (x > CANVAS_X + CANVAS_W ? CANVAS_X + CANVAS_W : x);
            int py = y < CANVAS_Y ? CANVAS_Y : (y > CANVAS_Y + CANVAS_H ? CANVAS_Y + CANVAS_H : y);
            self->points_.push_back({px, py});
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (self->drawing_) {
            self->drawing_ = false;
            if (self->points_.size() >= 2) self->strokes_.push_back(self->points_);
            self->points_.clear();
            if (self->OnRecognize) self->OnRecognize(self->CurrentCode());  // 通知外部重新识别
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_CLOSE:
        self->Hide();
        if (self->OnClose) self->OnClose();
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

void HandwriteWindow::Show(int x, int y) {
    if (!hwnd_ || !IsWindow(hwnd_)) {
        hwnd_ = nullptr;
        if (!Create(hInst_)) return;
    }
    int sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
    if (x + WIDTH > sx) x = sx - WIDTH - 8;
    if (y + HEIGHT > sy) y = sy - HEIGHT - 8;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, WIDTH, HEIGHT, SWP_SHOWWINDOW);
    visible_ = true;
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void HandwriteWindow::Hide() {
    if (hwnd_ && IsWindow(hwnd_) && visible_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

void HandwriteWindow::SetCandidates(const std::vector<std::wstring>& cands) {
    cands_ = cands;
    selected_ = 0;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, TRUE);
}

void HandwriteWindow::ClearCanvas() {
    strokes_.clear();
    points_.clear();
    cands_.clear();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, TRUE);
}

void HandwriteWindow::UndoStroke() {
    if (!strokes_.empty()) strokes_.pop_back();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, TRUE);
}

std::string HandwriteWindow::CurrentCode() const {
    // 用 StrokeRecognizer 对已完成笔画重算码
    StrokeRecognizer r;
    for (auto& s : strokes_) {
        if (s.size() < 2) continue;
        r.BeginStroke(s.front());
        for (size_t i = 1; i < s.size(); ++i) r.AddPoint(s[i]);
        r.EndStroke();
    }
    return r.Code();
}
