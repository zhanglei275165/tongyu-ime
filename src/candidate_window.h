#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

// 极简候选窗：顶层工具窗口，GDI 绘制候选词条；支持键盘选择高亮
// v40：加逐字选字提示行 + 鼠标点选候选
class CandidateWindow {
public:
    CandidateWindow();
    ~CandidateWindow();
    bool Create(HINSTANCE hInst);
    // letterLabels=true：候选标签用 a/b/c...（v+数字金额模式，数字键被占用）
    // hint：非空时在候选上方显示提示行（如「逐字选字 第1字 [ni]」）
    void Show(const std::vector<std::wstring>& cands, int selected, int x, int y,
              bool letterLabels = false, const std::wstring& hint = L"");
    void Hide();
    bool IsVisible() const { return visible_; }
    // 鼠标点选候选回调：返回候选在 cands 中的下标
    std::function<void(int)> OnSelect;

private:
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
    // v51：候选窗是进程内共享的 static 对象（多线程 UI 会并发调 Show/Hide/绘制），
    // 用可重入锁保护 cands_/itemRects_ 等数据；WM_LBUTTONDOWN 回调里会重入 Show
    CRITICAL_SECTION cs_;
    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    std::vector<std::wstring> cands_;
    int selected_ = 0;
    bool visible_ = false;
    bool letterLabels_ = false;
    std::wstring hint_;
    std::vector<int> itemRects_;   // 每项横向起止 [x0,x1]，供鼠标命中
};
