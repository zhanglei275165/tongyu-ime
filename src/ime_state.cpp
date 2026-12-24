#include "ime_state.h"
#include <windows.h>
#include <cstdio>
#include <vector>

namespace ImeState {

namespace {
    // 原子存储，避免跨线程撕裂
    volatile LONG g_chineseMode = 1;
    volatile LONG g_chinesePunct = 1;
    volatile LONG g_night = 0;
    // v37：切到英文时记住中文模式下的标点偏好，切回中文时恢复
    // v47：该偏好也持久化到 ini，跨进程共享（不再由英文模式的 Load 清零）
    volatile LONG g_savedPunct = 1;

    // v47：跨进程同步——ime_state.ini 是唯一真相源，读取前按内容签名轻量同步。
    // 用内容签名而非 mtime：NTFS 时间戳粒度下连续两次写入可能同值，会漏检。
    volatile LONG g_lastSig = 0;
    volatile LONG g_lastCheckTick = 0;

    bool EnsureDir(const std::wstring& path) {
        if (path.empty()) return false;
        DWORD attr = GetFileAttributesW(path.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return true;
        // 逐级创建
        std::wstring cur;
        for (size_t i = 0; i <= path.size(); ++i) {
            if (i == path.size() || path[i] == L'\\') {
                if (!cur.empty() && cur.back() != L'\\') {
                    CreateDirectoryW(cur.c_str(), nullptr);
                }
            }
            if (i < path.size()) cur.push_back(path[i]);
        }
        return true;
    }

    LONG FileSig(const std::wstring& path) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return 0;
        char buf[512] = {};
        DWORD n = 0;
        ReadFile(h, buf, sizeof(buf), &n, nullptr);
        CloseHandle(h);
        unsigned long sig = 2166136261UL;
        for (DWORD i = 0; i < n; ++i) {
            sig ^= (unsigned char)buf[i];
            sig *= 16777619UL;
        }
        LONG ret = (LONG)sig;
        return ret ? ret : 1;
    }

    bool RawChineseMode()  { return InterlockedCompareExchange(&g_chineseMode, 0, 0) != 0; }
    bool RawChinesePunct() { return InterlockedCompareExchange(&g_chinesePunct, 0, 0) != 0; }
    bool RawNightMode()    { return InterlockedCompareExchange(&g_night, 0, 0) != 0; }
    bool RawSavedPunct()   { return InterlockedCompareExchange(&g_savedPunct, 0, 0) != 0; }

    void SyncIfChanged();
}

std::wstring StateFilePath() {
    wchar_t appdata[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH)) return L"";
    std::wstring dir = std::wstring(appdata) + L"\\TongyuIME";
    EnsureDir(dir);
    return dir + L"\\ime_state.ini";
}

namespace {
    // 每 100ms 最多检查一次内容签名；变了就整份重载。
    // 本进程 Save() 后会立刻刷新 g_lastSig，不会误触发自己重载。
    void SyncIfChanged() {
        DWORD now = GetTickCount();
        DWORD last = (DWORD)InterlockedCompareExchange(&g_lastCheckTick, 0, 0);
        if (last != 0 && (DWORD)(now - last) < 100) return;
        InterlockedExchange(&g_lastCheckTick, (LONG)now);
        std::wstring path = StateFilePath();
        if (path.empty()) return;
        LONG sig = FileSig(path);
        if (sig == 0 || sig == InterlockedCompareExchange(&g_lastSig, 0, 0)) return;
        Load();
    }
}

bool ChineseMode()  { SyncIfChanged(); return RawChineseMode(); }
bool ChinesePunct() { SyncIfChanged(); return RawChinesePunct(); }
bool NightMode()    { SyncIfChanged(); return RawNightMode(); }

