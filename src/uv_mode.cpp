#include "uv_mode.h"
#include "log.h"
#include <windows.h>
#include <cwchar>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <functional>
#include <set>
#include <algorithm>

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

static std::wstring DigLower() { return L"零一二三四五六七八九"; }
static std::wstring DigUpper() { return L"零壹贰叁肆伍陆柒捌玖"; }

// v51：可重入锁 RAII
struct UvLock {
    CRITICAL_SECTION* c;
    explicit UvLock(CRITICAL_SECTION* p) : c(p) { EnterCriticalSection(c); }
    ~UvLock() { LeaveCriticalSection(c); }
};

UvMode::UvMode(const wchar_t* rimeDataDir) {
    InitializeCriticalSection(&_cs);
    std::wstring dir = rimeDataDir;
    LoadSymbols((dir + L"\\symbols.yaml").c_str());
    _strokePath = dir + L"\\stroke.dict.yaml";
    _componentPath = dir + L"\\component_index.bin";
}

UvMode::~UvMode() {
    DeleteCriticalSection(&_cs);
}

// ============ symbols.yaml 加载 ============
static std::vector<std::wstring> ParseSymbolList(const std::string& inner) {
    std::vector<std::wstring> result;
    size_t pos = 0;
    while (pos < inner.size()) {
        size_t comma = inner.find(',', pos);
        std::string part = inner.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        // trim 空白和引号
        size_t b = part.find_first_not_of(" '\t");
        size_t e = part.find_last_not_of(" '\t");
        if (b != std::string::npos && e >= b) {
            std::wstring s = Utf8ToWide(part.substr(b, e - b + 1));
            if (!s.empty()) result.push_back(s);
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return result;
}

void UvMode::LoadSymbols(const wchar_t* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    bool inSymbols = false;
    std::string currentTag;
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        std::string t = line;
        // 左侧 trim 用于判断
        size_t nb = t.find_first_not_of(" \t");
        std::string trimmed = (nb == std::string::npos) ? "" : t.substr(nb);
        if (trimmed == "symbols:") { inSymbols = true; continue; }
        if (!inSymbols) continue;
        if (!trimmed.empty() && trimmed[0] == '#') continue;
        // 顶层键（无缩进）→ symbols 段结束
        if (!line.empty() && line[0] != ' ' && line[0] != '\t') break;
        // 形如  '/fh': [ ©, ®, … ]
        // 手写解析：找 '/xxx':  和 [
        size_t q1 = trimmed.find("'/");
        if (q1 == 0 || (trimmed.size() > 1 && trimmed.compare(0, 1, "'") == 0 && trimmed.compare(1, 1, "/") == 0)) {
            size_t q2 = trimmed.find("':", q1 + 2);
            if (q2 != std::string::npos) {
                currentTag = trimmed.substr(q1 + 2, q2 - q1 - 2);
                size_t lb = trimmed.find('[', q2);
                size_t rb = trimmed.rfind(']');
                if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
                    auto list = ParseSymbolList(trimmed.substr(lb + 1, rb - lb - 1));
                    if (!list.empty()) _symbols[currentTag] = list;
                }
                continue;
            }
        }
        // 跨行追加
        if (!currentTag.empty() && trimmed.find(',') != std::string::npos &&
            trimmed.find(':') == std::string::npos && _symbols.count(currentTag)) {
            auto more = ParseSymbolList(trimmed);
            for (auto& s : more) _symbols[currentTag].push_back(s);
        }
    }
}

std::vector<std::wstring> UvMode::GetSymbolCandidates(const std::string& tag) const {
    if (tag.empty()) return {};
    auto it = _symbols.find(tag);
    if (it != _symbols.end()) return it->second;
    return {};
}

