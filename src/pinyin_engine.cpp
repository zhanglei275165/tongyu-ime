#include "pinyin_engine.h"
#include <fstream>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <utility>

PinyinEngine::PinyinEngine() { initArrays(); }

void PinyinEngine::initArrays() {
    wordText_.resize(1024);
    wordWeight_.resize(1024);
    wordLogScore_.resize(1024);
    termNext_.resize(1024);
    wordCount_ = 0;
    firstChild_.assign(4096, -1);
    nextSibling_.assign(4096, -1);
    nodeChar_.assign(4096, 0);
    firstTerm_.assign(4096, -1);
    top_.assign(4096 * TopK, 0);
    topCount_.assign(4096, 0);
    nodeCount_ = 1;
    firstChild_[0] = -1;
    firstTerm_[0] = -1;
    topCount_[0] = 0;
    syllables_.clear();
    maxSyllableLen_ = 6;
    logTotal_ = 1.0;
    ready_ = false;
}

// ===== 二进制缓存：把解析好的前缀树直接落盘，避免每次切换输入法重解析 16MB YAML =====
// 格式：magic"TYBNDMP2"(8) + wordCount(4) + nodeCount(4) + maxSyllableLen(4) + logTotal(8)
//   + wordText[wc]: [len(4)][wchar_t*len]  + wordWeight[wc](4) + wordLogScore[wc](8) + termNext[wc](4)
//   + firstChild[nc](4) + nextSibling[nc](4) + nodeChar[nc](1) + firstTerm[nc](4)
//   + top[nc*TopK](4) + topCount[nc](1) + syllables[sc]: [len(4)][char*len]
// v51：magic 升到 2，旧缓存自动失效重建；读取时校验全部边界与无环；写入先写 .tmp 再原子替换
static const char kBinMagic[8] = {'T','Y','B','N','D','M','P','2'};

