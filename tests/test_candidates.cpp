// v58 验证：sheshidu 真词优先 + ℃ 第4位；zhijiao 出角符号；长句第4位仍出首字
#include "../src/pinyin_engine.h"
#include "../src/user_dict.h"
#include "../src/emoji_pinyin.h"
#include <windows.h>
#include <cstdio>
#include <cassert>
#include <string>
#include <vector>
#include <algorithm>

static std::wstring GetDataDirFromEnv() {
    wchar_t buf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"TONGYU_DATA_DIR", buf, MAX_PATH) > 0) return buf;
    return L"..\\data\\RimeData";
}
static std::wstring U8(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}
static std::string ToU8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

std::vector<std::string> Greedy(PinyinEngine& eng, const std::string& raw) {
    std::vector<std::string> out; std::string rem = raw;
    while (!rem.empty()) {
        std::string syl = eng.FirstSyllable(rem);
        if (syl.empty()) syl = rem.substr(0, 1);
        out.push_back(syl); rem.erase(0, syl.size());
    }
    return out;
}

std::vector<std::wstring> BuildV58(PinyinEngine& eng, UserDict& d, const std::string& q) {
    std::vector<std::wstring> all = eng.GetCandidates(q.c_str(), 54);
    d.ApplyHabit(q, all, d.LastWord(), !eng.IsCompletePinyin(q));
    auto syls = eng.SplitSyllables(q, all.empty() ? L"" : all[0]);
    if (syls.empty() && !q.empty()) syls = Greedy(eng, q);
    bool needSingles = (syls.size() >= 2) || (syls.size() == 1 && syls[0].size() < q.size());
    const std::vector<std::wstring>* emojiHits = EmojiPinyin::Lookup(q);
    if (q.size() >= 2 && (needSingles || emojiHits)) {
        std::vector<std::wstring> seg;
        auto pushUnique = [&](const std::vector<std::wstring>& src, int limit) {
            int added = 0;
            for (int i = 0; i < (int)src.size() && added < limit; ++i) {
                if (src[i].empty()) continue;
                if (std::find(seg.begin(), seg.end(), src[i]) == seg.end()) { seg.push_back(src[i]); ++added; }
            }
        };
        if (emojiHits) pushUnique(*emojiHits, 8);
        if (!syls.empty()) {
            auto first = eng.GetCandidates(syls[0].c_str(), 30);
            d.ApplyHabit(syls[0], first, false);
            std::vector<std::wstring> fs;
            for (auto& c : first) if (c.size() == 1 && std::find(fs.begin(), fs.end(), c) == fs.end()) fs.push_back(c);
            pushUnique(fs, 30);
            if (syls.size() >= 2) {
                std::string two = syls[0] + syls[1];
                auto twoC = eng.GetCandidates(two.c_str(), 20);
                d.ApplyHabit(two, twoC, false);
                pushUnique(twoC, 3);
            }
        }
        bool groupWord = eng.IsCompletePinyin(q) && syls.size() >= 3 && syls.size() <= 4;
        if (groupWord && !seg.empty()) {
            auto exactWhole = eng.GetExactTerms(q.c_str(), 16);
            std::string twoPy = syls[0] + syls[1];
            auto twoExact = eng.GetExactTerms(twoPy.c_str(), 12);
            d.ApplyHabit(twoPy, twoExact, false);
            std::vector<std::wstring> merged, stitchTail;
            auto addOne = [&](std::vector<std::wstring>& dst, const std::wstring& w) {
                if (!w.empty() && std::find(dst.begin(), dst.end(), w) == dst.end()) dst.push_back(w);
            };
            if (!all.empty()) addOne(merged, all[0]);
            for (size_t i = 0; i < exactWhole.size() && i < 2; ++i) addOne(merged, exactWhole[i]);
            for (size_t i = 0; i < twoExact.size() && i < 2; ++i) addOne(merged, twoExact[i]);
            if (emojiHits) for (size_t i = 0; i < emojiHits->size() && i < 3; ++i) addOne(merged, (*emojiHits)[i]);
            for (auto& w : exactWhole) addOne(merged, w);
            for (auto& w : twoExact) addOne(merged, w);
            int singleCnt = 0;
            for (auto& w : seg) {
                if (w.size() == 1 && !EmojiPinyin::IsSpecial(w)) { addOne(merged, w); if (++singleCnt >= 8) break; }
            }
            for (size_t i = 1; i < all.size(); ++i) {
                const std::wstring& w = all[i];
                bool isStitch = false;
                if (w.size() == 3) {
                    std::wstring head2 = w.substr(0, 2);
                    if (std::find(twoExact.begin(), twoExact.end(), head2) != twoExact.end()) isStitch = true;
                }
                if (isStitch) addOne(stitchTail, w); else addOne(merged, w);
            }
            for (auto& w : stitchTail) addOne(merged, w);
            all.swap(merged);
        } else if (!seg.empty()) {
            std::vector<std::wstring> merged;
            int head = std::min<size_t>(3, all.size());
            for (int i = 0; i < head; ++i) merged.push_back(all[i]);
            for (auto& w : seg) if (std::find(merged.begin(), merged.end(), w) == merged.end()) merged.push_back(w);
            for (size_t i = head; i < all.size(); ++i)
                if (std::find(merged.begin(), merged.end(), all[i]) == merged.end()) merged.push_back(all[i]);
            all.swap(merged);
        }
    }
    return all;
}