// ============ 动态候选 ============
// 数字串 → 中文。upper=大写（壹贰叁）；yearMode=逐位读（二〇一六）
static std::wstring NumberToChinese(const std::string& digits, bool upper, bool yearMode = false) {
    if (digits.empty()) return L"";
    std::wstring dig = upper ? DigUpper() : DigLower();
    if (yearMode) {
        std::wstring tmp;
        for (char c : digits) tmp += (c >= '0' && c <= '9') ? std::wstring(1, dig[c - '0']) : std::wstring(1, (wchar_t)(unsigned char)c);
        return tmp;
    }
    long long n = _atoi64(digits.c_str());
    if (n == 0 && digits != "0") return Utf8ToWide(digits);
    if (n == 0) return L"零";
    long long yi = n / 100000000; n %= 100000000;
    long long wan = n / 10000; n %= 10000;
    long long ge = n;
    std::wstring sb;
    bool first = true;
    auto FourDigit = [upper](long long v) -> std::wstring {
        std::wstring dig = upper ? DigUpper() : DigLower();
        const wchar_t* units = upper ? L"拾佰仟" : L"十百千";  // units[0]=十位
        if (v <= 0 || v > 9999) return L"";
        std::wstring s;
        int ds[4] = { (int)(v / 1000) % 10, (int)(v / 100) % 10, (int)(v / 10) % 10, (int)(v % 10) };
        bool needZero = false;
        for (int i = 0; i < 4; i++) {
            if (ds[i] == 0) { needZero = !s.empty(); continue; }
            if (needZero) { s += dig[0]; needZero = false; }
            s += dig[ds[i]];
            if (i < 3) s += units[2 - i];  // i=0→仟 i=1→佰 i=2→十
        }
        return s;
    };
    if (yi > 0) { sb += FourDigit(yi) + L"亿"; first = false; }
    if (wan > 0) {
        std::wstring s = FourDigit(wan);
        if (first && !upper && wan < 20 && s.rfind(L"一十", 0) == 0) s = s.substr(1);
        if (!first && wan < 1000) sb += dig[0];
        sb += s + L"万";
        first = false;
    }
    if (ge > 0) {
        std::wstring s = FourDigit(ge);
        if (first && !upper && ge < 20 && s.rfind(L"一十", 0) == 0) s = s.substr(1);
        if (!first && ge < 1000) sb += dig[0];
        sb += s;
    }
    return sb.empty() ? L"零" : sb;
}

static std::wstring FracDigits(const std::string& fp, bool upper) {
    std::wstring dig = upper ? DigUpper() : DigLower();
    std::wstring sb;
    for (char c : fp) if (c >= '0' && c <= '9') sb += dig[c - '0'];
    return sb;
}

static std::wstring MoneyLower(const std::string& ip, const std::string& fp) {
    std::wstring dig = DigLower();
    std::wstring cn = NumberToChinese(ip, false);
    if (fp.empty()) return cn + L"元";
    int j = fp[0] - '0';
    int f = fp.size() > 1 ? fp[1] - '0' : -1;
    std::wstring sb;
    if (cn != L"零") { sb = cn; sb += L"元"; }
    if (j > 0) sb += dig[j] + std::wstring(L"角");
    else if (f > 0) sb += L"零";
    if (f > 0) sb += dig[f] + std::wstring(L"分");
    return sb;
}

static std::wstring MoneyUpper(const std::string& ip, const std::string& fp) {
    std::wstring dig = DigUpper();
    std::wstring up = NumberToChinese(ip, true);
    if (fp.empty()) return up + L"元整";
    int j = fp[0] - '0';
    int f = fp.size() > 1 ? fp[1] - '0' : -1;
    std::wstring sb;
    if (up != L"零") { sb = up; sb += L"元"; }
    if (j == 0 && f <= 0) return sb + L"整";
    if (j > 0) sb += dig[j] + std::wstring(L"角");
    else if (f > 0) sb += L"零";
    if (f > 0) sb += dig[f] + std::wstring(L"分");
    else if (j > 0) sb += L"整";
    return sb;
}

