#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <map>
#include <unordered_map>

// U/V 扩展模式（照正式版 TongyuCSharp/Tools/TypingTestBox/UvMode.cs 移植）
//   v 开头：数字/金额大写/日期/时间/公式（动态计算）+ 符号标签（symbols.yaml）
//   u 开头：五笔画输入生僻字（stroke.dict.yaml）h横 s竖 p撇 n捺 z折
//   u'xxx'yyy 开头：部件拼音组字（component_index.bin），如 u'cao'ri'shi -> 草
class UvMode {
public:
    explicit UvMode(const wchar_t* rimeDataDir);
    ~UvMode();
    UvMode(const UvMode&) = delete;
    UvMode& operator=(const UvMode&) = delete;
    bool SymbolsReady() const { return !_symbols.empty(); }
    // 返回空表示不是动态标签
    std::vector<std::wstring> GetDynamicCandidates(const std::string& tag) const;
    std::vector<std::wstring> GetSymbolCandidates(const std::string& tag) const;
    // 笔画码查字。fuzzy=true 时（手写识别用）：允许单笔合并了原字的多笔
    // （查询码是字典码的子序列，如手写"弓"一笔画完 -> z，张 zhzphzn 仍可命中），
    // 结果按字频权重排序，常用字优先。
    std::vector<std::wstring> GetStrokeCandidates(const std::string& tag, bool fuzzy = false);
    // 部件拼音组字：输入 "cao'ri'shi"（不含前导 u），返回组合命中的汉字；
    // 非部件组字输入（无 '、首段查不到）返回空。
    std::vector<std::wstring> GetComponentCandidates(const std::string& tag);
    // 自动部件组字：tag 不含引号时，自动切分成多个部件拼音段（2~4段）并按
    // 部件顺序容错匹配拆法（如 caorili -> 艹日立 -> 萻）。命中返回字，否则空。
    std::vector<std::wstring> GetComponentCandidatesAuto(const std::string& tag);
    static const wchar_t* UHelp() {
        return L"U模式 拼音:ucao=草  部件:ucaorili=萻(u'cao'ri'li=萻)  笔画:uhs=十  分类:uudw uubd uuxh uusx";
    }
    static const wchar_t* VHelp() {
        return L"V模式 v123数字 v12.34金额 v2016.8.8日期 v8:8时间 v1+2公式 vfh符号";
    }
private:
    void LoadSymbols(const wchar_t* path);
    void EnsureStrokeMap();
    void EnsureStrokeFreq();
    int  CharWeight(const std::wstring& ch) const;
    void EnsureComponentIndex();
    // v51：UvMode 是进程内共享 static 对象，手写线程与组字线程会并发触发懒加载/查询；
    // 用可重入锁保护 _strokeMap/_charFreq/_pinyin2parts/_way2chars/_waySorted 的懒加载与读取
    CRITICAL_SECTION _cs;
    std::map<std::string, std::vector<std::wstring>> _symbols;
    std::map<std::string, std::vector<std::wstring>> _strokeMap;
    std::unordered_map<wchar_t, int> _charFreq;   // 单字字频权重（char_freq.txt）
    bool _freqLoaded = false;
    std::wstring _strokePath;
    std::wstring _componentPath;
    // 部件索引：拼音 -> 部件集合；拆法(部件序列) -> 命中字
    std::map<std::string, std::vector<std::wstring>> _pinyin2parts;
    std::map<std::wstring, std::vector<std::wstring>> _way2chars;
    // 排序索引：部件字符排序后的 key -> 命中字（顺序容错：艹日立/艹立日 同组）
    std::unordered_map<std::wstring, std::vector<std::wstring>> _waySorted;
    bool _componentLoaded = false;
};
