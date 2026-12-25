// v1.0.1 回归：末尾声母简拼候选整串裁切，不长留 s；长句逐字选与词组分段续拼不退化
#include "../src/pinyin_engine.h"
#include "../src/user_dict.h"
#include <windows.h>
#include <cstdio>
#include <cassert>
#include <string>
#include <vector>
#include <algorithm>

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

struct Sim {
    PinyinEngine* eng;
    UserDict* dict;
    std::string py;
    std::vector<std::string> syls;

    void Prep(const char* fullPy, const std::wstring& hint) {
        py = fullPy;
        syls = eng->SplitSyllables(py, hint);
        if (syls.empty() && !py.empty()) {
            std::string rem = py;
            while (!rem.empty()) {
                std::string syl = eng->FirstSyllable(rem);
                if (syl.empty()) syl = rem.substr(0, 1);
                syls.push_back(syl);
                rem.erase(0, syl.size());
            }
        }
    }
    size_t PinyinCutFor(size_t chars) const {
        size_t p = 0, i = 0;
        while (p < py.size() && i < chars) {
            if (py[p] == '\'') { ++p; continue; }
            size_t len = i < syls.size() ? syls[i].size() : 0;
            if (len == 0) break;
            p += len; ++i;
        }
        while (p < py.size() && py[p] == '\'') ++p;
        return p;
    }
    size_t CutForCandidate(const std::wstring& word, size_t chars) const {
        size_t cut = PinyinCutFor(chars);
        if (word.size() > 1 && cut > 0 && cut < py.size()) {
            auto fullCands = eng->GetCandidates(py.c_str(), 60);
            dict->ApplyHabit(py, fullCands, false);
            if (std::find(fullCands.begin(), fullCands.end(), word) != fullCands.end())
                cut = py.size();
        }
        return cut;
    }
    // 返回上屏后剩余拼音
    std::string Commit(const std::wstring& word) {
        auto raw = eng->GetCandidates(py.c_str(), 60);
        size_t chars = syls.size() < word.size() ? syls.size() : word.size();
        size_t cut = CutForCandidate(word, chars);
        if (chars == word.size() && cut > 0 && cut < py.size()) {
            return py.substr(cut);   // 分段续拼
        }
        return "";                   // 整串上屏
    }
};

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    PinyinEngine eng;
    const char* dataDir = getenv("TONGYU_DATA_DIR");
    wchar_t wdir[MAX_PATH] = {};
    if (dataDir) MultiByteToWideChar(CP_UTF8, 0, dataDir, -1, wdir, MAX_PATH);
    else wcscpy(wdir, L"../data/RimeData");
    if (!eng.Load(wdir)) { printf("load fail\n"); return 1; }
    UserDict dict;
    dict.Load();

    {   // 1) 老板报告的根因：xiaoxues -> 小学生，不能留 s
        Sim s{&eng, &dict, "", {}};
        auto c = eng.GetCandidates("xiaoxues", 8);
        assert(!c.empty() && c[0] == U8("小学生"));
        s.Prep("xiaoxues", c[0]);
        std::string rem = s.Commit(c[0]);
        printf("xiaoxues + 小学生 -> syls=%zu 剩余=[%s]\n", s.syls.size(), rem.c_str());
        assert(rem.empty());
    }
    {   // 2) 完整拼音 xiaoxuesheng 不能退化
        Sim s{&eng, &dict, "", {}};
        auto c = eng.GetCandidates("xiaoxuesheng", 8);
        s.Prep("xiaoxuesheng", c[0]);
        std::string rem = s.Commit(c[0]);
        printf("xiaoxuesheng + [%s] -> 剩余=[%s]\n", ToU8(c[0]).c_str(), rem.c_str());
        assert(rem.empty());
    }
    {   // 3) 另一组末尾声母简拼：jiesh -> 解释
        Sim s{&eng, &dict, "", {}};
        auto c = eng.GetCandidates("jiesh", 20);
        std::wstring target = U8("解释");
        bool found = std::find(c.begin(), c.end(), target) != c.end();
        s.Prep("jiesh", c.empty() ? L"" : c[0]);
        std::string rem = s.Commit(target);
        printf("jiesh + 解释 -> 在整串候选=%d syls=%zu 剩余=[%s]\n", found, s.syls.size(), rem.c_str());
        if (found) assert(rem.empty());
    }
    {   // 4) 长句逐字选：单字「我」必须裁 2 留后面
        Sim s{&eng, &dict, "", {}};
        auto c = eng.GetCandidates("wojuedzhegshineng", 8);
        s.Prep("wojuedzhegshineng", c.empty() ? L"" : c[0]);
        std::string rem = s.Commit(U8("我"));
        printf("wojuedzhegshineng + 我 -> 剩余=[%s]\n", rem.c_str());
        assert(rem == "juedzhegshineng");
    }
    {   // 5) 词组分段选「设施」+ 剩 du 继续拼，不能退化
        Sim s{&eng, &dict, "", {}};
        auto c = eng.GetCandidates("sheshidu", 8);
        s.Prep("sheshidu", c.empty() ? L"" : c[0]);
        std::string rem = s.Commit(U8("设施"));
        printf("sheshidu + 设施 -> 剩余=[%s]\n", rem.c_str());
        assert(rem == "du");
    }
    {   // 6) 习惯词库精确命中也应整串裁掉
        dict.AddCount("xiaoxues", U8("小学生"));
        Sim s{&eng, &dict, "", {}};
        s.Prep("xiaoxues", U8("小学生"));
        assert(s.Commit(U8("小学生")).empty());
        printf("习惯词库命中回归 OK\n");
    }
    printf("ALL V1.0.1 TESTS PASSED\n");
    return 0;
}
