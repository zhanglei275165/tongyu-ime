#include "dictionary_window.h"
#include "log.h"

static const wchar_t* kClassName = L"TongyuDictionary";
static const int ID_QUERY = 2001;
static const int ID_RESULT = 2002;

DictionaryWindow::DictionaryWindow() {}
DictionaryWindow::~DictionaryWindow() { if (hwnd_) DestroyWindow(hwnd_); }

bool DictionaryWindow::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&wc);
    // 需要用户输入查询字 -> 不能 NOACTIVATE（否则输入框无法获得焦点）
    // 用 TOOLWINDOW|TOPMOST，不进任务栏；查询输入时短暂获得焦点是必要的
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kClassName, L"字彙 · 查字", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_BORDER,
        0, 0, 480, 520, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;
    return true;
}

void DictionaryWindow::SyncQuery() {
    if (inSync_ || !OnQuery) return;
    wchar_t buf[64] = { 0 };
    int n = GetWindowTextW(queryEdit_, buf, 64);
    std::wstring q(buf, n > 0 ? n : 0);
    OnQuery(q);
}

LRESULT CALLBACK DictionaryWindow::WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)l;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    DictionaryWindow* self = (DictionaryWindow*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!self) return DefWindowProcW(h, msg, w, l);
    switch (msg) {
    case WM_CREATE: {
        HFONT font = CreateFontW(18, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, 0, 0, 0, 0, L"Microsoft YaHei");
        // 顶部：查询输入（单行可编辑）
        self->queryEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"Edit", L"",
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
            8, 8, 456, 32, h, (HMENU)ID_QUERY, self->hInst_, nullptr);
        SendMessageW(self->queryEdit_, WM_SETFONT, (WPARAM)font, TRUE);
        // 下方：释义结果（多行只读）
        self->resultEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"Edit", L"",
            WS_CHILD|WS_VISIBLE|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,
            8, 48, 456, 456, h, (HMENU)ID_RESULT, self->hInst_, nullptr);
        SendMessageW(self->resultEdit_, WM_SETFONT, (WPARAM)font, TRUE);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(w);
        int code = HIWORD(w);
        if (id == ID_QUERY && (code == EN_CHANGE || code == EN_UPDATE)) self->SyncQuery();
        return 0;
    }
    case WM_CLOSE:
        self->Hide();
        if (self->OnClose) self->OnClose();
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

void DictionaryWindow::Show(const std::wstring& query, int x, int y) {
    if (!hwnd_ || !IsWindow(hwnd_)) {
        hwnd_ = nullptr;
        if (!Create(hInst_)) return;
        // Create 内 WM_CREATE 已重新生成输入框/结果框，无需手工重置
        tyLog("字典窗 Show: 已重建窗口");
    }
    if (queryEdit_) {
        inSync_ = true;
        SetWindowTextW(queryEdit_, query.c_str());
        inSync_ = false;
    }
    int sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
    if (x + 480 > sx) x = sx - 488;
    if (y + 520 > sy) y = sy - 528;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, 480, 520, SWP_SHOWWINDOW);
    visible_ = true;
    if (!query.empty() && resultEdit_) {
        // 预填了查询字：主动触发一次查询
        inSync_ = true;
        SetWindowTextW(queryEdit_, query.c_str());
        inSync_ = false;
        SyncQuery();
    }
    if (queryEdit_ && query.empty()) SetFocus(queryEdit_);
}

void DictionaryWindow::SetResult(const std::wstring& text) {
    if (resultEdit_) SetWindowTextW(resultEdit_, text.c_str());
}

void DictionaryWindow::Hide() {
    if (hwnd_ && IsWindow(hwnd_) && visible_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}