// ============ 公式计算器（递归下降，照 C# 移植）============
namespace {
struct Calc {
    const char* src;
    size_t pos;
    bool ok;
    double CalcFactor() {
        while (pos < len() && src[pos] == ' ') pos++;
        // v51：支持一元正负号（负数参与运算）
        if (pos < len() && (src[pos] == '-' || src[pos] == '+')) {
            char sign = src[pos++];
            double v = CalcFactor();
            return sign == '-' ? -v : v;
        }
        if (pos < len() && src[pos] == '(') {
            pos++;
            double v = CalcExpr();
            while (pos < len() && src[pos] == ' ') pos++;
            if (pos < len() && src[pos] == ')') pos++;
            else { ok = false; return 0; }
            return v;
        }
        size_t start = pos;
        while (pos < len() && ((src[pos] >= '0' && src[pos] <= '9') || src[pos] == '.')) pos++;
        if (pos == start) { ok = false; return 0; }
        return atof(std::string(src + start, pos - start).c_str());
    }
    double CalcTerm() {
        double v = CalcFactor();
        while (ok) {
            while (pos < len() && src[pos] == ' ') pos++;
            if (pos < len() && (src[pos] == '*' || src[pos] == '/')) {
                char op = src[pos++];
                double r = CalcFactor();
                v = op == '*' ? v * r : v / r;
            } else return v;
        }
        return v;
    }
    double CalcExpr() {
        double v = CalcTerm();
        while (ok) {
            while (pos < len() && src[pos] == ' ') pos++;
            if (pos < len() && (src[pos] == '+' || src[pos] == '-')) {
                char op = src[pos++];
                double r = CalcTerm();
                v = op == '+' ? v + r : v - r;
            } else return v;
        }
        return v;
    }
    size_t len() const { return strlen(src); }
};
}

static bool TryCalc(const std::string& s, double& v) {
    Calc c{ s.c_str(), 0, true };
    v = c.CalcExpr();
    while (c.pos < c.len() && s[c.pos] == ' ') c.pos++;
    return c.ok && c.pos >= c.len();
}

static std::wstring FormatNum(double v) {
    wchar_t buf[64];
    if (!isfinite(v)) return L"";   // v51：除零/溢出（inf/nan）不输出 "inf"
    if (v == floor(v) && fabs(v) < 1e15) {
        _i64tow((long long)v, buf, 10);
        return buf;
    }
    _snwprintf(buf, 63, L"%.6f", v);
    std::wstring r = buf;
    // 去尾部 0
    size_t dot = r.find(L'.');
    if (dot != std::wstring::npos) {
        size_t last = r.find_last_not_of(L"0");
        if (last == dot) last = dot - 1;
        r = r.substr(0, last + 1);
    }
    return r;
}

