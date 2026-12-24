#include "emoji_pinyin.h"
#include <algorithm>
#include <map>
#include <set>

// v48：拼音 → 表情 / 颜文字 / 符号 映射表
// 仅精确匹配整串拼音时触发，不干扰长句组字；顺序即候选顺序。
struct EmojiPinyinEntry {
    const char* pinyin;
    const wchar_t* items[8];   // nullptr 结尾
};

static const EmojiPinyinEntry kEmojiPinyinTable[] = {
    // ---- 老板截图中的三个例子 ----
    { "jiahao",     { L"+", L"＋", L"➕", nullptr } },
    { "jianhao",    { L"-", L"－", L"—", L"➖", nullptr } },
    { "weixiao",    { L"\U0001F600", L"^_^", L"~~~//(^v^)\\...", L"\U0001F60A", L"(^_^)", nullptr } },

    // ---- 常见运算 / 标点 / 符号名称 ----
    { "chenghao",   { L"×", L"✖", L"＊", nullptr } },
    { "chuhao",     { L"÷", L"➗", nullptr } },
    { "denghao",    { L"=", L"＝", nullptr } },
    { "xiaoyu",     { L"<", L"＜", L"《", nullptr } },
    { "dayu",       { L">", L"＞", L"》", nullptr } },
    { "xiaoyudengyu", { L"≤", nullptr } },
    { "dayudengyu", { L"≥", nullptr } },
    { "budengyu",   { L"≠", nullptr } },
    { "tanhao",     { L"!", L"！", L"‼", nullptr } },
    { "wenhao",     { L"?", L"？", L"⁉", nullptr } },
    { "maohao",     { L":", L"：", nullptr } },
    { "dunhao",     { L"、", nullptr } },
    { "douhao",     { L",", L"，", nullptr } },
    { "juhao",      { L"。", L".", nullptr } },
    { "fenhao",     { L";", L"；", nullptr } },
    { "xinghao",    { L"*", L"＊", L"×", nullptr } },
    { "xiexian",    { L"/", L"／", nullptr } },
    { "fanxiegang", { L"\\", L"＼", nullptr } },
    { "shuminghao", { L".", L"．", nullptr } },
    { "kuohao",     { L"(", L")", L"（", L"）", nullptr } },
    { "fangkuohao", { L"[", L"]", L"【", L"】", nullptr } },
    { "huakuohao",  { L"{", L"}", L"「", L"」", nullptr } },
    { "yinhao",     { L"\"", L"'", L"“", L"”", L"‘", L"’", nullptr } },
    { "shengluehao",{ L"…", L"……", nullptr } },
    { "pozhehao",   { L"—", L"－", L"–", nullptr } },
    { "shuzhi",     { L"|", L"｜", nullptr } },
    { "dolaohao",   { L"~", L"～", nullptr } },
    { "jianpan",    { L"⌨", nullptr } },
    { "duigou",     { L"✓", L"✔", L"√", nullptr } },
    { "chacha",     { L"✗", L"✘", L"×", nullptr } },
    { "yuanquan",   { L"○", L"●", L"◎", nullptr } },
    { "fangkuai",   { L"□", L"■", L"■", nullptr } },
    { "shangjian",  { L"↑", L"⬆", nullptr } },
    { "xiajian",    { L"↓", L"⬇", nullptr } },
    { "zuojian",    { L"←", L"⬅", nullptr } },
    { "youjian",    { L"→", L"➡", nullptr } },
    { "youxiang",   { L"✉", L"📧", nullptr } },
    { "wenjianjia", { L"📁", nullptr } },
    { "shouji",     { L"📱", nullptr } },
    { "dianhua",    { L"☎", L"📞", nullptr } },

    // ---- 表情 / emoji 名称 ----
    { "xiaolian",   { L"\U0001F600", L"\U0001F604", L"^_^", nullptr } },
    { "kaixin",     { L"\U0001F604", L"\U0001F603", L"\U0001F601", L"^_^", nullptr } },
    { "daxiao",     { L"\U0001F602", L"\U0001F606", L"\U0001F923", nullptr } },
    { "haohaoxiao", { L"\U0001F602", L"\U0001F923", nullptr } },
    { "weixiao",    { L"\U0001F600", L"^_^", L"~~~//(^v^)\\...", L"\U0001F60A", L"(^_^)", nullptr } },
    { "haixiu",     { L"\U0001F60A", L"\U0001F633", L"☺", nullptr } },
    { "wink",       { L"\U0001F609", nullptr } },
    { "se",         { L"\U0001F60F", L"\U0001F613", nullptr } },
    { "ai",         { L"❤", L"\U0001F496", L"\U0001F60D", nullptr } },
    { "aiqing",     { L"❤", L"\U0001F496", L"\U0001F49B", nullptr } },
    { "xin",        { L"❤", L"\U0001F496", nullptr } },
    { "kiss",       { L"\U0001F618", L"\U0001F60B", L"\U0001F48B", nullptr } },
    { "qinqin",     { L"\U0001F618", L"\U0001F48B", nullptr } },
    { "dianzan",    { L"\U0001F44D", L"👍", nullptr } },
    { "zan",        { L"\U0001F44D", nullptr } },
    { "budianzan",  { L"\U0001F44E", nullptr } },
    { "haoba",      { L"\U0001F44C", L"👌", nullptr } },
    { "kule",       { L"\U0001F622", L"\U0001F62D", L"T_T", nullptr } },
    { "kushi",      { L"\U0001F62D", L"T_T", nullptr } },
    { "beishang",   { L"\U0001F622", L"T_T", nullptr } },
    { "shangxin",   { L"\U0001F622", L"😢", nullptr } },
    { "shengqi",    { L"\U0001F620", L"\U0001F621", L">_<", nullptr } },
    { "fennu",      { L"\U0001F621", L"💢", nullptr } },
    { "jingya",     { L"\U0001F62E", L"\U0001F632", nullptr } },
    { "jingkong",   { L"\U0001F631", nullptr } },
    { "yihan",      { L"\U0001F613", L"\U0001F625", nullptr } },
    { "lenghan",    { L"\U0001F605", L"\U0001F613", L"-_-", nullptr } },
    { "baiyan",     { L"-_-", L"\U0001F610", nullptr } },
    { "fadai",      { L"\U0001F610", L"-_-", nullptr } },
    { "kun",        { L"\U0001F62A", L"\U0001F634", nullptr } },
    { "dahaqian",   { L"\U0001F634", nullptr } },
    { "touxiao",    { L"\U0001F60F", L"\U0001F602", nullptr } },
    { "huaixiao",   { L"\U0001F608", L"\U0001F606", nullptr } },
    { "bishi",      { L"\U0001F644", nullptr } },
    { "qieyi",      { L"\U0001F617", L"\U0001F618", nullptr } },
    { "guzhang",    { L"\U0001F44F", L"👏", nullptr } },
    { "woshou",     { L"\U0001F91D", nullptr } },
    { "baibai",     { L"\U0001F44B", L"👋", nullptr } },
    { "zhaoshou",   { L"\U0001F44B", nullptr } },
    { "heshou",     { L"\U0001F64F", L"🙏", nullptr } },
    { "baoquan",    { L"\U0001F64F", nullptr } },
    { "koutou",     { L"\U0001F446", nullptr } },
    { "wuzui",      { L"\U0001F92B", L"🤫", nullptr } },
    { "jingsong",   { L"\U0001F635", nullptr } },
    { "teng",       { L"\U0001F634", L"\U0001F635", nullptr } },
    { "yanwenzi",   { L"^_^", L"(^_^)", L"T_T", L">_<", L"-_-", L"o(∩_∩)o", L"~~~//(^v^)\\...", nullptr } },
    { "biaoqing",   { L"\U0001F600", L"^_^", L"T_T", nullptr } },

    // ---- 常用符号表情 ----
    { "huohua",     { L"🔥", nullptr } },
    { "shandian",   { L"⚡", nullptr } },
    { "xingxing",   { L"⭐", L"★", L"☆", nullptr } },
    { "taiyang",    { L"☀", L"🌞", nullptr } },
    { "yueliang",   { L"☾", L"🌙", nullptr } },
    { "caihong",    { L"🌈", nullptr } },
    { "hongxin",    { L"❤", L"♥", nullptr } },
    { "xianhua",    { L"🌹", L"🌸", nullptr } },
    { "dengpao",    { L"💡", nullptr } },
    { "zhong",      { L"🎯", L"✅", nullptr } },
    { "dui",        { L"✅", L"✔", nullptr } },
    { "cuo",        { L"❌", L"✘", nullptr } },
    { "tishi",      { L"⚠", L"❗", nullptr } },
    { "jinzhi",     { L"🚫", nullptr } },
    { "shijian",    { L"⏰", nullptr } },
    { "rongyi",     { L"☺", nullptr } },

    // ---- v58：温度符号与数学符号（对齐微软拼音直接打符号）----
    { "sheshidu",   { L"℃", L"°C", nullptr } },
    { "shedushi",   { L"℃", nullptr } },
    { "wendu",      { L"℃", L"°C", L"🌡", nullptr } },
    { "zhijiao",    { L"∠", L"∟", nullptr } },
    { "jiao",       { L"∠", L"∟", nullptr } },
    { "jiaodu",     { L"°", L"∠", nullptr } },
    { "du",         { L"°", L"℃", nullptr } },
    { "genhao",     { L"√", L"∛", L"∜", nullptr } },
    { "kaigen",     { L"√", nullptr } },
    { "pingfang",   { L"²", nullptr } },
    { "lifang",     { L"³", nullptr } },
    { "qiuhe",      { L"∑", nullptr } },
    { "jifen",      { L"∫", L"∮", nullptr } },
    { "wuxian",     { L"∞", nullptr } },
    { "wuqiong",    { L"∞", nullptr } },
    { "pingxing",   { L"∥", nullptr } },
    { "chuizhi",    { L"⊥", nullptr } },
    { "suoyi",      { L"∴", nullptr } },
    { "yinwei",     { L"∵", nullptr } },
    { "shuyu",      { L"∈", L"∉", nullptr } },
    { "jiaoji",     { L"∩", nullptr } },
    { "bingji",     { L"∪", nullptr } },
    { "kongji",     { L"∅", nullptr } },
    { "pai",        { L"π", nullptr } },
    { "yuanzhoulv", { L"π", nullptr } },
    { "yuedengyu",  { L"≈", L"≃", nullptr } },
    { "hengdengyu", { L"≡", nullptr } },
    { "zhengfu",    { L"±", nullptr } },
    { "alpha",      { L"α", nullptr } },
    { "beta",       { L"β", nullptr } },
    { "gamma",      { L"γ", nullptr } },
    { "delta",      { L"Δ", L"δ", nullptr } },
    { "theta",      { L"θ", nullptr } },
    { "lambda",     { L"λ", nullptr } },
    { "sigma",      { L"σ", L"Σ", nullptr } },
    { "omega",      { L"Ω", L"ω", nullptr } },
    { "oumu",       { L"Ω", nullptr } },
};

