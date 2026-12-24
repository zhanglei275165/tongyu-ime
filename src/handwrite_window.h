#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

// 手写输入窗口（仿 QQ 输入法手写面板）
// 左侧田字格画布，右侧候选格，底部退一笔/重写/标点
// 识别结果通过回调返回给输入法上屏
class HandwriteWindow {
public:
    HandwriteWindow();
    ~HandwriteWindow();
    bool Create(HINSTANCE hInst);
    void Show(int x, int y);
    void Hide();
    bool IsVisible() const { return visible_; }
    // 设置候选（由外部用笔画码查字后填入）
    void SetCandidates(const std::vector<std::wstring>& cands);
    // 清空画布
    void ClearCanvas();
    // 退一笔
    void UndoStroke();
    // 当前笔画码
    std::string CurrentCode() const;
    // 回调：笔画变化 -> 外部查出候选填回
    std::function<void(const std::string&)> OnRecognize;
    // 回调：选中候选字上屏 / 关闭
    std::function<void(const std::wstring&)> OnCommit;
    std::function<void()> OnClose;
private:
    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l);
    void Paint(HDC dc);
    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    bool visible_ = false;
    bool drawing_ = false;
    std::vector<POINT> points_;    // 当前笔画轨迹（屏幕外窗口内坐标）
    std::vector<std::vector<POINT>> strokes_;
    std::vector<std::wstring> cands_;
    int selected_ = 0;
};
