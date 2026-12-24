// v57 验证：长句逐字选词后记住整句，下次打同一拼音串直接排第 1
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

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    char temp[MAX_PATH] = {};
    GetEnvironmentVariableA("TEMP", temp, MAX_PATH);
    std::string dir = std::string(temp) + "\\tongyu_seg_habit_v57_test";
    CreateDirectoryA(dir.c_str(), nullptr);
    std::string sub = dir + "\\TongyuIME";
    CreateDirectoryA(sub.c_str(), nullptr);
    DeleteFileA((sub + "\\user_dict.txt").c_str());
    DeleteFileA((sub + "\\user_context.txt").c_str());
    DeleteFileA((sub + "\\user_words.txt").c_str());
    SetEnvironmentVariableA("APPDATA", dir.c_str());

    const std::string fullKey = "wojuedzhegshineng";  // 老板截图那串
    const std::wstring customWhole = U8("我觉着这个使能");

    {
        UserDict d; d.Load();
        // 模拟第一轮：先检查习惯库尚未记录整句
        printf("学习前整句计数=%d\n", d.GetCount(fullKey, customWhole));
        assert(d.GetCount(fullKey, customWhole) == 0);

        // 逐字分段选了 6 段：我 / 觉 / 的 / 这 / 个 / 是，最后整段收尾「能」-> 自拼句
        const char* segs[6] = { "wo", "jue", "d", "zhe", "g", "shi" };
        const wchar_t* chs[6] = { L"我", L"觉", L"的", L"这", L"个", L"是" };
        for (int i = 0; i < 6; ++i) {
            d.AddCount(segs[i], chs[i]);
            d.NoteCommitted(chs[i]);
        }
        // LearnWholeSentence 行为
        d.AddCount(fullKey, customWhole);
        d.NoteCommitted(customWhole);
        d.Flush();   // 模拟立即落盘
    }

    // 第二个实例重载（模拟换了应用进程或重启后）
    {
        UserDict d2; d2.Load();
        auto cands = std::vector<std::wstring>{ U8("我觉得这个使能"), U8("我觉得这个问题使能") };
        bool complete = false;  // 简拼串 IsCompletePinyin=false，但精确匹配仍应生效
        d2.ApplyHabit(fullKey, cands, d2.LastWord(), complete);
        printf("重载后精确键候选第1 = [%s]\n", ToU8(cands[0]).c_str());
        assert(cands[0] == customWhole);   // 自选整句排第 1

        // 单字习惯也记住了：wo 首选是我
        auto wo = std::vector<std::wstring>{ U8("卧"), U8("我") };
        d2.ApplyHabit("wo", wo, L"", false);
        printf("重载后 wo 习惯首位 = [%s]\n", ToU8(wo[0]).c_str());
        assert(wo[0] == U8("我"));

        // 无关拼音串不受影响
        auto other = std::vector<std::wstring>{ U8("今天天气不错") };
        d2.ApplyHabit("jintiantianqibucuo", other, L"", false);
        assert(other[0] == U8("今天天气不错"));
        printf("无关串首选未污染 = [%s]\n", ToU8(other[0]).c_str());
    }

    printf("\n=== SEG HABIT v57 TESTS PASSED ===\n");
    return 0;
}
