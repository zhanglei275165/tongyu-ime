#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <unordered_set>
#include <cmath>
#include <algorithm>

// 同宇拼音引擎（原生 C++ 移植自 C# PinyinEngine，纯自研，不依赖 Rime）
// 载入 Rime YAML 词库，前缀树 + 整句动态规划按词频生成候选
class PinyinEngine {
public:
    static const int TopK = 8;
    static const int BeamK = 24;
    static const int TermEdgeLimit = 32;

    PinyinEngine();
    bool Load(const wchar_t* dataDir);
    bool SaveBinary(const wchar_t* path) const;   // 序列化到二进制缓存
    bool LoadBinary(const wchar_t* path);         // 从二进制缓存加载（毫秒级）
    bool Ready() const { return ready_; }
    const std::string& LoadInfo() const { return loadInfo_; }
    int WordCount() const { return wordCount_; }
    int NodeCount() const { return nodeCount_; }

    // 输入拼音字母串，返回按词频排序的候选项（UTF-8 宽串）
    std::vector<std::wstring> GetCandidates(const char* input, int maxOut);

    // v58：只返回词表里拼音精确等于 py 的整词条目（按词权重降序去重），不做跨音节单字/词拼接。
    // 用于剔除「设施度/设施独」这类机械凑字结果，并取前两音节的真词（设施/涉事/摄氏）。
    std::vector<std::wstring> GetExactTerms(const char* py, int maxOut) const;

    // v34：把拼音串切成音节（用于方向键逐字选字）。
    // hint 为整句首选候选（可空）：用其字数约束音节数，并用其字校验切分歧义
    // （如 fangan -> fang'an 而不是 fan'gan，看首选"方案"逐字对应）。
    std::vector<std::string> SplitSyllables(const std::string& in, const std::wstring& hint = L"");

    // v37：取输入开头的最长合法拼音音节（允许尾部未拼完，如 nihaix -> ni）
    std::string FirstSyllable(const std::string& in) const;

    // v46：整串拼音是否已完整切分为合法音节（区分 xia 完整 / haix 未拼完）
    bool IsCompletePinyin(const std::string& in) const;

private:
    std::vector<std::wstring> wordText_;   // 词条（宽串）
    std::vector<int>          wordWeight_;
    std::vector<double>       wordLogScore_;
    std::vector<int>          termNext_;
    int wordCount_ = 0;

    std::vector<int>   firstChild_;
    std::vector<int>   nextSibling_;
    std::vector<char>  nodeChar_;
    std::vector<int>   firstTerm_;
    std::vector<int>   top_;
    std::vector<unsigned char> topCount_;
    int nodeCount_ = 1; // 0 = 根

    std::unordered_set<std::string> syllables_;
    int maxSyllableLen_ = 6;
    double logTotal_ = 1.0;
    bool ready_ = false;
    std::string loadInfo_;

    void initArrays();
    int LoadDictFile(const wchar_t* path);
    void AddWord(const std::wstring& text, const std::string& py, int weight);
    void EnsureWordCapacity();
    void EnsureNodeCapacity(int need);
    int FindChild(int node, char c) const;
    int AddChild(int node, char c);
    void BuildTopLists();
    void InsertTop(int node, int& cnt, int wid);
    bool CanSegment(const std::string& s) const;

    struct Edge { int end; int word; bool partial; };
    struct PinState { std::wstring text; double score; };
    void CollectTermEdges(int node, int end, std::vector<Edge>& edges) const;
    void CollectPrefixEdges(int node, int end, std::vector<Edge>& edges) const;
    static void TrimBeam(std::vector<PinState>& list);
};