std::vector<std::wstring> UvMode::GetDynamicCandidates(const std::string& tagRaw) const {
    if (tagRaw.empty()) return {};
    std::string tag = tagRaw;
    for (auto& c : tag) if (c >= 'A' && c <= 'Z') c += 32;

    try {
        // 日期 2016.8.8 / 2016/8/8
        {
            size_t p1 = tag.find_first_of("./");
            if (p1 == 4 && tag.size() > p1 + 1) {
                bool digitsOk = true;
                for (size_t i = 0; i < 4; i++) if (!isdigit((unsigned char)tag[i])) digitsOk = false;
                if (digitsOk) {
                    size_t p2 = tag.find_first_of("./", p1 + 1);
                    int y = atoi(tag.substr(0, 4).c_str());
                    int mo = atoi(tag.substr(p1 + 1, (p2 == std::string::npos ? tag.size() : p2) - p1 - 1).c_str());
                    bool hasDay = false; int dy = 0;
                    if (p2 != std::string::npos) { hasDay = true; dy = atoi(tag.substr(p2 + 1).c_str()); }
                    if (mo >= 1 && mo <= 12 && y >= 1 && y <= 9999 && (!hasDay || (dy >= 1 && dy <= 31))) {
                        std::vector<std::wstring> dr;
                        if (hasDay) {
                            wchar_t buf[64];
                            _snwprintf(buf, 63, L"%d年%d月%d日", y, mo, dy);
                            dr.push_back(buf);
                            std::wstring yCn = NumberToChinese(tag.substr(0, 4), true, true);
                            std::wstring moCn = NumberToChinese(std::to_string(mo), false);
                            std::wstring dyCn = NumberToChinese(std::to_string(dy), false);
                            dr.push_back(yCn + L"年" + moCn + L"月" + dyCn + L"日");
                        } else {
                            wchar_t buf[64];
                            _snwprintf(buf, 63, L"%d年%d月", y, mo);
                            dr.push_back(buf);
                            std::wstring yCn = NumberToChinese(tag.substr(0, 4), true, true);
                            std::wstring moCn = NumberToChinese(std::to_string(mo), false);
                            dr.push_back(yCn + L"年" + moCn + L"月");
                        }
                        return dr;
                    }
                }
            }
        }
        // 数字 / 金额：v123 / v123.45
        {
            bool digitsOk = !tag.empty();
            size_t dot = std::string::npos;
            for (size_t i = 0; i < tag.size(); i++) {
                char c = tag[i];
                if (c == '.') { if (dot != std::string::npos) { digitsOk = false; break; } dot = i; }
                else if (c < '0' || c > '9') { digitsOk = false; break; }
            }
            if (digitsOk && (!tag.empty() && tag[0] >= '0' && tag[0] <= '9') &&
                tag.size() <= 10 &&
                // v51：小数点后至少 1 位才算金额（原来 v12. 会被当成整数 12）
                (dot == std::string::npos || (dot > 0 && tag.size() - dot - 1 >= 1 && tag.size() - dot - 1 <= 2))) {
                std::string ip = (dot == std::string::npos) ? tag : tag.substr(0, dot);
                std::string fp = (dot == std::string::npos) ? "" : tag.substr(dot + 1);
                if (ip.size() >= 1 && ip.size() <= 9) {
                    std::wstring cn = NumberToChinese(ip, false);
                    std::wstring up = NumberToChinese(ip, true);
                    std::vector<std::wstring> r{ cn, up };
                    if (!fp.empty()) {
                        r.push_back(cn + L"点" + FracDigits(fp, false));
                        r.push_back(up + L"点" + FracDigits(fp, true));
                        r.push_back(MoneyLower(ip, fp));
                        r.push_back(MoneyUpper(ip, fp));
                    } else {
                        // 微软 v+数字 顺序：小写/大写/逐位小写/逐位大写/小写元/大写元
                        std::wstring perDigLow, perDigUp;
                        for (char d : ip) {
                            if (d >= '0' && d <= '9') {
                                perDigLow += DigLower()[d - '0'];
                                perDigUp  += DigUpper()[d - '0'];
                            }
                        }
                        r.push_back(perDigLow);
                        r.push_back(perDigUp);
                        r.push_back(cn + L"元");
                        r.push_back(up + L"元");
                        r.push_back(up + L"元整");
                        r.push_back(L"人民币" + up + L"元整");
                    }
                    r.push_back(Utf8ToWide(tag));
                    return r;
                }
            }
        }
        // 时间 8:8 / 12:34
        {
            size_t colon = tag.find(':');
            if (colon != std::string::npos && colon > 0 && colon < tag.size() - 1 &&
                tag.find(':', colon + 1) == std::string::npos) {
                std::string hs = tag.substr(0, colon), ms = tag.substr(colon + 1);
                bool ok = hs.size() <= 2 && ms.size() <= 2;
                for (char c : hs) if (!isdigit((unsigned char)c)) ok = false;
                for (char c : ms) if (!isdigit((unsigned char)c)) ok = false;
                if (ok) {
                    int h = atoi(hs.c_str()), mi = atoi(ms.c_str());
                    if (h <= 23 && mi <= 59) {
                        std::wstring cn = NumberToChinese(hs, false) + L"点" +
                            (mi > 0 ? NumberToChinese(ms, false) + L"分" : L"整");
                        std::vector<std::wstring> r{ cn, Utf8ToWide(tag) };
                        wchar_t pad[16];
                        _snwprintf(pad, 15, L"%02d:%02d", h, mi);
                        if (r[1] != pad) r.push_back(pad);
                        return r;
                    }
                }
            }
        }
        // 公式
        {
            // v51：允许负号开头（如 -3*-2）
            if (tag.size() >= 3 && (isdigit((unsigned char)tag[0]) || tag[0] == '(' || tag[0] == '-') &&
                (isdigit((unsigned char)tag.back()) || tag.back() == ')')) {
                bool hasOp = false, allOk = true;
                for (char c : tag) {
                    if (c == '+' || c == '-' || c == '*' || c == '/') hasOp = true;
                    else if (!isdigit((unsigned char)c) && c != '.' && c != '(' && c != ')' && c != ' ') allOk = false;
                }
                if (hasOp && allOk) {
                    double v = 0;
                    if (TryCalc(tag, v) && isfinite(v)) {
                        std::wstring rs = FormatNum(v);
                        if (!rs.empty()) return { rs, Utf8ToWide(tag) + L"=" + rs };
                    }
                }
            }
        }
    } catch (...) {}
    return {};
}