static const std::map<std::string, std::vector<std::wstring>>& Table() {
    static std::map<std::string, std::vector<std::wstring>> tbl = [] {
        std::map<std::string, std::vector<std::wstring>> m;
        for (const auto& e : kEmojiPinyinTable) {
            auto& vec = m[e.pinyin];
            for (int i = 0; e.items[i] && i < 8; ++i) {
                const std::wstring s(e.items[i]);
                if (std::find(vec.begin(), vec.end(), s) == vec.end())
                    vec.push_back(s);
            }
        }
        return m;
    }();
    return tbl;
}

// v51：判断一个候选是否"特殊符号"不能只看字符串，表里混入的普通汉字（如「哈哈」）
// 若进 Specials，正常拼音打出的该词会被当符号：不记词频、繁体不转、不参与续拼。
// 这里直接按字符集排除 CJK 统一表意文字。
static bool IsCjkString(const std::wstring& s) {
    for (wchar_t c : s) if (c >= 0x3400 && c <= 0x9FFF) return true;
    return false;
}

static const std::set<std::wstring>& Specials() {
    static std::set<std::wstring> sp = [] {
        std::set<std::wstring> s;
        for (const auto& kv : Table())
            for (const auto& w : kv.second)
                if (!IsCjkString(w)) s.insert(w);
        return s;
    }();
    return sp;
}

const std::vector<std::wstring>* EmojiPinyin::Lookup(const std::string& pinyin) {
    if (pinyin.empty()) return nullptr;
    const auto& tbl = Table();
    auto it = tbl.find(pinyin);
    return (it == tbl.end()) ? nullptr : &it->second;
}

bool EmojiPinyin::IsSpecial(const std::wstring& s) {
    if (s.empty()) return false;
    return Specials().count(s) != 0;
}
