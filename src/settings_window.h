#pragma once
#include <windows.h>
#include <functional>

// 输入法设置框（仿 QQ 输入法设置）
// 简繁模式：0简体 1候选简体+上屏繁体 2候选与上屏都繁体
// 手写开关、字典快捷键说明
class SettingsWindow {
public:
    SettingsWindow();
    ~SettingsWindow();
    bool Create(HINSTANCE hInst);
    void Show(int x, int y);
    void Hide();
    bool IsVisible() const { return visible_; }
    std::function<void()> OnClose;   // 关闭时通知（重读设置）
    std::function<void()> OnStateChanged;  // 开关类选项改动后通知（刷新状态栏）
private:
    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l);
    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    bool visible_ = false;
    HFONT font_ = nullptr;   // v51：统一字体，窗口销毁时释放（原来一直泄漏到进程退出）
};