// ============ U 模式（五笔画）============
void UvMode::EnsureStrokeMap() {
    UvLock lk(&_cs);
    if (!_strokeMap.empty()) return;
    std::ifstream f(_strokePath.c_str(), std::ios::binary);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) continue;
        std::string ch = line.substr(0, tab);
        std::string code = line.substr(tab + 1);
        // trim code
        size_t b = code.find_first_not_of(" \t");
        size_t e = code.find_last_not_of(" \t");
        if (b == std::string::npos || e < b) continue;
        code = code.substr(b, e - b + 1);
        for (auto& c : code) if (c >= 'A' && c <= 'Z') c += 32;
        if (ch.empty() || code.empty()) continue;
        if (ch[0] == '#' || ch.compare(0, 3, "---") == 0) continue;
        _strokeMap[code].push_back(Utf8ToWide(ch));
    }
}

void UvMode::EnsureStrokeFreq() {
    UvLock lk(&_cs);
    if (_freqLoaded) return;
    _freqLoaded = true;
    size_t slash = _strokePath.find_last_of(L"\\/");
    std::wstring path = (slash == std::wstring::npos ? std::wstring() : _strokePath.substr(0, slash + 1)) + L"char_freq.txt";
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) { tyLog("字频表未找到"); return; }
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) continue;
        std::wstring ch = Utf8ToWide(line.substr(0, tab));
        if (ch.size() != 1) continue;
        int w = atoi(line.c_str() + tab + 1);
        if (w > 0) _charFreq[ch[0]] = w;
    }
    tyLog("字频表加载 %u 字", (unsigned)_charFreq.size());
}

int UvMode::CharWeight(const std::wstring& ch) const {
    if (ch.size() != 1) return 0;
    auto it = _charFreq.find(ch[0]);
    return it == _charFreq.end() ? 0 : it->second;
}

// 手写连笔容错：q 是否可由 d 合并相邻笔画得到。
// 规则贴合笔画识别器：单笔段类型不变；多笔段全部同向则仍为该类型；
// 方向混杂的连笔轨迹必然出现转折 -> 被识别成折 z。
// 返回值：无折来源的"伪折"段数量（多笔合并成 z 但段内本无 z 笔），-1 表示不匹配。
// 伪折越少越可信（如"弓"一笔画完：zhz 合并成 z，段内本来就有折笔，不算伪折）。
static int IsCompressed(const std::string& q, const std::string& d) {
    size_t n = q.size(), m = d.size();
    if (m <= n) return -1;               // 至少要合并掉一笔
    const int INF = 999;
    std::vector<std::vector<int>> dp(n + 1, std::vector<int>(m + 1, INF));
    dp[0][0] = 0;
    for (size_t j = 1; j <= n; ++j) {
        for (size_t i = j; i <= m; ++i) {
            for (size_t len = 1; len <= i - (j - 1); ++len) {
                size_t start = i - len;
                if (dp[j - 1][start] >= INF) continue;
                char eff;
                bool hasZ = false;
                if (len == 1) {
                    eff = d[start];
                } else {
                    bool same = true;
                    for (size_t k = start; k < i; ++k) if (d[k] != d[start]) { same = false; break; }
                    for (size_t k = start; k < i; ++k) if (d[k] == 'z') hasZ = true;
                    eff = same ? d[start] : 'z';
                }
                if (eff != q[j - 1]) continue;
                int pseudo = (len > 1 && eff == 'z' && !hasZ) ? 1 : 0;
                int v = dp[j - 1][start] + pseudo;
                if (v < dp[j][i]) dp[j][i] = v;
            }
        }
    }
    return dp[n][m] >= INF ? -1 : dp[n][m];
}

