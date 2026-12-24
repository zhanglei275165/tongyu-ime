#include "zihui_dict.h"
#include "log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

static std::wstring Utf8ToWide2(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

// v51：全部加边界检查——损坏/截断的 zihui_index.bin 原来会越界读
static unsigned short rd16(const std::string& d, size_t& p) {
    if (p + 2 > d.size()) { p = d.size(); return 0; }
    unsigned short v = (unsigned char)d[p] | ((unsigned char)d[p+1] << 8);
    p += 2; return v;
}
static unsigned int rd32(const std::string& d, size_t& p) {
    if (p + 4 > d.size()) { p = d.size(); return 0; }
    unsigned int v = (unsigned char)d[p] | ((unsigned char)d[p+1]<<8) |
                     ((unsigned char)d[p+2]<<16) | ((unsigned char)d[p+3]<<24);
    p += 4; return v;
}
static std::wstring rdstr(const std::string& d, size_t& p) {
    if (p + 2 > d.size()) { p = d.size(); return L""; }
    int n = rd16(d, p);
    if (n <= 0) return L"";
    size_t bytes = (size_t)n * 2;
    if (p + bytes > d.size() || p + bytes < p) { p = d.size(); return L""; }
    std::wstring w((const wchar_t*)(d.data() + p), n);
    p += bytes;
    return w;
}

void ZihuiDict::Load(const wchar_t* dataDir) {
    _data.clear();
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%ls\\zihui_index.bin", dataDir);
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { tyLog("字汇索引未找到"); return; }
    DWORD size = GetFileSize(h, nullptr);
    if (size < 12 || size > 64 * 1024 * 1024) { CloseHandle(h); return; }
    _data.resize(size);
    DWORD rd = 0;
    ReadFile(h, &_data[0], size, &rd, nullptr);
    CloseHandle(h);
    if (memcmp(_data.data(), "TYZIHUI1", 8) != 0) { _data.clear(); return; }
    tyLog("字汇索引加载 %u 字节", size);
}

std::vector<ZihuiEntry> ZihuiDict::Lookup(wchar_t ch) const {
    std::vector<ZihuiEntry> result;
    if (_data.size() < 12) return result;
    size_t p = 8;
    unsigned int count = rd32(_data, p);
    // 每条长度不定，无法纯二分定位；线性扫描（25000 条、2.4MB，查一次 <10ms）
    for (unsigned int i = 0; i < count && p < _data.size(); ++i) {
        size_t recStart = p;
        if (p + 2 > _data.size()) break;
        if (p > _data.size()) break;
        std::wstring head = rdstr(_data, p);
        ZihuiEntry e;
        e.fanqie = rdstr(_data, p);
        e.zhuyin = rdstr(_data, p);
        e.radical = rdstr(_data, p);
        if (p + 2 > _data.size()) break;
        e.trust = (unsigned char)_data[p++];
        e.setId = (unsigned char)_data[p++];
        e.definition = rdstr(_data, p);
        if (head.size() == 1 && head[0] == ch) {
            e.head = head;
            result.push_back(e);
        }
        if (p <= recStart) break;  // 防止损坏数据死循环
    }
    return result;
}

std::wstring ZihuiDict::Format(wchar_t ch) const {
    auto entries = Lookup(ch);
    if (entries.empty()) return L"";
    std::wstring out;
    out += L"【字彙】"; out += ch; out += L"\r\n";
    const wchar_t* trustName[3] = { L"高", L"中", L"低" };
    const wchar_t* setName[13] = { L"", L"子", L"丑", L"寅", L"卯", L"辰", L"巳",
                                   L"午", L"未", L"申", L"酉", L"戌", L"亥" };
    for (size_t i = 0; i < entries.size(); ++i) {
        auto& e = entries[i];
        out += L"────────────\r\n";
        out += L"["; out += trustName[e.trust % 3]; out += L"] ";
        if (e.setId > 0 && e.setId <= 12) { out += setName[e.setId]; out += L"集 "; }
        if (!e.radical.empty()) { out += L"部首:"; out += e.radical; out += L" "; }
        if (!e.fanqie.empty()) { out += L"反切:"; out += e.fanqie; out += L" "; }
        if (!e.zhuyin.empty()) { out += L"直音:"; out += e.zhuyin; }
        out += L"\r\n";
        out += e.definition;
        out += L"\r\n";
    }
    return out;
}
