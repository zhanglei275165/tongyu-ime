// v56 验证：长句逐一选字（含中间多敲/漏敲散字母导致 DP 整条切分失败的情况）
#include "../src/pinyin_engine.h"
#include "../src/user_dict.h"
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

struct SvcSim {
    PinyinEngine* eng;
    UserDict* d;
    std::string py;
    std::vector<std::string> syls;
    std::vector<std::wstring> all;

    std::vector<std::string> Greedy(const std::string& raw) {
        std::vector<std::string> out;
        std::string rem = raw;
        while (!rem.empty()) {
            std::string syl = eng->FirstSyllable(rem);
            if (syl.empty()) syl = rem.substr(0, 1);
            out.push_back(syl);
            rem.erase(0, syl.size());
        }
        return out;
    }
    void EnsureSyls() {
        syls = eng->SplitSyllables(py, all.empty() ? L"" : all[0]);
        if (syls.empty() && !py.empty()) syls = Greedy(py);
    }
    size_t CutFor(size_t chars) const {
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
    void Refresh() {
        all = eng->GetCandidates(py.c_str(), 54);
        d->ApplyHabit(py, all, d->LastWord(), !eng->IsCompletePinyin(py));
        if (py.size() >= 2) {
            EnsureSyls();
            bool needSingles = (syls.size() >= 2) ||
                               (syls.size() == 1 && syls[0].size() < py.size());
            if (needSingles && !syls.empty()) {
                auto first = eng->GetCandidates(syls[0].c_str(), 30);
                d->ApplyHabit(syls[0], first, false);
                std::vector<std::wstring> singles;
                for (auto& c : first)
                    if (c.size() == 1 && std::find(singles.begin(), singles.end(), c) == singles.end())
                        singles.push_back(c);
                std::vector<std::wstring> merged;
                int head = std::min<size_t>(3, all.size());
                for (int i = 0; i < head; ++i) merged.push_back(all[i]);
                for (auto& w : singles)
                    if (std::find(merged.begin(), merged.end(), w) == merged.end())
                        merged.push_back(w);
                for (size_t i = head; i < all.size(); ++i)
                    if (std::find(merged.begin(), merged.end(), all[i]) == merged.end())
                        merged.push_back(all[i]);
                all.swap(merged);
            }
        }
    }
    bool PickSingleAt(int idx, std::string& outChar) {
        if (idx < 0 || idx >= (int)all.size() || all[idx].size() != 1) return false;
        EnsureSyls();
        size_t cut = CutFor(1);
        if (cut == 0 || cut >= py.size()) return false;
        outChar = ToU8(all[idx]);
        py.erase(0, cut);
        Refresh();
        return true;
    }
};

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    char temp[MAX_PATH] = {};
    GetEnvironmentVariableA("TEMP", temp, MAX_PATH);
    std::string dir = std::string(temp) + "\\tongyu_seg_v56_test";
    CreateDirectoryA(dir.c_str(), nullptr);
    std::string sub = dir + "\\TongyuIME";
    CreateDirectoryA(sub.c_str(), nullptr);
    DeleteFileA((sub + "\\user_dict.txt").c_str());
    DeleteFileA((sub + "\\user_context.txt").c_str());
    DeleteFileA((sub + "\\user_words.txt").c_str());
    SetEnvironmentVariableA("APPDATA", dir.c_str());

    UserDict d; d.Load();
    PinyinEngine eng;
    assert(eng.Load(GetDataDirFromEnv().c_str()));

    // 1) 复现老板场景：wojuedzhegshineng 原 DP 失败，v56 必须切出首音节 wo 且第 4 位是单字
    SvcSim s{&eng, &d, "wojuedzhegshineng", {}, {}};
    auto dpOnly = eng.SplitSyllables(s.py, L"");
    printf("wojuedzhegshineng 原 DP 切分音节数 = %zu\n", dpOnly.size());
    assert(dpOnly.empty());   // 确认根因：确实整条失败
    s.Refresh();
    assert(s.syls.size() >= 5);
    printf("贪心兜底音节: ");
    for (auto& y : s.syls) printf("%s ", y.c_str());
    printf("\n候选前 9:");
    for (int i = 0; i < 9 && i < (int)s.all.size(); ++i) printf(" %d.%s", i + 1, ToU8(s.all[i]).c_str());
    printf("\n");
    assert(s.all.size() >= 9);
    assert(s.all[3] == U8("我"));   // 第 4 位就是首字「我」

    // 连续逐字选：一路按数字 4 选单字，直到组字串选完
    std::string out;
    for (int step = 0; step < 12 && (s.syls.size() >= 2 || (s.syls.size() == 1 && s.syls[0].size() < s.py.size())); ++step) {
        printf("第%d步 剩余拼音[%s] 首4候选: 1.%s 4.%s ...\n", step + 1, s.py.c_str(),
               ToU8(s.all[0]).c_str(), s.all.size() > 3 ? ToU8(s.all[3]).c_str() : "-");
        assert(s.all.size() > 3 && s.all[3].size() == 1);
        std::string pyBefore = s.py;
        assert(s.PickSingleAt(3, out));
        printf("   选中单字 [%s] -> 上屏并裁切，新剩余 [%s]\n", out.c_str(), s.py.c_str());
        assert(s.py.size() < pyBefore.size());
    }
    // 最后剩单音节（如 neng）时正常出完整候选，验证能收尾
    printf("收尾剩余拼音 [%s] 首选 [%s]\n", s.py.c_str(), s.all.empty() ? "" : ToU8(s.all[0]).c_str());
    assert(!s.all.empty());

    // 2) 正常长串 wojuedzhegeshineng 第 4 位也是「我」
    SvcSim normal{&eng, &d, "wojuedzhegeshineng", {}, {}};
    normal.Refresh();
    printf("正常 wojuedzhegeshineng 第4位 = [%s] 候选数=%zu\n", ToU8(normal.all[3]).c_str(), normal.all.size());
    assert(normal.all[3] == U8("我"));

    // 3) 回归旧场景
    const char* cases[] = {"nihaix", "nihaixia", "haix", "nizaiganshenm"};
    for (auto c : cases) {
        SvcSim r{&eng, &d, c, {}, {}};
        r.Refresh();
        assert(r.all.size() > 3 && r.all[3].size() == 1);
        printf("回归 %s -> 第4位[%s] (总%zu)\n", c, ToU8(r.all[3]).c_str(), r.all.size());
    }

    printf("\n=== SEGMENT v56 TESTS PASSED ===\n");
    return 0;
}
