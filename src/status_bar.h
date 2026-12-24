#pragma once
#include <windows.h>
#include <functional>
#include <string>

// 输入法悬浮状态栏（仿 QQ 输入法工具条）
//
// 图标从左到右：中/英 · 设置 · 表情 · 工具
// v32：图标改为中文文字标示（老板反馈图形符号看不懂，直接写中文）
// v36：删除全角/半角按钮（无用功能）
// v49：删除中文/英文标点按钮（无用，标点开关保留在设置窗口内）
// 跨进程隐藏其他进程创建的状态栏窗口（v16）
// TSF 每个加载了本 DLL 的进程各有一份静态 s_statusBar，
// 必须保证全局同一时刻只有当前激活输入法的那个进程的状态栏可见
void HideForeignStatusBars(DWORD ownPid);
// 隐藏所有进程的状态栏窗口（切到其他输入法时调用，清掉各进程残留的那份）
void HideAllStatusBars();

class StatusBar {
public:
    StatusBar();
    ~StatusBar();
    bool Create(HINSTANCE hInst);
    void Show(int x, int y);      // 显示到指定屏幕坐标（右下角锚点）
    void Hide();
    // 显示后再校验几次：切换输入法时旧进程 Deactivate 可能晚于新进程 Activate，
    // 旧进程的 HideAllStatusBars 会把刚显示的这条也藏掉（竞态）。
    // 传入"本进程是否仍处于激活态"的判断，若仍激活且被藏，自动重新显示。
    void ArmShowGuard(std::function<bool()> stillWanted);
    bool IsVisible() const { return visible_; }
    void Refresh();                // 状态变化后重绘（图标外观要反映当前状态）
    HWND hwnd() const { return hwnd_; }

    // 每个按钮的点击回调，参数是按钮索引
    std::function<void(int)> OnButton;
    // 工具条总宽度（像素），定位时用，避免和内部布局常量写两份
    static int BarWidth();

private:
    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l);
    void Paint(HDC dc);
    void DrawIcon(HDC dc, int idx, int cx, int cy, bool active, bool hover);

    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    bool visible_ = false;
    int hoverIdx_ = -1;      // 悬停的按钮索引
    int pressedIdx_ = -1;
    std::function<bool()> guard_;   // 显示守卫：仍激活则允许重新显示
    int guardLeft_ = 0;             // 还需校验的次数
};
