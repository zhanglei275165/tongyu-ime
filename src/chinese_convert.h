#pragma once
#include <string>

// 简繁转换（基于 Windows 自带 LCMapStringEx，零依赖）
// 模式：0=简体(不转换) 1=仅上屏转繁 2=候选也转繁
class ChineseConvert {
public:
    static int  Mode();            // 读当前模式
    static void SetMode(int m);    // 写模式（持久化）
    static std::wstring ToTraditional(const std::wstring& s);
    static std::wstring ToSimplified(const std::wstring& s);
    // 按当前模式转换候选显示文本
    static std::wstring ForCandidate(const std::wstring& s);
    // 按当前模式转换上屏文本
    static std::wstring ForCommit(const std::wstring& s);
};
