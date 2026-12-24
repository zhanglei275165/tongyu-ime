#include "user_dict.h"
#include "log.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <algorithm>

namespace {
// 临界区 RAII（Windows CRITICAL_SECTION 同线程可重入，Flush→Save 递归加锁安全）
struct DictLock {
    CRITICAL_SECTION* cs;
    explicit DictLock(CRITICAL_SECTION* c) : cs(c) { EnterCriticalSection(cs); }
    ~DictLock() { LeaveCriticalSection(cs); }
};
}

UserDict::UserDict() { InitializeCriticalSection(&_cs); }
UserDict::~UserDict() { DeleteCriticalSection(&_cs); }

static std::wstring Utf8ToWide2(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(n - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

static std::string ReadAllText(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    std::string all;
    char buf[4096];
    DWORD rd = 0;
    while (ReadFile(h, buf, sizeof(buf), &rd, nullptr) && rd) all.append(buf, rd);
    CloseHandle(h);
    if (all.compare(0, 3, "\xEF\xBB\xBF") == 0) all.erase(0, 3);
    return all;
}

static bool WriteAllText(const std::wstring& path, const std::string& data) {
    // 原子写：临时文件 + MoveReplace
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(h, data.c_str(), (DWORD)data.size(), &written, nullptr);
    CloseHandle(h);
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

static __int64 FileMtimeImpl(const std::wstring& path) {
    if (path.empty()) return 0;
    WIN32_FILE_ATTRIBUTE_DATA fa = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return 0;
    ULARGE_INTEGER t;
    t.LowPart = fa.ftLastWriteTime.dwLowDateTime;
    t.HighPart = fa.ftLastWriteTime.dwHighDateTime;
    return (__int64)t.QuadPart;
}

void UserDict::Load() {
    DictLock lk(&_cs);
    char appdata[MAX_PATH] = {};
    GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
    std::string dir = std::string(appdata) + "\\TongyuIME";
    CreateDirectoryA(dir.c_str(), nullptr);   // 全新用户目录不存在时先建，否则后续写盘失败
    _path = Utf8ToWide2(dir + "\\user_dict.txt");
    _ctxPath = Utf8ToWide2(dir + "\\user_context.txt");
    _customPath = Utf8ToWide2(dir + "\\user_words.txt");
    _data.clear();
    _lastTick.clear();
    _custom.clear();
    _bigram.clear();
    _lastWord.clear();
    _dirty = false;
    _saveCountdown = 4;

    std::string all = ReadAllText(_path);
    size_t pos = 0;
    while (pos < all.size()) {
        size_t eol = all.find('\n', pos);
        std::string line = all.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = (eol == std::string::npos) ? all.size() : eol + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;
        int count = atoi(line.substr(0, t1).c_str());
        std::string py = line.substr(t1 + 1, t2 - t1 - 1);
        std::wstring word = Utf8ToWide2(line.substr(t2 + 1));
        if (count <= 0 || py.empty() || word.empty()) continue;
        auto& vec = _data[py];
        bool found = false;
        for (auto& e : vec) if (e.word == word) { e.count = count; found = true; break; }
        if (!found) vec.push_back({ count, word });
    }
    LoadContext();
    LoadCustom();
    _dataMtime = FileMtimeImpl(_path);
    _customMtime = FileMtimeImpl(_customPath);
    _lastSyncTick = GetTickCount();
    tyLog("习惯词库加载 %zu 组, bigram %zu 组, 自定义词 %zu 组",
          _data.size(), _bigram.size(), _custom.size());
}

// v39：各应用进程各自加载一份 DLL/词库缓存，别的进程上屏积累的新频率不会自动可见。
// 每次取候选前轻量检查词库文件修改时间，变了则先落盘本实例脏数据再重载（200ms 节流）。
void UserDict::SyncIfChanged() {
    DWORD now = GetTickCount();
    if (_lastSyncTick != 0 && now - _lastSyncTick < 200) return;
    _lastSyncTick = now;
    __int64 dm = FileMtimeImpl(_path);
    __int64 cm = FileMtimeImpl(_customPath);
    if (dm == _dataMtime && cm == _customMtime) return;
    tyLog("习惯词库检测到外部更新，重载 (data %I64d->%I64d, custom %I64d->%I64d)",
          _dataMtime, dm, _customMtime, cm);
    Flush();   // 先把本进程未落盘的新词频写出去，避免被重载覆盖
    Load();
}

// v38：用户自定义词 user_words.txt（UTF-8，每行「拼音<TAB>词」）
// 用于人名/生僻词等主词库没有的词，命中后直接进候选（按勾选/选择优先）
void UserDict::LoadCustom() {
    std::string all = ReadAllText(_customPath);
    size_t pos = 0;
    while (pos < all.size()) {
        size_t eol = all.find('\n', pos);
        std::string line = all.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = (eol == std::string::npos) ? all.size() : eol + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t t = line.find('\t');
        if (t == std::string::npos || t == 0) continue;
        std::string py = line.substr(0, t);
        std::wstring word = Utf8ToWide2(line.substr(t + 1));
        if (py.empty() || word.empty()) continue;
        auto& vec = _custom[py];
        bool found = false;
        for (auto& e : vec) if (e.word == word) { found = true; break; }
        if (!found) vec.push_back({ 1, word });
    }
}

void UserDict::LoadContext() {
    std::string all = ReadAllText(_ctxPath);
    size_t pos = 0;
    while (pos < all.size()) {
        size_t eol = all.find('\n', pos);
        std::string line = all.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = (eol == std::string::npos) ? all.size() : eol + 1;
        if (line.empty() || line.back() == '\r') {
            if (line.empty()) continue;
            line.pop_back();
        }
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        std::string kind = line.substr(0, t1);
        if (kind == "L") {
            size_t t2 = line.find('\t', t1 + 1);
            size_t t3 = (t2 == std::string::npos) ? std::string::npos : line.find('\t', t2 + 1);
            if (t2 == std::string::npos || t3 == std::string::npos) continue;
            std::string py = line.substr(t1 + 1, t2 - t1 - 1);
            std::wstring word = Utf8ToWide2(line.substr(t2 + 1, t3 - t2 - 1));
            __int64 tick = _atoi64(line.substr(t3 + 1).c_str());
            if (!py.empty() && !word.empty()) _lastTick[py][word] = tick;
        } else if (kind == "B") {
            size_t t2 = line.find('\t', t1 + 1);
            size_t t3 = (t2 == std::string::npos) ? std::string::npos : line.find('\t', t2 + 1);
            if (t2 == std::string::npos || t3 == std::string::npos) continue;
            std::wstring prev = Utf8ToWide2(line.substr(t1 + 1, t2 - t1 - 1));
            std::wstring cur = Utf8ToWide2(line.substr(t2 + 1, t3 - t2 - 1));
            int cnt = atoi(line.substr(t3 + 1).c_str());
            if (!prev.empty() && !cur.empty() && cnt > 0) _bigram[prev][cur] = cnt;
        }
    }
}

void UserDict::Save() {
    DictLock lk(&_cs);
    if (!_dirty || _path.empty()) return;
    std::string out = "\xEF\xBB\xBF";
    for (auto& kv : _data) {
        for (auto& e : kv.second) {
            char cnt[16];
            _snprintf(cnt, 15, "%d", e.count);
            out += cnt; out += '\t'; out += kv.first; out += '\t';
            out += WideToUtf8(e.word); out += "\r\n";
        }
    }
    if (!WriteAllText(_path, out)) tyLog("习惯词库写失败");
}

void UserDict::SaveContext() {
    DictLock lk(&_cs);
    if (!_dirty || _ctxPath.empty()) return;
    std::string out;
    for (auto& kv : _lastTick)
        for (auto& e : kv.second) {
            char tick[32];
            _snprintf(tick, 31, "%I64d", e.second);
            out += "L\t"; out += kv.first; out += '\t';
            out += WideToUtf8(e.first); out += '\t'; out += tick; out += "\r\n";
        }
    for (auto& kv : _bigram)
        for (auto& e : kv.second) {
            char cnt[16];
            _snprintf(cnt, 15, "%d", e.second);
            out += "B\t"; out += WideToUtf8(kv.first); out += '\t';
            out += WideToUtf8(e.first); out += '\t'; out += cnt; out += "\r\n";
        }
    if (!WriteAllText(_ctxPath, out)) tyLog("习惯上下文写失败");
}

void UserDict::Flush() {
    DictLock lk(&_cs);
    if (!_dirty) return;
    Save();
    SaveContext();
    _dirty = false;
}

int UserDict::GetCount(const std::string& pinyin, const std::wstring& word) const {
    DictLock lk(&_cs);
    auto it = _data.find(pinyin);
    if (it == _data.end()) return 0;
    for (auto& e : it->second) if (e.word == word) return e.count;
    return 0;
}

void UserDict::AddCount(const std::string& pinyin, const std::wstring& word) {
    if (pinyin.empty() || word.empty()) return;
    DictLock lk(&_cs);
    auto& vec = _data[pinyin];
    bool found = false;
    for (auto& e : vec) if (e.word == word) { e.count++; found = true; break; }
    if (!found) vec.push_back({ 1, word });
    _lastTick[pinyin][word] = (__int64)time(nullptr);
    _dirty = true;
    // 超限时淘汰频次最低的条目，避免误删高频常用词（原版固定删第一条）
    if (vec.size() > 32) {
        size_t victim = 0;
        for (size_t i = 1; i < vec.size(); ++i)
            if (vec[i].count < vec[victim].count) victim = i;
        vec.erase(vec.begin() + victim);
    }
    // v51：限制拼音键总数（每个上屏拼音都会建新 key 且原来永不清理，文件无限膨胀）。
    // 超过上限时一次性淘汰「总次数最低、最久未使用」的一批键，摊薄扫描开销；
    // 同时清掉这些词在 _lastTick 里的记录，避免时间表无限增长
    const size_t kMaxPinyinKeys = 4000;
    if (_data.size() > kMaxPinyinKeys + 1000) {
        struct KeyRank { int total; __int64 newest; std::string key; };
        std::vector<KeyRank> rank;
        rank.reserve(_data.size());
        for (auto& kv : _data) {
            int total = 0;
            __int64 newest = 0;
            auto lt = _lastTick.find(kv.first);
            for (auto& e : kv.second) {
                total += e.count;
                if (lt != _lastTick.end()) {
                    auto wt = lt->second.find(e.word);
                    if (wt != lt->second.end() && wt->second > newest) newest = wt->second;
                }
            }
            rank.push_back({ total, newest, kv.first });
        }
        std::sort(rank.begin(), rank.end(), [](const KeyRank& a, const KeyRank& b) {
            if (a.total != b.total) return a.total < b.total;
            return a.newest < b.newest;
        });
        size_t kill = rank.size() - kMaxPinyinKeys;
        for (size_t i = 0; i < kill; ++i) {
            if (rank[i].key == pinyin) continue;   // 正在用的键不淘汰
            _data.erase(rank[i].key);
            _lastTick.erase(rank[i].key);
        }
    }
    // 延迟落盘：避免每次上屏都整文件重写（原版每次都写，长词库会卡）
    if (--_saveCountdown <= 0) { Flush(); _saveCountdown = 4; }
}

void UserDict::NoteCommitted(const std::wstring& word) {
    if (word.empty()) return;
    DictLock lk(&_cs);
    if (!_lastWord.empty() && _lastWord != word) LearnPair(_lastWord, word);
    _lastWord = word;
}

std::wstring UserDict::LastWord() const {
    DictLock lk(&_cs);
    return _lastWord;
}

void UserDict::LearnPair(const std::wstring& prev, const std::wstring& cur) {
    if (prev.empty() || cur.empty()) return;
    DictLock lk(&_cs);
    auto& m = _bigram[prev];
    bool found = false;
    for (auto& e : m) if (e.first == cur) { if (e.second < 100000) e.second++; found = true; break; }
    if (!found) m[cur] = 1;
    _dirty = true;
}

int UserDict::GetBigram(const std::wstring& prev, const std::wstring& cur) const {
    if (prev.empty()) return 0;
    DictLock lk(&_cs);
    auto it = _bigram.find(prev);
    if (it == _bigram.end()) return 0;
    auto it2 = it->second.find(cur);
    return it2 == it->second.end() ? 0 : it2->second;
}

// v51：先拷一份上文再进锁——4 参版本里 SyncIfChanged() 可能触发 Load() 清空 _lastWord，
// 直接传引用会导致 bigram 联想偶发失效
void UserDict::ApplyHabit(const std::string& pinyin, std::vector<std::wstring>& cands,
                          bool allowPrefix) {
    SyncIfChanged();
    std::wstring prev;
    {
        DictLock lk(&_cs);
        prev = _lastWord;
    }
    ApplyHabit(pinyin, cands, prev, allowPrefix);
}

void UserDict::ApplyHabit(const std::string& pinyin, std::vector<std::wstring>& cands,
                          const std::wstring& prevWord, bool allowPrefix) {
    SyncIfChanged();
    DictLock lk(&_cs);
    if (pinyin.empty()) return;

    __int64 now = (__int64)time(nullptr);
    const __int64 DAY = 86400;
    struct Scored {
        std::wstring word;
        double score;
        bool exact;       // 精确拼音匹配优先于前缀（未拼完）匹配
        bool custom;      // 自定义词单独一档，排在「实际选过的词」之后
    };
    std::vector<Scored> scored;

    // v39 频率主导评分：
    //   每多使用 1 次 +100 分；新鲜度/联想加成封顶 60 分（不足 1 次频率），
    //   因此高频词稳定压过低频词，「你好」用得多就一直排最前；
    //   同频次内按最近使用时间排序，保证 v38「第一次选了倪海厦，下次就第一」不退化。
    //   （v38 旧公式 tier + tick + count*10 中 tick≈1.8e9 淹没了 tier 和 count，实为纯按最近时间）
    // v46：只在尾部未拼完时允许前缀预测；完整音节（如 xia）只做精确匹配
    bool prefixAllowed = allowPrefix && pinyin.size() >= 3;
    // v51：不再全表扫描所有历史拼音键（O(全部键)，词库越大每次按键越慢），
    // 改为精确 find + 前缀 lower_bound 区间遍历：只碰真正相关的键
    auto scan = [&](const std::map<std::string, std::vector<Entry>>& src, bool isCustom) {
        auto addEntries = [&](const std::string& key, const std::vector<Entry>& vec, bool exact, bool pref) {
            for (auto& e : vec) {
                __int64 tick = 0;
                if (!isCustom) {
                    auto lt = _lastTick.find(key);
                    if (lt != _lastTick.end()) {
                        auto wt = lt->second.find(e.word);
                        if (wt != lt->second.end()) tick = wt->second;
                    }
                }
                double base = (double)e.count;
                double score = base * 100.0;
                if (tick > 0) {
                    __int64 age = now - tick;
                    if (age < 0) age = 0;
                    double fresh = (age < DAY) ? 60.0 : (age < 7 * DAY) ? 35.0 :
                                   (age < 30 * DAY) ? 15.0 : 0.0;
                    double recency = 1.0 / (1.0 + (double)age / 3600.0);  // (0,1]，同档精确排序
                    double bg = (double)GetBigram(prevWord, e.word) * 20.0;
                    if (bg > 60.0) bg = 60.0;
                    score += fresh + recency + bg;
                }
                if (pref) score *= 0.5;      // 未拼完的前缀命中降权，精确命中优先
                if (isCustom) {
                    // 自定义词：始终进候选，但排在「用户实际选过的词」之后
                    score = 1000.0 + base * 10.0 + (pref ? -100.0 : 0.0);
                }
                scored.push_back({ e.word, score, exact, isCustom });
            }
        };
        auto it = src.find(pinyin);
        if (it != src.end()) addEntries(it->first, it->second, true, false);
        if (!prefixAllowed) return;
        for (auto it2 = src.lower_bound(pinyin); it2 != src.end(); ++it2) {
            const std::string& key = it2->first;
            if (key.compare(0, pinyin.size(), pinyin) != 0) break;   // 前缀区间结束
            if (key == pinyin) continue;
            if (key.size() - pinyin.size() > 4) continue;
            addEntries(key, it2->second, false, true);
        }
    };
    scan(_data, false);
    scan(_custom, true);
    if (scored.empty()) return;

    // 排序：实际选过的词优先 > 自定义词；同类按分数降序；同分按精确匹配优先
    std::stable_sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
        if (a.custom != b.custom) return !a.custom;
        if (a.score != b.score) return a.score > b.score;
        return a.exact && !b.exact;
    });

    // v38：把习惯词/自定义词直接放到候选最前（词库里没有的词也要进候选，去重）。
    // 最多 4 条，且给自定义词留至少 1 个位置，避免人名/生词被习惯词挤掉。
    const int kMaxPreferred = 4;
    int pos = 0, habitCnt = 0, customCnt = 0;
    for (size_t i = 0; i < scored.size() && pos < kMaxPreferred; ++i) {
        // 同一词可能同时来自习惯库和自定义词，已提过就直接跳过（否则会把首位的它挪到后面）
        if (std::find(cands.begin(), cands.begin() + pos, scored[i].word) != cands.begin() + pos)
            continue;
        if (scored[i].custom && customCnt >= 1) continue;
        if (!scored[i].custom && habitCnt >= 3) continue;
        auto found = std::find(cands.begin() + pos, cands.end(), scored[i].word);
        if (found != cands.end()) cands.erase(found);
        cands.insert(cands.begin() + pos, scored[i].word);
        ++pos;
        if (scored[i].custom) ++customCnt; else ++habitCnt;
    }
}