void SetChineseMode(bool b) {
    SyncIfChanged();
    // v37：中英联动标点——切到英文时自动切英文标点；切回中文恢复之前的中文标点偏好
    if (b) {
        InterlockedExchange((volatile LONG*)&g_chinesePunct, RawSavedPunct() ? 1 : 0);
    } else {
        InterlockedExchange((volatile LONG*)&g_savedPunct, RawChinesePunct() ? 1 : 0);
        InterlockedExchange((volatile LONG*)&g_chinesePunct, 0);
    }
    InterlockedExchange((volatile LONG*)&g_chineseMode, b ? 1 : 0);
    Save();
}
void SetChinesePunct(bool b) {
    SyncIfChanged();
    // v37：英文模式下标点必然走英文，禁止打开中文标点（避免状态栏显示与实际不符）
    if (b && !RawChineseMode()) return;
    InterlockedExchange((volatile LONG*)&g_chinesePunct, b ? 1 : 0);
    InterlockedExchange((volatile LONG*)&g_savedPunct, b ? 1 : 0);
    Save();
}
void SetNightMode(bool b) {
    SyncIfChanged();
    InterlockedExchange((volatile LONG*)&g_night, b ? 1 : 0);
    Save();
}

void Save() {
    std::wstring path = StateFilePath();
    if (path.empty()) return;
    wchar_t buf[256];
    swprintf(buf, 256,
        L"[ime]\r\nchinese=%d\r\nchinesepunct=%d\r\nsavedpunct=%d\r\nnight=%d\r\n",
        RawChineseMode() ? 1 : 0, RawChinesePunct() ? 1 : 0,
        RawSavedPunct() ? 1 : 0, RawNightMode() ? 1 : 0);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    // 写 ASCII 内容：内容全是数字与英文键名，直接转窄字节
    int need = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1) { CloseHandle(h); return; }
    // need 含结尾 NUL。分配 need 字节给转换函数，写盘时只写 need-1（去掉 NUL）
    std::vector<char> tmp((size_t)need, '\0');
    WideCharToMultiByte(CP_UTF8, 0, buf, -1, tmp.data(), need, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(h, tmp.data(), (DWORD)(need - 1), &written, nullptr);
    CloseHandle(h);
    InterlockedExchange(&g_lastSig, FileSig(path));
    InterlockedExchange(&g_lastCheckTick, (LONG)GetTickCount());
}

void Load() {
    std::wstring path = StateFilePath();
    if (path.empty()) return;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    char raw[1024] = {};
    DWORD read = 0;
    ReadFile(h, raw, sizeof(raw) - 1, &read, nullptr);
    CloseHandle(h);
    std::string s(raw, read);
    auto get = [&](const char* key, int def) -> int {
        std::string pat = std::string(key) + "=";
        size_t p = s.find(pat);
        if (p == std::string::npos) return def;
        p += pat.size();
        // 注意：累加器必须从 0 起，不能用 def 当初值（否则 1*10+0=10 这类错误）
        int v = 0;
        bool neg = false;
        if (p < s.size() && (s[p] == '-' || s[p] == '+')) { neg = (s[p] == '-'); ++p; }
        bool any = false;
        while (p < s.size() && s[p] >= '0' && s[p] <= '9') {
            v = v * 10 + (s[p] - '0');
            any = true;
            ++p;
        }
        if (!any) return def;   // 键存在但值无效 -> 用默认值
        return neg ? -v : v;
    };
    int cm = get("chinese", 1) ? 1 : 0;
    int cp = get("chinesepunct", 1) ? 1 : 0;
    // v37：兼容旧配置（英文模式 + 中文标点=1 这种不一致组合）
    if (!cm) cp = 0;
    // v47：中文标点偏好独立持久化；旧 ini 无 savedpunct 时按中文态推定（默认开）
    int sp = get("savedpunct", cm ? cp : 1) ? 1 : 0;
    if (cm) sp = cp;
    InterlockedExchange((volatile LONG*)&g_chineseMode,  cm);
    InterlockedExchange((volatile LONG*)&g_chinesePunct, cp);
    InterlockedExchange((volatile LONG*)&g_savedPunct,   sp);
    InterlockedExchange((volatile LONG*)&g_night,        get("night", 0) ? 1 : 0);
    InterlockedExchange(&g_lastSig, FileSig(path));
    InterlockedExchange(&g_lastCheckTick, (LONG)GetTickCount());
}

} // namespace ImeState
