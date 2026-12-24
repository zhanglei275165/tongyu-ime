#include "chinese_convert.h"
#include <windows.h>

#define LCMAP_SIMPLIFIED_CHINESE   0x02000000
#define LCMAP_TRADITIONAL_CHINESE  0x04000000

static std::wstring AppDataFile() {
    wchar_t appdata[MAX_PATH] = {};
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (!appdata[0]) return L"";
    std::wstring dir = std::wstring(appdata) + L"\\TongyuIME";
    CreateDirectoryW(dir.c_str(), nullptr);   // 首次运行目录可能不存在，先建再写设置
    return dir + L"\\settings.ini";
}

static int ReadInt(const wchar_t* key, int def) {
    return GetPrivateProfileIntW(L"TongyuIME", key, def, AppDataFile().c_str());
}
static void WriteInt(const wchar_t* key, int v) {
    wchar_t buf[16];
    swprintf(buf, 16, L"%d", v);
    WritePrivateProfileStringW(L"TongyuIME", key, buf, AppDataFile().c_str());
}

// v51：缓存模式值。原来每次 Mode() 都 GetPrivateProfileIntW 读盘，繁体模式2 时
// RefreshCandidates 对每个候选调 ForCandidate→Mode()，一次按键最多 55+ 次文件读。
// 这里缓存 2 秒（其他进程改了设置也能很快感知），SetMode 立即更新。
static volatile LONG g_cachedMode = -1;
static volatile LONG g_modeTick = 0;

int ChineseConvert::Mode() {
    DWORD now = GetTickCount();
    LONG cur = g_cachedMode;
    if (cur >= 0 && (DWORD)(now - (DWORD)g_modeTick) < 2000) return (int)cur;
    int m = ReadInt(L"TradMode", 0);
    m = (m >= 0 && m <= 2) ? m : 0;
    g_cachedMode = m;
    g_modeTick = (LONG)now;
    return m;
}
void ChineseConvert::SetMode(int m) {
    if (m < 0 || m > 2) m = 0;
    WriteInt(L"TradMode", m);
    g_cachedMode = m;
    g_modeTick = (LONG)GetTickCount();
}

static std::wstring MapText(const std::wstring& s, DWORD flag) {
    if (s.empty()) return L"";
    int n = (int)s.size() * 2 + 8;
    std::wstring out((size_t)n, 0);
    int got = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flag, s.c_str(), (int)s.size(),
                            &out[0], n, nullptr, nullptr, 0);
    if (got <= 0) return s;
    out.resize(got);
    return out;
}

std::wstring ChineseConvert::ToTraditional(const std::wstring& s) {
    return MapText(s, LCMAP_TRADITIONAL_CHINESE);
}
std::wstring ChineseConvert::ToSimplified(const std::wstring& s) {
    return MapText(s, LCMAP_SIMPLIFIED_CHINESE);
}

std::wstring ChineseConvert::ForCandidate(const std::wstring& s) {
    return Mode() == 2 ? ToTraditional(s) : s;
}
std::wstring ChineseConvert::ForCommit(const std::wstring& s) {
    return Mode() >= 1 ? ToTraditional(s) : s;
}
