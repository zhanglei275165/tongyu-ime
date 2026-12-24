#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

// 多功能菜单（状态栏方块按钮弹出）+ 表情面板
namespace Popup {

// 多功能菜单项
struct MenuItem {
    std::wstring text;
    int cmd;                // 命令 ID
    bool checked = false;   // 是否勾选
    bool separator = false; // 是否为分隔线
};

// 弹出上下文菜单。返回用户选中的 cmd（取消返回 0）
int ShowMenu(HWND owner, int x, int y, const std::vector<MenuItem>& items);

} // namespace Popup

// 表情面板：网格显示常用 emoji，点击后回调上屏
class EmojiPanel {
public:
    EmojiPanel();
    ~EmojiPanel();
    bool Create(HINSTANCE hInst);
    void Show(int x, int y);
    void Hide();
    bool IsVisible() const { return visible_; }
    std::function<void(const std::wstring&)> OnPick;  // 选中表情
private:
    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l);
    void Paint(HDC dc);
    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    bool visible_ = false;
    std::vector<std::wstring> emoji_;
    int hover_ = -1;
};
