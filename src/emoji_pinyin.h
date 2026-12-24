#pragma once
#include <string>
#include <vector>

// v48：拼音 → 表情 / 颜文字 / 符号候选
// 微软拼音式体验：打 weixiao 出 😀 与颜文字，打 jiahao 出 +，打 jianhao 出 -。
class EmojiPinyin {
public:
    // 精确拼音查表；返回 nullptr 表示无映射
    static const std::vector<std::wstring>* Lookup(const std::string& pinyin);

    // 判断某个候选项是否为表情/颜文字/符号（上屏路径据此避免误裁拼音续拼、繁体转换）
    static bool IsSpecial(const std::wstring& s);
};