bool PinyinEngine::SaveBinary(const wchar_t* path) const {
    // v51：先写临时文件，成功后再原子替换，避免写到一半进程退出/磁盘满留下损坏缓存
    std::wstring tmp = std::wstring(path) + L".tmp";
    {
        std::ofstream out(tmp.c_str(), std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(kBinMagic, 8);
        int wc = wordCount_, nc = nodeCount_, ms = maxSyllableLen_;
        out.write((const char*)&wc, 4);
        out.write((const char*)&nc, 4);
        out.write((const char*)&ms, 4);
        out.write((const char*)&logTotal_, 8);
        for (int i = 0; i < wc; i++) {
            int len = (int)wordText_[i].size();
            out.write((const char*)&len, 4);
            out.write((const char*)wordText_[i].data(), len * sizeof(wchar_t));
        }
        out.write((const char*)wordWeight_.data(), wc * 4);
        out.write((const char*)wordLogScore_.data(), wc * 8);
        out.write((const char*)termNext_.data(), wc * 4);
        out.write((const char*)firstChild_.data(), nc * 4);
        out.write((const char*)nextSibling_.data(), nc * 4);
        out.write((const char*)nodeChar_.data(), nc * 1);
        out.write((const char*)firstTerm_.data(), nc * 4);
        out.write((const char*)top_.data(), nc * TopK * 4);
        out.write((const char*)topCount_.data(), nc * 1);
        int sc = (int)syllables_.size();
        out.write((const char*)&sc, 4);
        for (const auto& s : syllables_) {
            int len = (int)s.size();
            out.write((const char*)&len, 4);
            out.write(s.data(), len);
        }
        out.flush();
        if (!out.good()) { out.close(); DeleteFileW(tmp.c_str()); return false; }
    }
    if (!MoveFileExW(tmp.c_str(), path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool PinyinEngine::LoadBinary(const wchar_t* path) {
    // v51：任何失败都回到干净初始状态（原来中途 return false 不回滚，回退 YAML 时会在脏数据上 AddWord）
    auto fail = [this]() -> bool { initArrays(); loadInfo_.clear(); return false; };
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    char magic[8] = {};
    in.read(magic, 8);
    if (!in || memcmp(magic, kBinMagic, 8) != 0) return false;
    int wc = 0, nc = 0, ms = 0;
    double lt = 0;
    in.read((char*)&wc, 4);
    in.read((char*)&nc, 4);
    in.read((char*)&ms, 4);
    in.read((char*)&lt, 8);
    if (!in) return fail();
    if (wc <= 0 || wc > 10000000 || nc <= 0 || nc > 10000000 || ms < 1 || ms > 64) return fail();

    wordCount_ = wc; nodeCount_ = nc; maxSyllableLen_ = ms; logTotal_ = lt;
    wordText_.assign(wc, std::wstring());
    for (int i = 0; i < wc; i++) {
        int len = 0;
        in.read((char*)&len, 4);
        if (!in) return fail();
        if (len < 0 || len > 512) return fail();
        wordText_[i].resize(len);
        if (len) in.read((char*)wordText_[i].data(), len * sizeof(wchar_t));
        if (!in) return fail();
    }
    wordWeight_.assign(wc, 0);
    wordLogScore_.assign(wc, 0.0);
    termNext_.assign(wc, -1);
    in.read((char*)wordWeight_.data(), (std::streamsize)wc * 4);
    in.read((char*)wordLogScore_.data(), (std::streamsize)wc * 8);
    in.read((char*)termNext_.data(), (std::streamsize)wc * 4);
    if (!in) return fail();
    firstChild_.assign(nc, -1);
    nextSibling_.assign(nc, -1);
    nodeChar_.assign(nc, 0);
    firstTerm_.assign(nc, -1);
    top_.assign((size_t)nc * TopK, 0);
    topCount_.assign(nc, 0);
    in.read((char*)firstChild_.data(), (std::streamsize)nc * 4);
    in.read((char*)nextSibling_.data(), (std::streamsize)nc * 4);
    in.read((char*)nodeChar_.data(), (std::streamsize)nc);
    in.read((char*)firstTerm_.data(), (std::streamsize)nc * 4);
    in.read((char*)top_.data(), (std::streamsize)((size_t)nc * TopK * 4));
    in.read((char*)topCount_.data(), (std::streamsize)nc);
    if (!in) return fail();
    // v51：校验索引合法性——损坏/截断的缓存如果 nextSibling_[0]==0、firstChild_[0]==0，
    // FindChild 会陷入死循环把宿主卡死；索引越界则直接内存越界
    if (firstChild_[0] == 0 || nextSibling_[0] == 0) return fail();
    for (int i = 0; i < nc; i++) {
        int fc = firstChild_[i], ns = nextSibling_[i], ft = firstTerm_[i];
        if (fc < -1 || fc >= nc || fc == i) return fail();
        if (ns < -1 || ns >= nc || ns == i) return fail();
        if (ft < -1 || ft >= wc) return fail();
        int tc = (int)topCount_[i];
        if (tc < 0 || tc > TopK) return fail();
        int base = i * TopK;
        for (int k = 0; k < tc; k++) {
            int id = top_[base + k];
            if (id < 0 || id >= wc) return fail();
        }
    }
    // 防环：沿每个节点的子链表走，合法树里每条边只会被访问一次，步数不可能超过节点数
    for (int i = 0; i < nc; i++) {
        int steps = 0;
        for (int c = firstChild_[i]; c >= 0; c = nextSibling_[c]) {
            if (++steps > nc) return fail();
        }
    }
    syllables_.clear();
    int sc = 0;
    in.read((char*)&sc, 4);
    if (!in || sc < 0 || sc > 100000) return fail();
    for (int i = 0; i < sc; i++) {
        int len = 0;
        in.read((char*)&len, 4);
        if (!in || len < 0 || len > 64) return fail();
        std::string s(len, '\0');
        if (len) in.read(&s[0], len);
        if (!in) return fail();
        syllables_.insert(std::move(s));
    }
    in.close();
    if (!in.good() && !in.eof()) return fail();
    ready_ = true;
    char buf[256];
    snprintf(buf, sizeof(buf), "词条=%d 节点=%d 音节=%zu (bin)", wordCount_, nodeCount_, syllables_.size());
    loadInfo_ = buf;
    return true;
}

// UTF-8 单行 -> 宽串
static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::string TrimCR(const std::string& s) {
    size_t e = s.size();
    while (e > 0 && (s[e-1] == '\r' || s[e-1] == '\n')) e--;
    return s.substr(0, e);
}

bool PinyinEngine::Load(const wchar_t* dataDir) {
    initArrays();
    // 优先加载二进制缓存（毫秒级），避免每次切换输入法重解析 YAML（1.3-2.3 秒）
    wchar_t binPath[MAX_PATH];
    swprintf(binPath, MAX_PATH, L"%ls\\pinyin_cache.bin", dataDir);
    if (LoadBinary(binPath)) return true;

    wchar_t f1[MAX_PATH], f2[MAX_PATH], f3[MAX_PATH];
    swprintf(f1, MAX_PATH, L"%ls\\ice_8105.dict.yaml", dataDir);
    swprintf(f2, MAX_PATH, L"%ls\\ice_base.dict.yaml", dataDir);
    swprintf(f3, MAX_PATH, L"%ls\\pinyin_simp.dict.yaml", dataDir);

    int loaded = 0;
    loaded += LoadDictFile(f1);
    loaded += LoadDictFile(f2);
    if (loaded == 0) loaded += LoadDictFile(f3);

    if (wordCount_ == 0) {
        loadInfo_ = "词库为空或缺失";
        ready_ = false;
        return false;
    }

    long long total = 0;
    for (int i = 0; i < wordCount_; i++) {
        total += wordWeight_[i];
        wordLogScore_[i] = std::log((double)wordWeight_[i]);
    }
    logTotal_ = std::log((double)(total > 1 ? total : 1));
    BuildTopLists();
    ready_ = true;
    char buf[256];
    snprintf(buf, sizeof(buf), "词条=%d 节点=%d 音节=%zu",
             wordCount_, nodeCount_, syllables_.size());
    loadInfo_ = buf;
    // 首次解析 YAML 后生成缓存，供后续进程/切换毫秒级加载
    SaveBinary(binPath);
    return true;
}

int PinyinEngine::LoadDictFile(const wchar_t* path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return 0;
    int added = 0;
    bool body = false;
    std::string raw;
    while (std::getline(in, raw)) {
        std::string line = TrimCR(raw);
        if (!body) {
            // 去掉首尾空白后判断 "..."
            size_t a = line.find_first_not_of(" \t\r\n");
            if (a != std::string::npos && line.substr(a) == "...") body = true;
            continue;
        }
        if (line.empty() || line[0] == '#') continue;
        // 按 TAB 切分
        size_t p1 = line.find('\t');
        if (p1 == std::string::npos) continue;
        size_t p2 = line.find('\t', p1 + 1);
        if (p2 == std::string::npos) continue;
        std::string text = line.substr(0, p1);
        std::string py = line.substr(p1 + 1, p2 - p1 - 1);
        std::string wstr = line.substr(p2 + 1);

        // 去空格、转小写
        std::string py2;
        for (char c : py) {
            if (c == ' ') continue;
            if (c >= 'A' && c <= 'Z') c = c - 'A' + 'a';
            if (c < 'a' || c > 'z') { py2.clear(); break; }
            py2.push_back(c);
        }
        if (py2.empty()) continue;
        int w = atoi(wstr.c_str());
        if (w < 1) w = 1;
        AddWord(Utf8ToWide(text), py2, w);
        added++;
    }
    return added;
}

void PinyinEngine::EnsureWordCapacity() {
    if (wordCount_ < (int)wordText_.size()) return;
    size_t cap = wordText_.size() * 2;
    wordText_.resize(cap);
    wordWeight_.resize(cap);
    wordLogScore_.resize(cap);
    termNext_.resize(cap);
}

void PinyinEngine::AddWord(const std::wstring& text, const std::string& py, int weight) {
    EnsureWordCapacity();
    int wid = wordCount_++;
    wordText_[wid] = text;
    wordWeight_[wid] = weight;

    int node = 0;
    for (char ch : py) {
        int child = FindChild(node, ch);
        if (child < 0) child = AddChild(node, ch);
        node = child;
    }
    termNext_[wid] = firstTerm_[node];
    firstTerm_[node] = wid;

    if (text.size() == 1) {
        if ((int)py.size() > maxSyllableLen_) maxSyllableLen_ = (int)py.size();
        syllables_.insert(py);
    }
}

void PinyinEngine::EnsureNodeCapacity(int need) {
    if (need <= (int)firstChild_.size()) return;
    int cap = (int)firstChild_.size();
    while (cap < need) cap *= 2;
    firstChild_.resize(cap, -1);
    nextSibling_.resize(cap, -1);
    nodeChar_.resize(cap, 0);
    firstTerm_.resize(cap, -1);
    topCount_.resize(cap, 0);
    top_.resize((size_t)cap * TopK, 0);
}

int PinyinEngine::FindChild(int node, char c) const {
    for (int ch = firstChild_[node]; ch >= 0; ch = nextSibling_[ch])
        if (nodeChar_[ch] == c) return ch;
    return -1;
}

int PinyinEngine::AddChild(int node, char c) {
    EnsureNodeCapacity(nodeCount_ + 1);
    int id = nodeCount_++;
    nodeChar_[id] = c;
    firstChild_[id] = -1;
    firstTerm_[id] = -1;
    topCount_[id] = 0;
    nextSibling_[id] = firstChild_[node];
    firstChild_[node] = id;
    return id;
}

void PinyinEngine::BuildTopLists() {
    for (int n = nodeCount_ - 1; n >= 0; n--) {
        int cnt = 0;
        for (int w = firstTerm_[n]; w >= 0; w = termNext_[w]) InsertTop(n, cnt, w);
        for (int c = firstChild_[n]; c >= 0; c = nextSibling_[c]) {
            int cc = topCount_[c];
            int cbase = c * TopK;
            for (int k = 0; k < cc; k++) InsertTop(n, cnt, top_[cbase + k]);
        }
        topCount_[n] = (unsigned char)cnt;
    }
}

void PinyinEngine::InsertTop(int node, int& cnt, int wid) {
    int base = node * TopK;
    int w = wordWeight_[wid];
    for (int k = 0; k < cnt; k++) if (top_[base + k] == wid) return;
    if (cnt == TopK && w <= wordWeight_[top_[base + TopK - 1]]) return;
    int pos = cnt < TopK ? cnt : TopK - 1;
    while (pos > 0 && wordWeight_[top_[base + pos - 1]] < w) {
        top_[base + pos] = top_[base + pos - 1];
        pos--;
    }
    top_[base + pos] = wid;
    if (cnt < TopK) cnt++;
}

bool PinyinEngine::CanSegment(const std::string& s) const {
    int n = (int)s.size();
    std::vector<char> dp(n + 1, 0);
    dp[0] = 1;
    for (int i = 0; i < n; i++) {
        if (!dp[i]) continue;
        int maxLen = maxSyllableLen_ < n - i ? maxSyllableLen_ : n - i;
        for (int len = 1; len <= maxLen; len++) {
            std::string sub = s.substr(i, len);
            if (syllables_.count(sub)) dp[i + len] = 1;
        }
    }
    return dp[n] != 0;
}

void PinyinEngine::CollectTermEdges(int node, int end, std::vector<Edge>& edges) const {
    int w = firstTerm_[node];
    if (w < 0) return;
    std::vector<int> ids(TermEdgeLimit, -1);
    int cnt = 0;
    for (; w >= 0; w = termNext_[w]) {
        int wt = wordWeight_[w];
        if (cnt >= TermEdgeLimit && wt <= wordWeight_[ids[cnt - 1]]) continue;
        int pos = cnt < TermEdgeLimit ? cnt : TermEdgeLimit - 1;
        while (pos > 0 && wordWeight_[ids[pos - 1]] < wt) {
            ids[pos] = ids[pos - 1];
            pos--;
        }
        ids[pos] = w;
        if (cnt < TermEdgeLimit) cnt++;
    }
    for (int k = 0; k < cnt; k++) edges.push_back({end, ids[k], false});
}

void PinyinEngine::CollectPrefixEdges(int node, int end, std::vector<Edge>& edges) const {
    int cnt = topCount_[node];
    int base = node * TopK;
    for (int k = 0; k < cnt; k++) edges.push_back({end, top_[base + k], true});
}

void PinyinEngine::TrimBeam(std::vector<PinState>& list) {
    std::sort(list.begin(), list.end(), [](const PinState& a, const PinState& b) {
        return a.score > b.score;
    });
    std::vector<PinState> keep;
    keep.reserve(BeamK);
    std::unordered_set<std::wstring> seen;
    for (size_t i = 0; i < list.size() && keep.size() < BeamK; i++) {
        if (seen.insert(list[i].text).second) keep.push_back(list[i]);
    }
    list.swap(keep);
}

std::vector<std::wstring> PinyinEngine::GetCandidates(const char* input, int maxOut) {
    std::vector<std::wstring> result;
    if (!ready_ || !input || !*input) return result;
    std::string in(input);
    int n = (int)in.size();
    for (int i = 0; i < n; i++) {
        char c = in[i];
        if (c < 'a' || c > 'z') return result;
    }
    bool complete = CanSegment(in);

    std::vector<std::vector<PinState>> beams(n + 1);
    beams[0].push_back({L"", 0.0});

    for (int i = 0; i < n; i++) {
        if (beams[i].empty()) continue;
        std::vector<Edge> edges;
        int node = 0;
        for (int j = i; j < n; j++) {
            int child = FindChild(node, in[j]);
            if (child < 0) break;
            node = child;
            CollectTermEdges(node, j + 1, edges);
            if (!complete) CollectPrefixEdges(node, j + 1, edges);
        }
        if (edges.empty()) continue;

        for (const Edge& e : edges) {
            const std::wstring& wtext = wordText_[e.word];
            double add = wordLogScore_[e.word] - logTotal_;
            if (e.partial) add -= 0.05;
            std::vector<PinState>& dst = beams[e.end];
            for (const PinState& st : beams[i]) {
                std::wstring nt = st.text.empty() ? wtext : st.text + wtext;
                double ns = st.score + add;
                bool merged = false;
                for (PinState& d : dst) {
                    if (d.text == nt) {
                        if (d.score < ns) d.score = ns;
                        merged = true;
                        break;
                    }
                }
                if (!merged) dst.push_back({nt, ns});
            }
        }
        for (int p = i + 1; p <= n; p++)
            if ((int)beams[p].size() > BeamK) TrimBeam(beams[p]);
    }

    std::vector<PinState>& fin = beams[n];
    std::sort(fin.begin(), fin.end(), [](const PinState& a, const PinState& b) {
        return a.score > b.score;
    });
    std::unordered_set<std::wstring> seen;
    for (size_t i = 0; i < fin.size() && (int)result.size() < maxOut; i++) {
        if (seen.insert(fin[i].text).second) result.push_back(fin[i].text);
    }
    return result;
}

// v46：整串是否完整可切分（供习惯词库判断是否允许前缀预测）
bool PinyinEngine::IsCompletePinyin(const std::string& in) const {
    return ready_ && CanSegment(in);
}

std::vector<std::wstring> PinyinEngine::GetExactTerms(const char* py, int maxOut) const {
    std::vector<std::wstring> result;
    if (!ready_ || !py || !*py || maxOut <= 0) return result;
    int node = 0;
    for (const char* p = py; *p; ++p) {
        char c = *p;
        if (c < 'a' || c > 'z') return result;
        node = FindChild(node, c);
        if (node < 0) return result;
    }
    struct W { int w; };
    std::vector<int> ids;
    for (int wid = firstTerm_[node]; wid >= 0; wid = termNext_[wid]) {
        if (wordText_[wid].empty()) continue;
        ids.push_back(wid);
    }
    std::sort(ids.begin(), ids.end(), [this](int a, int b) {
        return wordWeight_[a] > wordWeight_[b];
    });
    std::unordered_set<std::wstring> seen;
    for (int wid : ids) {
        if (seen.insert(wordText_[wid]).second) {
            result.push_back(wordText_[wid]);
            if ((int)result.size() >= maxOut) break;
        }
    }
    return result;
}

// v37：取开头最长合法音节（不要求整串能完整切分，未拼完的尾串也能取首音节）
std::string PinyinEngine::FirstSyllable(const std::string& in) const {
    if (!ready_ || in.empty()) return "";
    int maxLen = (int)in.size();
    if (maxLen > maxSyllableLen_) maxLen = maxSyllableLen_;
    for (int len = maxLen; len >= 1; --len)
        if (syllables_.count(in.substr(0, len))) return in.substr(0, len);
    return "";
}

// v34：音节切分（方向键逐字选字用）
// v41：允许尾部 1~2 个未拼完字母（如 nizaiganshenm 的尾 m、nihaix 的尾 x），
//      并忽略手写的 ' 音节分隔符；否则长句没拼完时整条切分失败，逐字/分段选字完全失效。
std::vector<std::string> PinyinEngine::SplitSyllables(const std::string& in, const std::wstring& hint) {
    std::vector<std::string> out;
    if (!ready_ || in.empty()) return out;
    std::string s;
    for (char c : in) {
        if (c == '\'') continue;
        if (c < 'a' || c > 'z') return out;
        s.push_back(c);
    }
    int n = (int)s.size();
    if (n == 0) return out;

    // 每个音节的首选字缓存（用来和 hint 逐字比对，解决 fang'an / fan'gan 类歧义）
    std::unordered_map<std::string, std::wstring> topOf;
    auto topHas = [&](const std::string& syl, wchar_t ch) -> bool {
        auto it = topOf.find(syl);
        if (it == topOf.end()) {
            std::wstring w;
            auto cands = GetCandidates(syl.c_str(), 12);
            for (auto& cd : cands) if (!cd.empty()) w.push_back(cd[0]);
            it = topOf.emplace(syl, w).first;
        }
        return it->second.find(ch) != std::wstring::npos;
    };

    const int NEG = -1000000;
    std::vector<std::vector<int>> dp(n + 1, std::vector<int>(n + 1, NEG));
    std::vector<std::vector<int>> prevLen(n + 1, std::vector<int>(n + 1, 0));
    dp[0][0] = 0;
    for (int pos = 0; pos < n; ++pos) {
        for (int k = 0; k <= n; ++k) {
            if (dp[pos][k] <= NEG / 2) continue;
            for (int len = 1; len <= maxSyllableLen_ && pos + len <= n; ++len) {
                std::string sub = s.substr(pos, len);
                if (!syllables_.count(sub)) continue;
                int sc = dp[pos][k] + len * 2;      // 略偏好长音节
                if (!hint.empty()) {
                    if (k < (int)hint.size()) sc += topHas(sub, hint[k]) ? 12 : -6;
                    else sc -= 6;                   // 音节数超出首选字数
                }
                if (sc > dp[pos + len][k + 1]) {
                    dp[pos + len][k + 1] = sc;
                    prevLen[pos + len][k + 1] = len;
                }
            }
        }
    }
    // 选定终点与音节数：先尝试完整切分，不行则允许末尾留 <=2 个未拼完字母
    int wantK = hint.empty() ? -1 : (int)hint.size();
    auto pick = [&](int end) -> std::pair<int, int> {
        if (wantK >= 1 && wantK <= end && dp[end][wantK] > NEG / 2)
            return std::make_pair(wantK, dp[end][wantK]);
        int bk = -1, bs = NEG;
        for (int k = 1; k <= end; ++k)
            if (dp[end][k] > bs) { bs = dp[end][k]; bk = k; }
        return std::make_pair(bk, bs);
    };
    int bestEnd = n;
    std::pair<int, int> best = pick(n);
    if (best.first < 0) {
        for (int end = n - 1; end >= 1 && n - end <= 2; --end) {
            std::pair<int, int> r = pick(end);
            if (r.first > 0) { bestEnd = end; best = r; break; }
        }
    }
    int bestK = best.first;
    if (bestK < 0) return out;
    out.resize(bestK);
    int pos = bestEnd, k = bestK;
    while (pos > 0 && k > 0) {
        int len = prevLen[pos][k];
        if (len <= 0) return std::vector<std::string>();
        out[k - 1] = s.substr(pos - len, len);
        pos -= len; --k;
    }
    return out;
}