std::vector<std::wstring> UvMode::GetStrokeCandidates(const std::string& codeRaw, bool fuzzy) {
    UvLock lk(&_cs);
    if (codeRaw.empty()) return {};
    EnsureStrokeMap();
    std::string code = codeRaw;
    for (auto& c : code) if (c >= 'A' && c <= 'Z') c += 32;
    auto it = _strokeMap.find(code);
    if (!fuzzy) {
        if (it != _strokeMap.end() && !it->second.empty()) {
            std::vector<std::wstring> r = it->second;
            if (r.size() > 60) r.resize(60);
            return r;
        }
    } else {
        // 手写识别：精确命中 + 连笔合并容错，按字频加权排序。
        // 手写常把多笔连成一笔（如"弓"一笔画完变成 z），此时查询码是字典码
        // 合并相邻笔后的压缩形式（zhzphzn -> zphzn）。只认这一种方向，
        // 且合并后类型必须符合笔画识别结果（同向保持、混杂变 z），避免宽松误配。
        EnsureStrokeFreq();
        struct Hit { std::wstring ch; double score; };
        std::vector<Hit> hits;
        size_t n = code.size();
        const int kMaxMerged = 4;   // 最多允许把 4 笔合并成 1 笔
        for (auto& kv : _strokeMap) {
            const std::string& d = kv.first;
            double factor = 0.0;
            if (d == code) {
                factor = 2.0;                              // 精确命中加权
            } else if ((int)d.size() - (int)n >= 1 && (int)d.size() - (int)n <= kMaxMerged) {
                int pseudo = IsCompressed(code, d);
                if (pseudo >= 0) {
                    int merges = (int)(d.size() - n);
                    factor = 1.0 / (1.0 + merges);             // 合并越多越不可信
                    for (int p = 0; p < pseudo; ++p) factor *= 0.2;  // 伪折（无折来源的连笔）重罚
                }
            }
            if (factor <= 0.0) continue;
            for (auto& ch : kv.second) {
                int w = CharWeight(ch);
                double sc = (w > 0 ? (double)w : 0.5) * factor;
                hits.push_back({ch, sc});
            }
        }
        std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
            if (a.score != b.score) return a.score > b.score;
            return a.ch.size() < b.ch.size();
        });
        std::vector<std::wstring> out;
        for (auto& h : hits) {
            if (std::find(out.begin(), out.end(), h.ch) != out.end()) continue;
            out.push_back(h.ch);
            if (out.size() >= 60) break;
        }
        return out;
    }
    // 前缀补全（仅精确查询无结果时）
    std::vector<std::wstring> pref;
    for (auto& kv : _strokeMap) {
        if (kv.first.rfind(code, 0) == 0) {
            for (auto& c : kv.second) {
                pref.push_back(c);
                if (pref.size() >= 60) break;
            }
        }
        if (pref.size() >= 60) break;
    }
    return pref;
}

