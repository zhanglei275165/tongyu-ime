#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <map>

// 用户习惯词库（与正式版共享 %APPDATA%\TongyuIME\user_dict.txt）
// 主文件格式：次数\t拼音\t词（UTF-8，可有 BOM）—— 保持旧版兼容
// 扩展文件 user_context.txt：
//   L\t拼音\t词\t最后使用Unix秒
//   B\t上文词\t当前词\t次数          （相邻词联想 bigram）
// v30：同一进程内多个输入法实例可能位于不同 UI 线程，静态 s_udict 被并发读写，
//      所有公开方法用临界区串行化（Windows 临界区可重入）
class UserDict {
public:
    UserDict();
    ~UserDict();
    void Load();
    void Save();              // 写主词频文件
    void Flush();             // 写主词频 + 上下文（脏时才写）

    int  GetCount(const std::string& pinyin, const std::wstring& word) const;
    void AddCount(const std::string& pinyin, const std::wstring& word);

    // 上次上屏词：内部维护，用于相邻词联想
    void NoteCommitted(const std::wstring& word);
    std::wstring LastWord() const;   // 返回拷贝，避免调用方持有无锁引用

    // v39：频率主导的习惯加权（高频词稳定置顶；同级按最近使用；首次选过的新词仍可置顶）
    // 调用前自动检测词库文件变更并重载，保证不同应用进程间的频率同步
    // v46：allowPrefix=false 时只做精确拼音匹配（已拼完的完整音节用，
    // 防止 xia 被 xianz/xianshi 等更长习惯词前缀误拉进来）
    void ApplyHabit(const std::string& pinyin, std::vector<std::wstring>& cands,
                    bool allowPrefix = true);
    void ApplyHabit(const std::string& pinyin, std::vector<std::wstring>& cands,
                    const std::wstring& prevWord, bool allowPrefix = true);

private:
    struct Entry { int count; std::wstring word; };
    int  GetBigram(const std::wstring& prev, const std::wstring& cur) const;
    void LearnPair(const std::wstring& prev, const std::wstring& cur);
    void SaveContext();
    void LoadContext();
    void SyncIfChanged();
    static __int64 FileMtime(const std::wstring& path);

    mutable CRITICAL_SECTION _cs;
    void LoadCustom();

    std::map<std::string, std::vector<Entry>>              _data;      // 拼音 -> 词频
    std::map<std::string, std::map<std::wstring, __int64>> _lastTick;  // 拼音 -> 词 -> 最后使用
    std::map<std::wstring, std::map<std::wstring, int>>    _bigram;    // 上文 -> 当前词 -> 次数
    std::map<std::string, std::vector<Entry>>              _custom;    // v38：用户自定义词（拼音 -> 词）
    std::wstring _path;
    std::wstring _ctxPath;
    std::wstring _customPath;
    std::wstring _lastWord;
    int  _saveCountdown = 4;
    bool _dirty = false;
    __int64 _dataMtime = 0;
    __int64 _customMtime = 0;
    DWORD _lastSyncTick = 0;
};