static void PrintFirst(const char* tag, const std::vector<std::wstring>& v, int n) {
    printf("%s:", tag);
    for (int i = 0; i < n && i < (int)v.size(); ++i) printf(" %d.%s", i + 1, ToU8(v[i]).c_str());
    printf("\n");
}
static int IndexOf(const std::vector<std::wstring>& v, const wchar_t* w) {
    for (int i = 0; i < (int)v.size(); ++i) if (v[i] == w) return i;
    return -1;
}

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    char temp[MAX_PATH] = {};
    GetEnvironmentVariableA("TEMP", temp, MAX_PATH);
    std::string dir = std::string(temp) + "\\tongyu_cand_v58_test";
    CreateDirectoryA(dir.c_str(), nullptr);
    std::string sub = dir + "\\TongyuIME";
    CreateDirectoryA(sub.c_str(), nullptr);
    DeleteFileA((sub + "\\user_dict.txt").c_str());
    SetEnvironmentVariableA("APPDATA", dir.c_str());
    UserDict d; d.Load();
    PinyinEngine eng;
    assert(eng.Load(GetDataDirFromEnv().c_str()));

    auto s1 = BuildV58(eng, d, "sheshidu");
    PrintFirst("sheshidu", s1, 12);
    assert(s1[0] == U8("摄氏度"));
    assert(s1.size() > 3 && s1[3] == L"℃");
    assert(EmojiPinyin::IsSpecial(L"℃"));
    assert(IndexOf(s1, L"设施") >= 1 && IndexOf(s1, L"设施") < 8);
    assert(IndexOf(s1, L"摄氏") >= 1 && IndexOf(s1, L"摄氏") < 8);
    assert(IndexOf(s1, L"设施度") < 0 || IndexOf(s1, L"设施度") > 20);
    assert(IndexOf(s1, L"设施独") < 0 || IndexOf(s1, L"设施独") > 20);

    auto s2 = BuildV58(eng, d, "zhijiao");
    PrintFirst("zhijiao", s2, 9);
    assert(IndexOf(s2, L"∠") >= 0 && IndexOf(s2, L"∠") < 6);
    assert(EmojiPinyin::IsSpecial(L"∠"));

    auto s3 = BuildV58(eng, d, "du");
    PrintFirst("du", s3, 8);
    assert(s3[0].size() == 1 && !EmojiPinyin::IsSpecial(s3[0]));   // du 首选仍是汉字「度/都」
    assert(IndexOf(s3, L"°") >= 0 && IndexOf(s3, L"°") < 6);

    auto s4 = BuildV58(eng, d, "pai");
    PrintFirst("pai", s4, 6);
    assert(IndexOf(s4, L"π") >= 0 && IndexOf(s4, L"π") < 6);

    // 长句逐字选不回归：第 4 位仍是「我」
    auto s5 = BuildV58(eng, d, "wojuedzhegshineng");
    PrintFirst("wojuedzhegshineng", s5, 6);
    assert(s5[3] == U8("我"));

    // nihaixia 3 音节走词组分支：首字「你」也在前 9 内
    auto s6 = BuildV58(eng, d, "nihaixia");
    PrintFirst("nihaixia", s6, 9);
    assert(IndexOf(s6, L"你") >= 0 && IndexOf(s6, L"你") < 9);

    printf("\n=== CANDIDATE v58 TESTS PASSED ===\n");
    return 0;
}
