#pragma once
#include <windows.h>
#include <string>
#include <functional>

// 字汇字典查询窗口：顶部输入任意汉字，下方显示《字彙》释义（实时查询）
class DictionaryWindow {
public:
    DictionaryWindow();
    ~DictionaryWindow();
    bool Create(HINSTANCE hInst);
    // 显示窗口。query 为预填的查询字（可为空，空时聚焦输入框等用户输入）
    void Show(const std::wstring& query, int x, int y);
    void Hide();
    bool IsVisible() const { return visible_; }
    // 由外部查询完成后回填结果文本
    void SetResult(const std::wstring& text);
    // 输入变化回调：请求外部查询（外部负责简转繁 + 查字汇 + SetResult）
    std::function<void(const std::wstring&)> OnQuery;
    std::function<void()> OnClose;
private:
    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l);
    void SyncQuery();  // 读取输入框内容触发 OnQuery
    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    HWND queryEdit_ = nullptr;   // 查询输入（单行可编辑）
    HWND resultEdit_ = nullptr;  // 释义结果（多行只读）
    bool visible_ = false;
    bool inSync_ = false;        // 防止 SetResult/回填时的递归
};