// ============ 部件拼音组字（component_index.bin）============
// 二进制格式（小端，与 tools/build_component_index.py 对称）：
//   "TYCOMP01" + u32 pinyinCount
//   [ u16 byteLen + utf8 pinyin + u16 partCount + (u16 utf16Units + utf16le部件)* ]
//   u32 charCount
//   [ 字名(u16 units+utf16le) + u16 wayCount + 每拆法: u16 partCount + (u16 units+utf16le部件)* ]
void UvMode::EnsureComponentIndex() {
    UvLock lk(&_cs);
    if (_componentLoaded) return;
    _componentLoaded = true;  // 即使失败也标记，避免反复读盘
    HANDLE h = CreateFileW(_componentPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { tyLog("部件索引未找到"); return; }
    DWORD size = GetFileSize(h, nullptr);
    if (size < 16 || size > 64 * 1024 * 1024) { CloseHandle(h); return; }
    std::string data((size_t)size, '\0');
    DWORD rd = 0;
    ReadFile(h, &data[0], size, &rd, nullptr);
    CloseHandle(h);
    if (data.compare(0, 8, "TYCOMP01") != 0) { tyLog("部件索引magic不符"); return; }

    size_t p = 8;
    auto rd32 = [&]() -> unsigned int {
        if (p + 4 > data.size()) { p = data.size(); return 0; }   // 防损坏文件越界
        unsigned int v = (unsigned char)data[p] | ((unsigned char)data[p+1]<<8) |
                         ((unsigned char)data[p+2]<<16) | ((unsigned char)data[p+3]<<24);
        p += 4; return v;
    };
    auto rd16 = [&]() -> unsigned short {
        if (p + 2 > data.size()) { p = data.size(); return 0; }   // 防损坏文件越界
        unsigned short v = (unsigned char)data[p] | ((unsigned char)data[p+1]<<8);
        p += 2; return v;
    };
    auto rdWstr = [&]() -> std::wstring {
        unsigned short units = rd16();
        if (units == 0 || p + (size_t)units*2 > data.size()) return L"";
        std::wstring w((const wchar_t*)(data.data()+p), units);
        p += (size_t)units*2;
        return w;
    };

    unsigned int pyCount = rd32();
    for (unsigned int i = 0; i < pyCount && p < data.size(); ++i) {
        unsigned short byteLen = rd16();
        if (p + byteLen > data.size()) break;
        std::string py(data.data()+p, byteLen); p += byteLen;
        unsigned short partCount = rd16();
        auto& parts = _pinyin2parts[py];
        for (unsigned short j = 0; j < partCount && p < data.size(); ++j) {
            std::wstring w = rdWstr();
            if (!w.empty()) parts.push_back(w);
        }
    }
    unsigned int charCount = rd32();
    for (unsigned int i = 0; i < charCount && p < data.size(); ++i) {
        std::wstring ch = rdWstr();
        unsigned short wayCount = rd16();
        for (unsigned short j = 0; j < wayCount && p < data.size(); ++j) {
            unsigned short partCount = rd16();
            std::wstring key;
            for (unsigned short q = 0; q < partCount && p < data.size(); ++q) {
                std::wstring w = rdWstr();
                if (!w.empty()) key += w;  // 部件序列拼成 key
            }
            if (!key.empty()) _way2chars[key].push_back(ch);
        }
    }
    // 建排序索引（部件顺序容错）：把拆法 key 的部件字符排序后索引，
    // 这样"艹日立"和"艹立日"属于同一组，可互相命中（老板输入顺序与拆字库不同也能出字）。
    for (auto& kv : _way2chars) {
        std::wstring sk = kv.first;
        std::sort(sk.begin(), sk.end());
        auto& dst = _waySorted[sk];
        for (auto& c : kv.second) {
            if (std::find(dst.begin(), dst.end(), c) == dst.end()) dst.push_back(c);
        }
    }
    tyLog("部件索引加载 拼音=%u 字=%u 拆法key=%u 排序key=%u", pyCount, charCount,
          (unsigned)_way2chars.size(), (unsigned)_waySorted.size());
}

std::vector<std::wstring> UvMode::GetComponentCandidates(const std::string& tag) {
    UvLock lk(&_cs);
    std::vector<std::wstring> result;
    // 必须含分隔符 ' 才算部件组字输入
    if (tag.find('\'') == std::string::npos) return result;
    EnsureComponentIndex();
    if (_pinyin2parts.empty()) return result;

    // 按 ' 切分拼音段
    std::vector<std::string> segs;
    size_t start = 0;
    for (size_t i = 0; i <= tag.size(); ++i) {
        if (i == tag.size() || tag[i] == '\'') {
            if (i > start) segs.push_back(tag.substr(start, i - start));
            start = i + 1;
        }
    }
    if (segs.size() < 2) return result;
    std::vector<const std::vector<std::wstring>*> choices;
    for (auto& s : segs) {
        auto it = _pinyin2parts.find(s);
        if (it == _pinyin2parts.end() || it->second.empty()) return result;
        choices.push_back(&it->second);
    }

    // 递归枚举部件组合，拼 key 反查字
    std::vector<std::wstring> out;
    std::wstring cur;
    std::function<void(size_t)> dfs = [&](size_t idx) {
        if (out.size() >= 60) return;
        if (idx == choices.size()) {
            auto it = _way2chars.find(cur);
            if (it != _way2chars.end()) {
                for (auto& ch : it->second) {
                    out.push_back(ch);
                    if (out.size() >= 60) break;
                }
            }
            return;
        }
        const auto& parts = *choices[idx];
        // 用全部候选部件（不能简单截断前 N 个：如 cao 的"艹"排在第14位）。
        // 用"当前前缀是否为某个拆法 key 的前缀"剪枝，避免无效组合爆炸。
        for (size_t i = 0; i < parts.size(); ++i) {
            const std::wstring& pw = parts[i];
            cur += pw;
            if (idx + 1 < choices.size()) {
                // 未到最后一段：检查 cur 是否是某些拆法 key 的前缀
                bool anyPrefix = false;
                for (auto it = _way2chars.lower_bound(cur);
                     it != _way2chars.end() && it->first.compare(0, cur.size(), cur) == 0; ++it) {
                    anyPrefix = true; break;
                }
                if (anyPrefix) dfs(idx + 1);
            } else {
                dfs(idx + 1);  // 最后一段直接查完整 key
            }
            cur.resize(cur.size() - pw.size());
            if (out.size() >= 60) break;
        }
    };
    dfs(0);

    // 去重保序
    std::vector<std::wstring> uniq;
    std::set<std::wstring> seen;
    for (auto& w : out) {
        if (seen.insert(w).second) uniq.push_back(w);
    }
    return uniq;
}

// 自动部件组字：不含引号时，自动把 tag 切分为 2~4 段部件拼音，
// 每段查部件候选，组合后按"排序 key"匹配拆法（顺序容错）。
// 例：caorili -> [cao|ri|li] 艹日立 -> 排序命中 艹立日 -> 萻
std::vector<std::wstring> UvMode::GetComponentCandidatesAuto(const std::string& tag) {
    UvLock lk(&_cs);
    if (tag.empty()) return {};
    // 含引号走精确路径
    if (tag.find('\'') != std::string::npos) return GetComponentCandidates(tag);
    EnsureComponentIndex();
    if (_pinyin2parts.empty() || _waySorted.empty()) return {};

    // 1) 切分：所有"每段都是合法部件拼音"的切分方案（段数 2~4，每段长 1~6）
    struct Plan { std::vector<std::string> segs; size_t combos; };
    std::vector<Plan> plans;
    std::vector<std::string> cur;
    std::function<void(size_t)> split = [&](size_t pos) {
        if (pos == tag.size()) {
            if (cur.size() >= 2 && cur.size() <= 4) {
                size_t combos = 1;
                for (auto& s : cur) {
                    combos *= _pinyin2parts[s].size();
                    if (combos > 60000) break;   // 预算剪枝
                }
                plans.push_back({cur, combos});
            }
            return;
        }
        if (cur.size() >= 4) return;
        for (size_t len = 1; len <= 6 && pos + len <= tag.size(); ++len) {
            std::string seg = tag.substr(pos, len);
            if (_pinyin2parts.find(seg) != _pinyin2parts.end()) {
                cur.push_back(seg);
                split(pos + len);
                cur.pop_back();
            }
        }
    };
    split(0);
    if (plans.empty()) return {};
    // 组合数少的方案优先（cao|ri|li 先于 ca|o|ri|li）
    std::sort(plans.begin(), plans.end(), [](const Plan& a, const Plan& b) {
        return a.combos < b.combos;
    });

    // 2) 枚举组合，拼字符排序后查 _waySorted
    size_t budget = 40000;
    std::vector<std::wstring> out;
    std::set<std::wstring> seen;
    for (auto& plan : plans) {
        if (budget == 0 || out.size() >= 60) break;
        if (plan.combos > budget) continue;     // 太大跳过
        std::vector<const std::vector<std::wstring>*> choices;
        for (auto& s : plan.segs) choices.push_back(&_pinyin2parts[s]);
        std::wstring keyBuf;
        std::function<void(size_t)> dfs = [&](size_t idx) {
            if (out.size() >= 60 || budget == 0) return;
            if (idx == choices.size()) {
                --budget;
                std::wstring sk = keyBuf;
                std::sort(sk.begin(), sk.end());
                auto it = _waySorted.find(sk);
                if (it != _waySorted.end()) {
                    for (auto& ch : it->second) {
                        if (seen.insert(ch).second) out.push_back(ch);
                        if (out.size() >= 60) break;
                    }
                }
                return;
            }
            for (auto& p : *choices[idx]) {
                keyBuf += p;
                dfs(idx + 1);
                keyBuf.resize(keyBuf.size() - p.size());
                if (out.size() >= 60 || budget == 0) return;
            }
        };
        dfs(0);
    }
    return out;
}
