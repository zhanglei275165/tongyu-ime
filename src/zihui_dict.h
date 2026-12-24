#pragma once
#include <string>
#include <vector>

// 《字彙》明本词典查询（二进制索引 zihui_index.bin）
struct ZihuiEntry {
    std::wstring head;      // 字头
    std::wstring fanqie;    // 反切
    std::wstring zhuyin;    // 直音
    std::wstring radical;   // 部首
    std::wstring definition;// 释义原文
    int trust = 2;          // 0高 1中 2低
    int setId = 0;          // 1子集..12亥集
};

class ZihuiDict {
public:
    void Load(const wchar_t* dataDir);
    bool Ready() const { return !_data.empty(); }
    // 查一个字，返回该字的条目（最多3条，按可信度排序）
    std::vector<ZihuiEntry> Lookup(wchar_t ch) const;
    // 拼成窗口显示文本
    std::wstring Format(wchar_t ch) const;
private:
    std::string _data;
};
