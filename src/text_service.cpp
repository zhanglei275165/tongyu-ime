// 同宇智能输入法 · 原生 C++ TSF 文本服务 v2
// v2 新增：拼音引擎 + 组合上屏 + 候选窗（可在 WorkBuddy/Chromium 中打字）
#include <windows.h>
#include <objbase.h>
#include <msctf.h>
#include <new>
#include <atomic>
#include <cwchar>
#include <string>
#include <vector>

#include "guid.h"
#include "log.h"

#include "version.h"
#include "pinyin_engine.h"
#include "uv_mode.h"
#include "edit_session.h"
#include "candidate_window.h"
#include "user_dict.h"
#include "chinese_convert.h"
#include "zihui_dict.h"
#include "stroke_recognizer.h"
#include "handwrite_window.h"
#include "settings_window.h"
#include "dictionary_window.h"
#include "ime_state.h"
#include "status_bar.h"
#include "popup_menu.h"
#include "status_actions.h"
#include "emoji_pinyin.h"

#ifndef TY_USE_MSVC_CRT
void* __cdecl operator new(size_t n) { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
void* __cdecl operator new(size_t n, const std::nothrow_t&) noexcept { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
void __cdecl operator delete(void* p) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
void __cdecl operator delete(void* p, size_t) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
void __cdecl operator delete(void* p, const std::nothrow_t&) noexcept { if (p) HeapFree(GetProcessHeap(), 0, p); }
#endif

static HINSTANCE g_module = nullptr;
static std::atomic<LONG> g_dllRef{0};
static CRITICAL_SECTION g_cs;

// v51：共享资源（LoadEngine / s_lastCtx）的锁，可重入
struct CsLock {
    CRITICAL_SECTION* c;
    explicit CsLock(CRITICAL_SECTION* p) : c(p) { EnterCriticalSection(c); }
    ~CsLock() { LeaveCriticalSection(c); }
};

inline void DllAddRef() { g_dllRef.fetch_add(1); }
inline void DllRelease() { g_dllRef.fetch_sub(1); }

// v51：词库目录不再硬编码，优先用 DLL 所在目录下的 RimeData，找不到再退回默认安装目录
static std::wstring GetDataDir() {
    wchar_t mod[MAX_PATH] = {};
    if (g_module && GetModuleFileNameW(g_module, mod, MAX_PATH)) {
        std::wstring p(mod);
        size_t slash = p.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            std::wstring cand = p.substr(0, slash + 1) + L"RimeData";
            if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) return cand;
        }
    }
    return L"C:\\Program Files\\TongyuIME\\RimeData";
}

static void GuidToStr(GUID g, wchar_t* out, size_t cch) {
    swprintf(out, cch, L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
             (unsigned long)g.Data1, g.Data2, g.Data3,
             g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
             g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}

// ==================== TextService ====================
class TextService :
    public ITfTextInputProcessorEx,
    public ITfThreadMgrEventSink,
    public ITfKeyEventSink,
    public ITfCompositionSink
{
public:
    TextService() : _ref(1) {
        tyLog("TextService ctor (NATIVE %s %s)", TONGYU_VER, TONGYU_ARCH);
        DllAddRef();
    }
    virtual ~TextService() {
        tyLog("TextService dtor");
        // v51：异常路径（未走 Deactivate 就被释放）也要收尾，避免悬挂 sink 与计数泄漏
        ClearLastContext(this);
        if (_tim) {
            LONG left = InterlockedDecrement(&s_activeCount);
            if (left < 0) ClampActiveCount();
            ReleaseCom();
        }
        _composition = nullptr;
        DllRelease();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, IID_ITfTextInputProcessor_LOCAL) ||
            IsEqualIID(riid, IID_ITfTextInputProcessorEx_LOCAL)) {
            *ppv = static_cast<ITfTextInputProcessorEx*>(this);
        } else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink_LOCAL)) {
            *ppv = static_cast<ITfThreadMgrEventSink*>(this);
        } else if (IsEqualIID(riid, IID_ITfKeyEventSink_LOCAL)) {
            *ppv = static_cast<ITfKeyEventSink*>(this);
        } else if (IsEqualIID(riid, IID_ITfCompositionSink)) {
            *ppv = static_cast<ITfCompositionSink*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG v = InterlockedDecrement(&_ref);
        if (v == 0) delete this;
        return (ULONG)v;
    }

    STDMETHODIMP Activate(ITfThreadMgr* tim, TfClientId cid) override {
        return ActivateEx(tim, cid, 0);
    }
    STDMETHODIMP Deactivate() override {
        tyLog("Deactivate");
        if (!_tim) return S_OK;   // v51：重复 Deactivate 不再多减 s_activeCount
        // v30：清掉本实例残留组字状态，避免切回后旧拼音串到新窗口
        _pinyin.clear(); _allCands.clear(); _cands.clear();
        _page = 0; _selected = 0; _shiftPending = false; _caretValid = false;
        _openQuote = false;
        ClearCaretState();
        ClearLastContext(this);              // v51：释放最近活动上下文引用，防止悬空
        _composition = nullptr;              // v51：失活后组合已无效，不能再当 OP_SET 的目标
        // 切到其他输入法/失活：本进程最后一个实例失活时隐藏状态栏（不是常驻）
        LONG left = InterlockedDecrement(&s_activeCount);
        if (left <= 0) {
            ClampActiveCount();
            // 切到其他输入法：不只隐藏本进程那份，把各进程残留的状态栏全部清掉
            // （Windows 只通知当前有焦点的进程 Deactivate，其他进程那份不会收到通知）
            HideAllStatusBars();
            if (s_statusBar) s_statusBar->Hide();
        }
        if (s_candWnd) s_candWnd->Hide();
        s_udict.Flush();   // 退出/切换输入法时把延迟写入的习惯数据落盘
        ReleaseCom();
        return S_OK;
    }
    STDMETHODIMP ActivateEx(ITfThreadMgr* tim, TfClientId cid, DWORD flags) override {
        ULONGLONG tAct = GetTickCount64();
        tyLog("ActivateEx ENTER clientId=%lu flags=0x%08lX (%s)", (unsigned long)cid, (unsigned long)flags, TONGYU_VER);
        if (_tim) {
            // v30：同一实例重复激活（未先 Deactivate）：不重复 AddRef/注册，避免计数与引用错乱
            tyLog("ActivateEx already active, skip");
            return S_OK;
        }
        _clientId = cid;
        _tim = tim;
        _tim->AddRef();

        if (!s_engineReady) LoadEngine();
        // v30：每次激活都要计数并显示状态栏（原先只在首次 LoadEngine 里做，
        // 同进程再次激活/多实例激活会跳过 → 状态栏不显示、计数不配对）
        ShowStatusBarOnActivate();

        HRESULT hr = _tim->QueryInterface(IID_ITfSource, (void**)&_source);
        if (SUCCEEDED(hr) && _source) {
            hr = _source->AdviseSink(IID_ITfThreadMgrEventSink_LOCAL,
                                     static_cast<ITfThreadMgrEventSink*>(this), &_cookieThread);
            tyLog("AdviseSink(ThreadMgr) hr=0x%08lX", (unsigned long)hr);
        }
        ITfKeystrokeMgr* ks = nullptr;
        hr = _tim->QueryInterface(IID_ITfKeystrokeMgr_LOCAL, (void**)&ks);
        if (SUCCEEDED(hr) && ks) {
            hr = ks->AdviseKeyEventSink(cid, static_cast<ITfKeyEventSink*>(this), TRUE);
            tyLog("AdviseKeyEventSink hr=0x%08lX", (unsigned long)hr);
            ks->Release();
        }
        tyLog("ActivateEx OK (%s) %llums", TONGYU_VER, (unsigned long long)(GetTickCount64() - tAct));
        return S_OK;
    }

    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP OnSetFocus(ITfDocumentMgr*, ITfDocumentMgr*) override {
        // 切换文档：清空组字状态，避免状态串到新窗口
        if (!_pinyin.empty()) {
            _pinyin.clear(); _allCands.clear(); _cands.clear();
            _page = 0; _selected = 0; ClearCaretState();
            if (s_candWnd) s_candWnd->Hide();
        }
        return S_OK;
    }
    STDMETHODIMP OnPushContext(ITfContext*) override { return S_OK; }
    STDMETHODIMP OnPopContext(ITfContext*) override { return S_OK; }

    STDMETHODIMP OnCompositionTerminated(TfEditCookie, ITfComposition* pComp) override {
        // v60: segment continuation commits OP_COMMIT (ending old composition) then OP_SET
        // (starting new composition with remaining pinyin). Some apps deliver the old
        // composition's termination callback after the new one is created; ignoring it here
        // preserves the remaining pinyin and candidates (e.g. daxiaoyilv -> 打消 + yilv).
        ULONGLONG age = _segRefreshTick ? (GetTickCount64() - _segRefreshTick) : 0xFFFFFFFFULL;
        bool stale = (_segRefreshTick && age < 800) ||
                     (pComp && _composition && pComp != _composition);
        tyLog("OnCompositionTerminated comp=%p cur=%p segAge=%llu stale=%d",
              (void*)pComp, (void*)_composition, (unsigned long long)age, (int)stale);
        if (stale) return S_OK;
        _composition = nullptr;
        _segRefreshTick = 0;
        if (!_pinyin.empty()) {
            _pinyin.clear(); _allCands.clear(); _cands.clear();
            _page = 0; _selected = 0; ClearCaretState();
            if (s_candWnd) s_candWnd->Hide();
        }
        return S_OK;
    }

    STDMETHODIMP OnSetFocus(BOOL fForeground) override {
        tyLog("OnSetFocus(fg=%d)", fForeground ? 1 : 0);
        return S_OK;
    }
    // 组字中单独按 Shift → 拼音原样作为英文字母上屏
    void CommitRawPinyin(ITfContext* pic) {
        if (!pic) return;
        if (_pinyin.empty() || _pinyin[0] == 'v' || _pinyin[0] == 'u') return;
        std::wstring raw(_pinyin.begin(), _pinyin.end());
        tyLog("Shift 原样上屏 [%ls]", raw.c_str());
        CommitText(pic, raw);
        _pinyin.clear(); _allCands.clear(); _cands.clear(); _page = 0; _selected = 0;
        ClearCaretState();
        if (s_candWnd) s_candWnd->Hide();
    }
    STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM vk, LPARAM, BOOL* pfEaten) override {
        BOOL eat = ShouldEat(pic, vk);
        // v52：TSF 只对「被吞」的键回调 OnKeyDown。英文模式/CapsLock 下的字母、Shift+空格等
        // 放行的键不会回调 OnKeyDown，_shiftPending 会一直残留，松 Shift 时误当成「单击 Shift」
        // 切回中文（表现为 Shift 切换乱跳/不流畅）。这里提前清掉单击标记：
        //   · 放行的任意非 Shift 键 → 清；
        //   · Ctrl/Alt/Win/CapsLock 即使不吞也清（Shift+Ctrl、Shift+Win 组合键不算单击 Shift）；
        //   · 吞键的普通键不清（组字中 Shift+字母 还要靠它走 OnKeyDown 的「原样上屏」）。
        if (_shiftPending && vk != VK_SHIFT) {
            bool mod = (vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN ||
                        vk == VK_CAPITAL);
            if (!eat || mod) _shiftPending = false;
        }
        if (pfEaten) *pfEaten = eat;
        return S_OK;
    }
    STDMETHODIMP OnTestKeyUp(ITfContext*, WPARAM vk, LPARAM, BOOL* pfEaten) override {
        // 必须吃掉 Shift 抬起：TSF 只有在 OnTestKeyUp 返回 TRUE 时才会回调 OnKeyUp，
        // 否则多数应用里 Shift 中英切换（抬起触发）收不到，表现为"不灵敏/没反应"。
        // v43：组字中的 Shift 抬起也要吃掉，把「原样上屏」从按下延迟到抬起。
        if (pfEaten) *pfEaten = (vk == VK_SHIFT && (_shiftPending || !_pinyin.empty())) ? TRUE : FALSE;
        return S_OK;
    }
    STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM vk, LPARAM, BOOL* pfEaten) override {
        // v43：Shift 不立即动作，延迟到抬起——否则按 Shift+=（+ 号翻页）时，
        // Shift 按下瞬间就把拼音原样上屏，后面的 = 变成空组字输出 "=" 号。
        // 只有 Shift 期间没按其他键才算「单独按 Shift」。
        if (vk == VK_SHIFT) {
            _shiftPending = true;
        } else if (vk != VK_CONTROL && vk != VK_MENU) {
            // 兼容旧行为：组字中 Shift+字母 = 先把旧拼音原样上屏，再另起组字
            if (_shiftPending && !_pinyin.empty() && vk >= 'A' && vk <= 'Z')
                CommitRawPinyin(pic);
            _shiftPending = false;
        }
        // Caps Lock：切大写英文前必须结束残留组字（v30：走 CancelComposition 结束 TSF 组合；
        // 原先只清 _pinyin 不结束组合 → 组合文本残留在应用里且 _composition 状态错乱）
        if (vk == VK_CAPITAL && !_pinyin.empty()) CancelComposition(pic);
        if (pfEaten) *pfEaten = ShouldEat(pic, vk);
        if (pfEaten && *pfEaten) HandleKey(pic, vk);
        return S_OK;
    }
    STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM vk, LPARAM, BOOL* pfEaten) override {
        if (pfEaten) *pfEaten = FALSE;
        // Shift 抬起：单独按 → 组字中原样上屏 / 空组字切中英（微软拼音行为）
        if (vk == VK_SHIFT && _shiftPending) {
            _shiftPending = false;
            // v51：先按 Shift 再按 Ctrl/Win（Win+Shift+S 截图等）时，后续修饰键不归输入法管、
            // OnKeyDown 收不到，_shiftPending 一直是 true；松 Shift 时不能再切中英
            if (IsCtrlAltWinDown()) return S_OK;
            if (!_pinyin.empty()) {
                CommitRawPinyin(pic);
            } else {
                // Shift 空切：写全局状态，状态栏图标同步变化
                ImeState::SetChineseMode(!ImeState::ChineseMode());
                if (s_statusBar) s_statusBar->Refresh();   // v15：键盘切换也要同步状态栏显示
                tyLog("模式切换 -> %s（Shift 空切）", ImeState::ChineseMode() ? "中文" : "英文");
            }
        }
        return S_OK;
    }
    STDMETHODIMP OnPreservedKey(ITfContext*, REFGUID, BOOL* pfEaten) override {
        if (pfEaten) *pfEaten = FALSE;
        return S_OK;
    }

private:
    LONG _ref;
    ITfThreadMgr* _tim = nullptr;
    ITfSource* _source = nullptr;
    TfClientId _clientId = TF_CLIENTID_NULL;
    DWORD _cookieThread = 0;

    ITfComposition* _composition = nullptr;
    volatile LONG _pendingEdit = 0;
    POINT _caretPos = {0, 0};
    bool _caretValid = false;
    std::string _pinyin;
    std::vector<std::wstring> _allCands;
    std::vector<std::wstring> _cands;
    int _page = 0;
    int _selected = 0;
    bool _openQuote = false;
    // 实际生效模式 = 全局状态（状态栏可改）+ 锁定优先：
    // 锁定英文优先，其次全局中英状态
    bool EffectiveChineseMode() const {
        return ImeState::ChineseMode();
    }    bool _shiftPending = false;  // 空组字按 Shift 标记，抬起时切换中/英（照搬旧版 C#）

    // v34：逐字选字（微软/搜狗方式）——方向键在音节间移动光标，
    // 候选栏变成当前音节的单字候选；选定后锁定该字、整句候选按其覆盖重算。
    int _caretSyl = -1;                  // -1=整句候选；>=0=正在选第 _caretSyl 个音节的字
    std::vector<std::string> _syls;      // 当前拼音的音节切分
    std::wstring _locked;                // 每音节已锁定字（0=未选），与 _syls 等长
    void ClearCaretState() { _caretSyl = -1; _syls.clear(); _locked.clear(); }

    // v57：分段/逐字选词的「整句习惯」累计缓冲（注意：分段续拼只 erase 前缀不清 _pinyin，所以这里跨段保留）
    std::string _segOrigPy;              // 本轮第一次分段上屏前的完整拼音（已剥 '）
    std::wstring _segText;               // 本轮已分段上屏的文字拼接（简体）
    int _segSteps = 0;                   // 本轮已分段上屏段数
    ULONGLONG _segRefreshTick = 0;       // v60: 最近一次分段续拼刷新候选的时刻，用于忽略旧组合迟到的终止回调
    void ResetSegHabit() { _segOrigPy.clear(); _segText.clear(); _segSteps = 0; }
    // 整句收尾时把「原始完整拼音 -> 自选完整句」记进习惯库并立即落盘
    void LearnWholeSentence(const std::wstring& lastWord) {
        if (_segSteps < 1 || _segOrigPy.empty() || lastWord.empty()) { ResetSegHabit(); return; }
        std::wstring full = _segText + lastWord;
        s_udict.AddCount(_segOrigPy, full);
        s_udict.NoteCommitted(full);
        s_udict.Flush();   // 学会一句立即写盘，避免切进程/关软件丢失
        tyLog("整句习惯已记忆 键[%s] 句[%ls] 段数=%d", _segOrigPy.c_str(), full.c_str(), _segSteps + 1);
        ResetSegHabit();
    }

    static PinyinEngine* s_engine;
    // v52：s_engineReady 改为 volatile LONG：1=已开始加载（后台加载中或就绪），0=未加载/加载失败
    // 加载期间仍视为可用（ShouldEat 继续吞字母），真正用到引擎前在 WaitEngineLoaded 等加载完成
    static volatile LONG s_engineReady;
    static HANDLE s_engineDone;   // 后台加载完成事件（manual-reset，兼作「加载线程已启动」标志）
    static bool s_shellInit;   // v30：共享窗口/词库只初始化一次
    static UvMode* s_uv;
    static UserDict s_udict;
    static CandidateWindow* s_candWnd;
    static ZihuiDict s_zihui;
    static HandwriteWindow* s_handWnd;
    static SettingsWindow* s_setWnd;
    static DictionaryWindow* s_dictWnd;
    static StatusBar* s_statusBar;
    // 进程内已激活的 TextService 实例数（同一进程多线程共享同一个 s_statusBar）
    // 用于 Deactivate 判定：只有最后一个实例失活才隐藏状态栏，
    // 避免"新线程先 Activate、旧线程后 Deactivate"的顺序把刚显示的状态栏又隐藏
    static volatile LONG s_activeCount;
    static EmojiPanel* s_emojiWnd;
    // 最近一次有输入活动的实例与上下文：状态栏/表情面板这些独立窗口
    // 需要把内容插回用户正在编辑的地方
    static TextService* s_lastSvc;
    static ITfContext* s_lastCtx;

    // v51：s_lastCtx / s_lastSvc 都带引用计数，防止文档关闭/实例销毁后悬空
    static void SetLastContext(TextService* svc, ITfContext* pic) {
        if (pic) pic->AddRef();
        if (svc) svc->AddRef();
        ITfContext* oldCtx = nullptr;
        TextService* oldSvc = nullptr;
        {
            CsLock lk(&g_cs);
            oldCtx = s_lastCtx; oldSvc = s_lastSvc;
            s_lastCtx = pic; s_lastSvc = svc;
        }
        if (oldCtx) oldCtx->Release();
        if (oldSvc) oldSvc->Release();
    }
    // 取最近活动的上下文+实例（两者都已 AddRef，调用方负责 Release；svcOut 可为空）
    static ITfContext* AcquireLastContext(TextService** svcOut) {
        ITfContext* c = nullptr;
        TextService* s = nullptr;
        {
            CsLock lk(&g_cs);
            c = s_lastCtx; s = s_lastSvc;
            if (c) c->AddRef();
            if (s) s->AddRef();
        }
        if (svcOut) *svcOut = s;
        else if (s) s->Release();
        return c;
    }
    static void ClearLastContext(TextService* svc) {
        ITfContext* ctx = nullptr;
        TextService* oldSvc = nullptr;
        {
            CsLock lk(&g_cs);
            if (!svc || s_lastSvc == svc) {
                ctx = s_lastCtx; s_lastCtx = nullptr;
                if (svc) { oldSvc = s_lastSvc; s_lastSvc = nullptr; }
            }
        }
        if (ctx) ctx->Release();
        if (oldSvc) oldSvc->Release();
    }

    void ReleaseCom() {
        if (_source && _cookieThread) { _source->UnadviseSink(_cookieThread); _cookieThread = 0; }
        if (_source) { _source->Release(); _source = nullptr; }
        if (_tim) {
            ITfKeystrokeMgr* ks = nullptr;
            if (SUCCEEDED(_tim->QueryInterface(IID_ITfKeystrokeMgr_LOCAL, (void**)&ks)) && ks) {
                ks->UnadviseKeyEventSink(_clientId);
                ks->Release();
            }
            _tim->Release();
            _tim = nullptr;
        }
    }
    // 只在肯定没有并发 Increment 的情况下使用（CAS 失败说明别的线程刚激活，保留新值）
    static void ClampActiveCount() {
        LONG cur = InterlockedCompareExchange((volatile LONG*)&s_activeCount, 0, 0);
        while (cur < 0) {
            LONG prev = InterlockedCompareExchange((volatile LONG*)&s_activeCount, 0, cur);
            if (prev == cur) break;
            cur = prev;
        }
    }

    // v30：每次激活都计数并显示本进程的状态栏。
    // 原实现放在 LoadEngine 里，同进程第二次激活（s_engineReady 已为 true）会整个跳过：
    // 激活计数不增、状态栏不显示；同进程多线程/多实例时任一实例先 Deactivate
    // 就把计数减到 0，把别的仍在激活的实例的状态栏一起 HideAllStatusBars 藏掉。
    static void ShowStatusBarOnActivate() {
        InterlockedIncrement(&s_activeCount);
        if (s_statusBar && s_statusBar->hwnd()) {
            // 全局同一时刻只留本进程这一份可见（其他进程各持有自己的 DLL 副本/状态栏窗口）
            HideForeignStatusBars(GetCurrentProcessId());
            // 贴在屏幕右下角（工作区右下，留出任务栏空间）
            RECT wa;
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
            int bw = StatusBar::BarWidth();   // v32：统一由 status_bar.cpp 计算，改宽度不用两处同步
            s_statusBar->Show(wa.right - bw - 12, wa.bottom - 40);
            // v28：防止旧进程晚到的 Deactivate→HideAllStatusBars 把刚显示的状态栏误藏
            s_statusBar->ArmShowGuard([]() { return s_activeCount > 0; });
        }
    }

    // v52：拼音引擎后台加载线程——106MB pinyin_cache.bin 读取+校验约 250ms，
    // 原先在 ActivateEx 内同步执行，Win+空格 切到新进程时卡顿约 300-400ms。
    // 现在 ActivateEx 只起线程立即返回；首次真正用引擎前由 WaitEngineLoaded() 兜底等一次。
    static DWORD WINAPI EngineLoadProc(LPVOID p) {
        std::wstring* dir = static_cast<std::wstring*>(p);
        DllAddRef();   // 加载期间禁止 DLL 被卸载
        bool ok = false;
        if (s_engine && dir) {
            ok = s_engine->Load(dir->c_str());
            tyLog("拼音引擎加载 ok=%d info=%s", ok ? 1 : 0, s_engine->LoadInfo().c_str());
        }
        delete dir;
        if (!ok) InterlockedExchange((volatile LONG*)&s_engineReady, 0);   // 失败：放行字母给应用
        if (s_engineDone) SetEvent(s_engineDone);
        DllRelease();
        return 0;
    }
    // 用到 s_engine 之前调用：后台加载尚未完成时等它结束（事件已置位时几乎零开销）
    static void WaitEngineLoaded() {
        if (s_engineReady == 1 && s_engineDone && s_engine) {
            DWORD w = WaitForSingleObject(s_engineDone, 15000);
            if (w != WAIT_OBJECT_0) tyLog("等待拼音引擎加载超时 w=%lu", (unsigned long)w);
        }
    }

    void LoadEngine() {
        // v51：整个加载过程加锁，避免同一进程两个 UI 线程同时首次激活时重复加载/重复建窗
        CsLock lk(&g_cs);
        std::wstring dataDirW = GetDataDir();
        const wchar_t* dataDir = dataDirW.c_str();
        const ULONGLONG t0 = GetTickCount64();
        if (!s_engine) s_engine = new (std::nothrow) PinyinEngine();
        if (s_engine && !s_engineReady && !s_engineDone) {
            s_engineDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            InterlockedExchange((volatile LONG*)&s_engineReady, 1);   // 先置位：加载期间仍吞字母
            std::wstring* arg = new (std::nothrow) std::wstring(dataDirW);
            HANDLE th = arg ? CreateThread(nullptr, 0, &TextService::EngineLoadProc, arg, 0, nullptr) : nullptr;
            if (th) {
                CloseHandle(th);
                tyLog("拼音引擎后台加载已启动");
            } else {
                delete arg;
                // 线程创建失败：退回同步加载
                bool ok = s_engine->Load(dataDir);
                tyLog("拼音引擎加载(同步) ok=%d info=%s", ok ? 1 : 0, s_engine->LoadInfo().c_str());
                InterlockedExchange((volatile LONG*)&s_engineReady, ok ? 1 : 0);
                if (s_engineDone) SetEvent(s_engineDone);
            }
        }
        // 以下共享窗口/词库只初始化一次（原实现每次 LoadEngine 都会重跑，重试时会重复加载）
        if (s_shellInit) return;
        s_shellInit = true;
        // v52：分阶段耗时日志，定位激活卡顿（ActivateEx 同步部分只剩这些）
        auto phase = [&](const char* name) {
            tyLog("LoadEngine phase %s: +%llums", name, (unsigned long long)(GetTickCount64() - t0));
        };
        phase("start");
        s_udict.Load();
        phase("udict");
        if (!s_uv) s_uv = new (std::nothrow) UvMode(dataDir);
        phase("uv");
        if (!s_candWnd) {
            s_candWnd = new (std::nothrow) CandidateWindow();
            if (s_candWnd) {
                s_candWnd->Create(g_module);
                s_candWnd->OnSelect = [](int idx) { OnCandidateSelect(idx); };
            }
        }
        phase("candWnd");
        // 字汇词典索引（字典功能）
        s_zihui.Load(dataDir);
        phase("zihui");
        // 手写 / 设置 / 字典窗口（懒创建，回调在下方挂接）
        if (!s_handWnd) {
            s_handWnd = new (std::nothrow) HandwriteWindow();
            if (s_handWnd && s_handWnd->Create(g_module)) {
                s_handWnd->OnRecognize = [](const std::string& code) {
                    if (!s_uv || code.empty()) { if (s_handWnd) s_handWnd->SetCandidates({}); return; }
                    auto c = s_uv->GetStrokeCandidates(code, true);  // v31: 手写容错+字频排序
                    if (s_handWnd) s_handWnd->SetCandidates(c);
                };
                // 上屏回调统一挂在这里（两条入口：多功能菜单 / Ctrl+.），
                // 复用 s_lastSvc/s_lastCtx，避免捕获可能已失效的 ITfContext*。
                s_handWnd->OnCommit = [](const std::wstring& ch) { OnHandwriteCommit(ch); };
            }
        }
        phase("handWnd");
        if (!s_setWnd) {
            s_setWnd = new (std::nothrow) SettingsWindow();
            if (s_setWnd) {
                s_setWnd->Create(g_module);
                // v33：设置里切夜间/中文标点后同步刷新状态栏
                s_setWnd->OnStateChanged = []() { if (s_statusBar) s_statusBar->Refresh(); };
                // 关闭设置后无需额外处理：简繁模式每次取候选/上屏时实时读取
            }
        }
        phase("setWnd");
        if (!s_dictWnd) {
            s_dictWnd = new (std::nothrow) DictionaryWindow();
            if (s_dictWnd && s_dictWnd->Create(g_module)) {
                s_dictWnd->OnQuery = [](const std::wstring& q) { OnDictQuery(q); };
            }
        }
        phase("dictWnd");
        // 悬浮状态栏 + 表情面板
        ImeState::Load();
        if (!s_statusBar) {
            s_statusBar = new (std::nothrow) StatusBar();
            if (s_statusBar && s_statusBar->Create(g_module)) {
                s_statusBar->OnButton = [](int idx) { OnStatusButton(idx); };
            }
        }
        phase("statusBar");
        if (!s_emojiWnd) {
            s_emojiWnd = new (std::nothrow) EmojiPanel();
            if (s_emojiWnd && s_emojiWnd->Create(g_module)) {
                s_emojiWnd->OnPick = [](const std::wstring& e) { OnEmojiPick(e); };
            }
        }
        phase("emojiWnd");
    }

    // 状态栏按钮点击（静态，便于 lambda 捕获）
    static void OnStatusButton(int idx) {
        if (!s_statusBar) return;
        // 纯状态切换的部分走共享模块（可独立单测）
        if (StatusBarToggleState(idx)) {
            // v51：切到英文时把最近活动实例的组字结束掉，避免残留组合 + 候选状态
            if (idx == SB_CNEN && !ImeState::ChineseMode()) {
                TextService* svc = nullptr;
                ITfContext* ctx = AcquireLastContext(&svc);
                if (svc && ctx) svc->CancelComposition(ctx);
                if (ctx) ctx->Release();
                if (svc) svc->Release();
            }
            tyLog("状态栏: 切换 idx=%d chinese=%d punct=%d night=%d",
                  idx, ImeState::ChineseMode(), ImeState::ChinesePunct(),
                  ImeState::NightMode());
            s_statusBar->Refresh();
            return;
        }
        switch (idx) {
        case SB_SETTINGS: { // 扳手：设置
            POINT pt; GetCursorPos(&pt);
            if (s_setWnd) s_setWnd->Show(pt.x, pt.y);
            break;
        }
        case SB_EMOJI: { // 笑脸：表情面板
            POINT pt; GetCursorPos(&pt);
            if (s_emojiWnd) s_emojiWnd->Show(pt.x - 20, pt.y + 10);
            break;
        }
        case SB_MORE: { // 方块：多功能菜单
            POINT pt; GetCursorPos(&pt);
            ShowMoreMenu(pt.x, pt.y);
            break;
        }
        default: break;
        }
        s_statusBar->Refresh();
    }

    // 多功能菜单（工具按钮）
    // v54：只保留 手写输入 + 查字典（字彙），移除 v51 加回的简繁三项；
    //      简繁设置仍在设置窗口里，功能本身不受影响
    static void ShowMoreMenu(int x, int y) {
        std::vector<Popup::MenuItem> full = BuildMoreMenuItems();
        int cmd = Popup::ShowMenu(s_statusBar ? s_statusBar->hwnd() : nullptr, x, y, full);
        switch (cmd) {
        case CMD_HANDWRITE: {  // 手写
            POINT pt; GetCursorPos(&pt);
            if (s_handWnd) { s_handWnd->ClearCanvas(); s_handWnd->Show(pt.x, pt.y); }
            break;
        }
        case CMD_DICT: {  // 查字典：有候选字则预填，无候选则空输入框让用户直接输入
            std::wstring query;
            {
                CsLock lk(&g_cs);
                if (s_lastSvc && s_lastSvc->_selected >= 0 &&
                    s_lastSvc->_selected < (int)s_lastSvc->_cands.size() &&
                    !s_lastSvc->_cands[s_lastSvc->_selected].empty())
                    query = s_lastSvc->_cands[s_lastSvc->_selected].substr(0, 1);
            }
            if (s_dictWnd) OnDictQuery(query);
            if (s_dictWnd) ShowDictFor(query);
            break;
        }
        case CMD_UMODE: {  // U 模式提示
            MessageBoxW(nullptr, L"U 模式：直接在输入框敲 u 开头，然后按五笔画码\n"
                                L"例如：一 = h， 十 = hs， 口 = hsp",
                        L"同宇输入法 · U 模式", MB_OK | MB_ICONINFORMATION);
            break;
        }
        case CMD_VMODE: {  // V 模式提示
            MessageBoxW(nullptr, L"V 模式：直接敲 v 开头\n"
                                L"v123 = 一百二十三（候选标签 a/b/c）\n"
                                L"v = 符号面板，ve = 标点符号",
                        L"同宇输入法 · V 模式", MB_OK | MB_ICONINFORMATION);
            break;
        }
        case CMD_NIGHT_TOGGLE:
            ImeState::SetNightMode(!ImeState::NightMode());
            break;
        case CMD_PUNCT_TOGGLE:
            ImeState::SetChinesePunct(!ImeState::ChinesePunct());
            break;
        case CMD_SETTINGS: {
            POINT pt; GetCursorPos(&pt);
            if (s_setWnd) s_setWnd->Show(pt.x, pt.y);
            break;
        }
        case CMD_ABOUT:
            MessageBoxW(nullptr, L"同宇输入法 " TONGYU_VER L"\n\n"
                                L"原生 C++ TSF 输入法 · 本地运行 · 不联网\n"
                                L"词库 55 万条 · U/V 模式 · 习惯记忆 · 手写 · 字彙字典",
                        L"关于同宇输入法", MB_OK | MB_ICONINFORMATION);
            break;
        default: break;
        }
        if (s_statusBar) s_statusBar->Refresh();
    }

    // 表情上屏：插入最近活动的编辑上下文
    static void OnEmojiPick(const std::wstring& e) {
        tyLog("表情上屏 [%ls]", e.c_str());
        // v51：上下文与实例都带引用取出，文档关闭后点击也不会野指针崩溃
        TextService* svc = nullptr;
        ITfContext* ctx = AcquireLastContext(&svc);
        if (!ctx || !svc) {
            tyLog("表情上屏失败：无活动上下文");
            if (ctx) ctx->Release();
            if (svc) svc->Release();
            return;
        }
        svc->CommitText(ctx, e);
        ctx->Release();
        svc->Release();
    }

        // 手写选字上屏：与表情一致，插入最近活动的编辑上下文
        static void OnHandwriteCommit(const std::wstring& ch) {
            tyLog("手写上屏 [%ls]", ch.c_str());
            if (ch.empty()) return;
            TextService* svc = nullptr;
            ITfContext* ctx = AcquireLastContext(&svc);
            if (!ctx || !svc) {
                tyLog("手写上屏失败：无活动上下文");
                if (ctx) ctx->Release();
                if (svc) svc->Release();
                return;
            }
            svc->CommitText(ctx, ch);
            ctx->Release();
            svc->Release();
            if (s_handWnd) s_handWnd->Hide();
        }

        // v40：候选栏鼠标点选（防重入，复用最近活动的 TextService/上下文）
        static void OnCandidateSelect(int idx) {
            static LONG s_candClickBusy = 0;
            if (InterlockedCompareExchange(&s_candClickBusy, 1, 0) != 0) return;
            do {
                TextService* svc = nullptr;
                ITfContext* ctx = AcquireLastContext(&svc);
                if (!ctx || !svc) { if (ctx) ctx->Release(); if (svc) svc->Release(); break; }
                if (idx < 0 || idx >= (int)svc->_cands.size()) {
                    ctx->Release(); svc->Release(); break;
                }
                tyLog("候选鼠标点击 idx=%d", idx);
                svc->CommitCandidate(ctx, idx);
                ctx->Release();
                svc->Release();
            } while (false);
            InterlockedExchange(&s_candClickBusy, 0);
        }

    // 字典查询：输入任意字 -> 简转繁后逐字查字汇 -> 回填结果
    // 字汇是繁体字库（如「金」「馬」），简体字需转繁才命中
    static void OnDictQuery(const std::wstring& query) {
        if (!s_dictWnd) return;
        if (query.empty()) {
            s_dictWnd->SetResult(L"在上方输入汉字查询《字彙》释义。\r\n支持简体（自动转繁体查）。");
            return;
        }
        std::wstring out;
        int shown = 0;
        for (wchar_t ch : query) {
            // 跳过空白/标点
            if (ch == L' ' || ch == L'\r' || ch == L'\n' || ch == L'\t') continue;
            wchar_t lookup = ch;
            std::wstring trad = ChineseConvert::ToTraditional(std::wstring(1, ch));
            if (trad.size() == 1) lookup = trad[0];
            std::wstring one = s_zihui.Format(lookup);
            if (one.empty()) {
                wchar_t buf[80];
                swprintf(buf, 80, L"【字彙】未收录「%lc」", lookup);
                one = buf;
            }
            if (!out.empty()) out += L"\r\n\r\n";
            out += one;
            if (++shown >= 6) { out += L"\r\n\r\n…（仅显示前 6 字）"; break; }
        }
        if (out.empty()) out = L"在上方输入汉字查询《字彙》释义。";
        s_dictWnd->SetResult(out);
    }

    // 显示字典窗口并预填字（可为空 -> 空时聚焦输入框）
    static void ShowDictFor(const std::wstring& query) {
        if (!s_dictWnd) return;
        POINT pt; GetCursorPos(&pt);
        s_dictWnd->Show(query, pt.x + 8, pt.y + 8);
    }
    static void ShowDictFor(wchar_t ch) { ShowDictFor(std::wstring(1, ch)); }

    // V/U 模式候选（照搬正式版 C# RefreshCandidates 优先级）
    // 符号库 tag 带前导 '/'，故查符号时同时试 tag 与 "/"+tag
    static std::vector<std::wstring> SymLookup(UvMode* uv, const std::string& tag) {
        if (!uv) return {};
        auto r = uv->GetSymbolCandidates(tag);
        if (r.empty() && !tag.empty() && tag[0] != '/') r = uv->GetSymbolCandidates("/" + tag);
        return r;
    }
    // v+数字金额模式：标签用 a/b/c（微软行为，数字键被金额占用）
    bool IsMoneyMode() const {
        if (_pinyin.size() < 2 || _pinyin[0] != 'v') return false;
        for (size_t i = 1; i < _pinyin.size(); ++i) {
            char c = _pinyin[i];
            if (!((c >= '0' && c <= '9') || c == '.')) return false;
        }
        return true;
    }
    void RefreshUvCandidates() {
        _allCands.clear();
        if (_pinyin.size() == 1) {
            _allCands.push_back(_pinyin[0] == 'v' ? UvMode::VHelp() : UvMode::UHelp());
        } else if (_pinyin[0] == 'v' && s_uv) {
            std::string tag = _pinyin.substr(1);
            // 旧版：符号优先 → 动态兜底（金额/日期/时间/公式）
            _allCands = SymLookup(s_uv, tag);
            if (_allCands.empty()) _allCands = s_uv->GetDynamicCandidates(tag);
        } else if (_pinyin[0] == 'u' && s_uv) {
            std::string tag = _pinyin.substr(1);
            if (tag.find('\'') != std::string::npos) {
                // 部件组字：u'cao'ri'shi -> 草（优先于笔画/符号）
                _allCands = s_uv->GetComponentCandidates(tag);
            } else if (!tag.empty() && tag[0] == 'u') {
                // uu 开头 = 符号/数字分类（微软风格，避开笔画码 hspnz）
                std::string ct = tag.substr(1);
                _allCands = SymLookup(s_uv, ct);
                if (_allCands.empty()) _allCands = s_uv->GetDynamicCandidates(ct);
            } else {
                // v27：无引号自动部件组字（ucaorili -> 萻 / ucaorishi -> 草）；
                // 组字有命中就独占候选，不再混拼音词（避免"草日历/操日历"这类噪音）；
                // 没命中才退回拼音联想（ucao -> 草/曹/槽）。
                if (!tag.empty()) _allCands = s_uv->GetComponentCandidatesAuto(tag);
                if (_allCands.empty() && s_engineReady && !tag.empty()) {
                    _allCands = s_engine->GetCandidates(tag.c_str(), 54);
                }
                if (_allCands.empty()) _allCands = s_uv->GetStrokeCandidates(tag);
                if (_allCands.empty()) _allCands = SymLookup(s_uv, tag);
                if (_allCands.empty()) _allCands = s_uv->GetDynamicCandidates(tag);
                // 繁体模式2：U 模式候选也转繁
                if (ChineseConvert::Mode() == 2) {
                    for (auto& c : _allCands) c = ChineseConvert::ForCandidate(c);
                }
            }
        }
        _page = 0;
        SlicePage();
    }

    static bool ShiftDown() { return (GetKeyState(VK_SHIFT) & 0x8000) != 0; }
    static bool CapsLockOn() { return (GetKeyState(VK_CAPITAL) & 0x0001) != 0; }  // Caps Lock toggle 状态
    // 照搬正式版 C#：Ctrl/Alt/Win 组合键一律放行（Ctrl+C/V、Win+空格切输入法等）
    static bool KeyDown(int vk) {
        return (GetAsyncKeyState(vk) & 0x8000) != 0 || (GetKeyState(vk) & 0x8000) != 0;
    }
    static bool IsCtrlAltWinDown() {
        return KeyDown(VK_CONTROL) || KeyDown(VK_MENU) || KeyDown(VK_LWIN) || KeyDown(VK_RWIN);
    }
    static bool IsModifierKey(WPARAM vk) {
        return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU ||
               vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL ||
               vk == VK_NUMLOCK || vk == VK_SCROLL;
    }

    // UV 模式 tag 累积用：数字/OEM 键 → shift 感知的实际字符；非累积键返回 0
    static char ShiftAwareChar(WPARAM vk) {
        bool shift = ShiftDown();
        if (vk >= '0' && vk <= '9') {
            if (!shift) return (char)vk;
            switch (vk) {
                case '1': return '!'; case '2': return '@'; case '3': return '#';
                case '4': return '$'; case '5': return '%'; case '6': return '^';
                case '7': return '&'; case '8': return '*'; case '9': return '(';
                case '0': return ')';
            }
        }
        switch (vk) {
            case 0xBA: return shift ? ':' : ';';
            case 0xBB: return shift ? '+' : '=';
            case 0xBC: return shift ? '<' : ',';
            case 0xBD: return shift ? '_' : '-';
            case 0xBE: return shift ? '>' : '.';
            case 0xBF: return shift ? '?' : '/';
            case 0xDB: return shift ? '{' : '[';
            case 0xDD: return shift ? '}' : ']';
            case 0xDE: return shift ? '"' : '\'';
            case 0xDF: return shift ? '|' : '\\';
            case 0xC0: return shift ? '~' : '`';
            default: return 0;
        }
    }

    // 小键盘归一化：VK_NUMPAD0-9 (0x60-0x69) 与小写字母 a-i (0x61-0x69)、
    // VK_MULTIPLY..DIVIDE (0x6A-0x6F) 与 j-o 虚拟键码完全重叠。
    // TSF 回调收到的是虚拟键码，必须先转成实际字符，否则按小键盘数字会出字母。
    // 返回 0 表示非小键盘键。
    static char NumpadChar(WPARAM vk) {
        if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
            return (char)('0' + (vk - VK_NUMPAD0));
        switch (vk) {
            case VK_MULTIPLY:  return '*';
            case VK_ADD:       return '+';
            case VK_SEPARATOR: return ',';
            case VK_SUBTRACT:  return '-';
            case VK_DECIMAL:   return '.';
            case VK_DIVIDE:    return '/';
            default: return 0;
        }
    }

    static bool IsPunctVk(WPARAM vk) {
        if (vk == 0xBA || vk == 0xBC || vk == 0xBE || vk == 0xBF ||
            vk == 0xDB || vk == 0xDD || vk == 0xDE) return true;
        // v51：Shift+数字全部算标点键（1 9 0 映射全角，2~8 无映射则原样半角输出），
        // 否则组字中 Shift+2 等会被吞掉却什么都没发生
        if (vk >= '0' && vk <= '9' && ShiftDown()) return true;
        return false;
    }
    // 中文模式标点映射（照正式版 TongyuCSharp/Tsf/TextService.cs ChinesePunct 移植）
    static std::wstring ChinesePunct(WPARAM vk) {
        bool shift = ShiftDown();
        wchar_t c = 0;
        switch (vk) {
            case 0xBA: c = shift ? ':' : ';'; break;   // ; :
            case 0xBC: c = shift ? '<' : ','; break;   // , <
            case 0xBE: c = shift ? '>' : '.'; break;   // . >
            case 0xBF: c = shift ? '?' : '/'; break;   // / ?
            case 0xDB: c = shift ? '{' : '['; break;   // [ {
            case 0xDD: c = shift ? '}' : ']'; break;   // ] }
            case 0xDE: c = shift ? '"' : '\''; break;  // ' "
            case '1':  c = shift ? '!' : 0; break;
            case '9':  c = shift ? '(' : 0; break;
            case '0':  c = shift ? ')' : 0; break;
            default: return L"";
        }
        std::wstring r;
        switch (c) {
            case ',': r = L"，"; break;
            case '.': r = L"。"; break;
            case ';': r = L"；"; break;
            case ':': r = L"："; break;
            case '?': r = L"？"; break;
            case '/': r = L"、"; break;
            case '!': r = L"！"; break;
            case '(': r = L"（"; break;
            case ')': r = L"）"; break;
            case '[': r = L"【"; break;
            case ']': r = L"】"; break;
            case '<': r = L"《"; break;
            case '>': r = L"》"; break;
            case '\'': case '"': r = L""; break;  // 引号在调用处交替处理
            default: return L"";                   // { } 等保持半角放行
        }
        return r;
    }

    // 快捷键：Ctrl+. 手写 / Ctrl+; 查字典 / Ctrl+Shift+P 设置
    static bool IsHotkey(WPARAM vk) {
        if (!KeyDown(VK_CONTROL)) return false;
        // v30：Alt/Win 组合不算热键（否则 Ctrl+Alt+. 之类会被误吞）
        if (KeyDown(VK_MENU) || KeyDown(VK_LWIN) || KeyDown(VK_RWIN)) return false;
        if (vk == VK_OEM_PERIOD) return true;        // Ctrl+.  手写
        if (vk == VK_OEM_1) return true;             // Ctrl+;  查字
        if (vk == 'P' && KeyDown(VK_SHIFT)) return true;  // Ctrl+Shift+P 设置
        return false;
    }

    BOOL ShouldEat(ITfContext* pic, WPARAM vk) {
        if (!s_engineReady) return FALSE;
        // 功能键 F1~F24 一律放行：VK_F1=0x70='p'、VK_F2=0x71='q'… 数值与 ASCII 小写
        // 字母重叠，若不先拦截会被当成字母打进拼音（按 F2 出 q 的根因）。
        if (vk >= VK_F1 && vk <= VK_F24) return FALSE;
        // 快捷键优先：吞掉交给 HandleKey（必须在修饰键拦截之前）
        if (IsHotkey(vk)) return TRUE;
        // Shift：组字中吞掉（拼音原样上屏）；空组字也吞掉，确保 TSF 一定回调 OnKeyDown/OnKeyUp
        // —— 否则很多应用里按 Shift 收不到按下事件，中英切换（Shift 空切）失效。
        // Ctrl/Alt/Win 组合（如 Ctrl+Shift 切换输入法）不拦，保持系统快捷键可用。
        if (vk == VK_SHIFT && !IsCtrlAltWinDown()) return TRUE;
        // 修饰键 / Ctrl+Alt+Win 组合：一律不吞，交给系统和应用
        if (IsModifierKey(vk)) return FALSE;
        // 英文模式（Shift 空切）或 Caps Lock 大写：字母键一律放行，系统直接输出英文，不进拼音组字
        bool enMode = !EffectiveChineseMode() || CapsLockOn();
        if (enMode) {
            // 虚拟键码字母只有大写段 0x41-0x5A；小写段 0x61-0x7A 会撞上 F1-F11
            bool letter = (vk >= 'A' && vk <= 'Z');
            if (letter) return FALSE;
        }
        if (IsCtrlAltWinDown()) return FALSE;
        // 小键盘归一化：0x60-0x6F 与字母 a-o 重叠，必须先转成实际字符
        char npChar = NumpadChar(vk);
        if (npChar) {
            if (npChar >= '0' && npChar <= '9') vk = (WPARAM)npChar;  // 数字重写，复用现有数字分支
            else return (!_pinyin.empty() && (_pinyin[0]=='v' || _pinyin[0]=='u')) ? TRUE : FALSE;  // 运算符仅 UV 组字吞
        }
        bool isLetter = (vk >= 'A' && vk <= 'Z');
        if (!_pinyin.empty()) {
            if (isLetter) return TRUE;
            if (vk >= '0' && vk <= '9') return TRUE;
            if (vk == VK_SPACE || vk == VK_RETURN || vk == VK_BACK || vk == VK_ESCAPE) return TRUE;
            if (vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT) return TRUE;
            if (vk == VK_SHIFT || vk == VK_PRIOR || vk == VK_NEXT) return TRUE;
            if (vk == 0xBB || vk == 0xBD) return TRUE;   // = - 翻页
            // 撇号 '：拼音音节分隔符（xi'an=西安）/ U 模式部件分隔（u'cao'ri'shi）都必须吞进组字
            // v53：原先只在 U 模式才吞，普通拼音里 xi'an 的 ' 直接漏给应用 → 打不出「西安」
            if (vk == 0xDE) return TRUE;
            // OEM 标点（UV tag 累积）。v51：一律吞进来交给 HandleKey 处理——
            // 半角标点模式下若直接放行，标点会插进仍激活的组合里、候选状态错乱
            if ((vk >= 0xBA && vk <= 0xC0) || vk == 0xDF) return TRUE;
            return FALSE;
        }
        if (EffectiveChineseMode() && ImeState::ChinesePunct() && IsPunctVk(vk)) {
            if (vk == 0xDE) return TRUE;                 // 引号：成对交替
            if (!ChinesePunct(vk).empty()) return TRUE;   // 有对应全角标点
            return FALSE;                                 // v51：{ } 等保持半角放行，不能吞掉
        }
        return isLetter ? TRUE : FALSE;
    }

    void HandleKey(ITfContext* pic, WPARAM vk) {
        if (!pic) return;
        // 功能键 F1~F24 不处理：VK_F1..F11(0x70..0x7A) 与 ASCII 小写字母数值重叠
        if (vk >= VK_F1 && vk <= VK_F24) return;
        // 记住最近活动的上下文，供状态栏/表情面板回插内容（v51：带引用计数，防悬空）
        SetLastContext(this, pic);
        // ===== 快捷键（Ctrl 组合）=====
        if (IsHotkey(vk)) {
            POINT pt; GetCursorPos(&pt);
            if (vk == VK_OEM_PERIOD) {          // Ctrl+. 手写
                if (s_handWnd) {
                    s_handWnd->ClearCanvas();
                    s_handWnd->Show(pt.x, pt.y);
                }
                tyLog("快捷键: 打开手写");
                return;
            }
            if (vk == VK_OEM_1) {               // Ctrl+; 查字
                wchar_t ch = 0;
                if (_selected >= 0 && _selected < (int)_cands.size() && !_cands[_selected].empty())
                    ch = _cands[_selected][0];
                else if (!_pinyin.empty()) ch = L'?';
                if (ch) ShowDictFor(ch);
                tyLog("快捷键: 查字 %lc", ch);
                return;
            }
            if (vk == 'P' && KeyDown(VK_SHIFT)) {  // Ctrl+Shift+P 设置
                if (s_setWnd) s_setWnd->Show(pt.x, pt.y);
                tyLog("快捷键: 打开设置");
                return;
            }
        }
        // v43：Shift 动作已移到 OnKeyUp（单独按才生效），这样 Shift+=（+ 号）能正常翻页
        if (vk == VK_SHIFT) return;
        if (IsModifierKey(vk)) return;
        if (IsCtrlAltWinDown()) return;
        // 小键盘归一化：0x60-0x6F 与字母 a-o 重叠，必须先转成实际字符
        char npChar = NumpadChar(vk);
        if (npChar) {
            if (npChar >= '0' && npChar <= '9') vk = (WPARAM)npChar;  // 数字重写，复用现有数字分支
            else {
                // 小键盘运算符 +-*/.：仅 UV 金额/公式模式并入 tag，否则放行
                bool uv = !_pinyin.empty() && (_pinyin[0] == 'v' || _pinyin[0] == 'u');
                if (uv) {
                    if (_pinyin.size() < 32) _pinyin.push_back(npChar);
                    RefreshCandidates(pic);
                    tyLog("UV 小键盘 += [%c] -> [%s]", npChar, _pinyin.c_str());
                }
                return;
            }
        }
        if (!_pinyin.empty()) tyLog("按键 vk=0x%02lX 组字=[%s]", (unsigned long)vk, _pinyin.c_str());
        char ch = 0;
        if (vk >= 'A' && vk <= 'Z') ch = (char)(vk - 'A' + 'a');   // 虚拟键码字母只有大写段

        // UV 模式 tag 累积：照旧版——
        //   字母键：一律并入 tag（U 笔画 hspnz / V 符号分类 vfh / uu 分类），绝不落进拼音引擎
        //   数字键：仅 v 且 tag 尚未出现字母（金额模式 v123）时并入；否则数字用于选候选
        //   符号键（. : + - * / ( ) 等）：并入 tag（v12.34 / v8:8 / v1+2）
        bool uv = !_pinyin.empty() && (_pinyin[0] == 'v' || _pinyin[0] == 'u');
        if (uv) {
            bool isDigit = (vk >= '0' && vk <= '9');
            bool tagHasLetter = false;
            for (size_t i = 1; i < _pinyin.size(); ++i) {
                char t = _pinyin[i];
                if ((t >= 'a' && t <= 'z') || (t >= 'A' && t <= 'Z')) { tagHasLetter = true; break; }
            }
            bool moneyLike = (_pinyin[0] == 'v') && !tagHasLetter;
            // 微软行为：v+数字金额模式，候选标签用 a-i，字母键选候选（数字键被金额占用）
            if (moneyLike && ch >= 'a' && ch <= 'i') {
                int idx = ch - 'a';
                if (idx < (int)_cands.size()) CommitCandidate(pic, idx);
                // v51：超出候选范围直接忽略，不能落到下面把字母塞进 tag（v123a 变非法、候选清空）
                return;
            }
            char c = 0;
            if (ch >= 'a' && ch <= 'z') c = ch;                       // 字母：UV 模式一律累积
            else if (!isDigit || moneyLike) c = ShiftAwareChar(vk);   // 数字/OEM：金额模式或符号时累积
            if (c) {
                if (_pinyin.size() < 32) _pinyin.push_back(c);
                RefreshCandidates(pic);
                tyLog("UV tag += [%c] -> [%s] 候选=%zu", c, _pinyin.c_str(), _allCands.size());
                return;
            }
        }
        if (ch >= 'a' && ch <= 'z') {
            if (_pinyin.empty()) ResetSegHabit();   // v57：新起一轮组字，清掉上一轮可能残留的累计
            ClearCaretState();   // v34：拼音串变了，逐字选字状态作废
            if (_pinyin.size() < 32) _pinyin.push_back(ch);
            RefreshCandidates(pic);
            tyLog("拼音=[%s] 候选=%zu 首=[%ls]", _pinyin.c_str(), _cands.size(),
                  _cands.empty() ? L"" : _cands[0].c_str());
            return;
        }
        // v53：撇号 ' 作拼音音节分隔符（xi'an → 西安；fang'an 之类可用于手动指定边界）
        // 只在组字中、中文模式、非 U/V 模式下生效；空组字仍走下面标点分支输出引号
        if (vk == 0xDE && !ShiftDown() && EffectiveChineseMode() &&
            !_pinyin.empty() && _pinyin[0] != 'v' && _pinyin[0] != 'u') {
            if (_pinyin.back() != '\'' && _pinyin.size() < 32) {
                _pinyin.push_back('\'');
                ClearCaretState();
                RefreshCandidates(pic);
                tyLog("音节分隔 ' -> [%s] 候选=%zu 首=[%ls]", _pinyin.c_str(), _cands.size(),
                      _cands.empty() ? L"" : _cands[0].c_str());
            }
            return;
        }
        if (vk == VK_BACK) {
            // v40：逐字选字中 Backspace = 回退一个音节重选（不再删拼音）
            if (_caretSyl >= 0) {
                if (_caretSyl > 0) {
                    _locked[_caretSyl - 1] = L'\0';
                    --_caretSyl;
                    RefreshCaretCandidates();
                } else {
                    _caretSyl = -1;
                    _locked.assign(_locked.size(), L'\0');
                    RefreshCandidates(pic);
                }
                return;
            }
            ClearCaretState();
            if (!_pinyin.empty()) _pinyin.pop_back();
            if (_pinyin.empty()) { CancelComposition(pic); return; }
            RefreshCandidates(pic);
            return;
        }
        if (vk == VK_ESCAPE) { CancelComposition(pic); return; }
        // 翻页：- 上页 / = 下页 / PageUp PageDown
        if (vk == 0xBD || vk == VK_PRIOR || vk == 0xBB || vk == VK_NEXT) {
            if (_allCands.size() <= 9) return;
            int dir = (vk == 0xBB || vk == VK_NEXT) ? 1 : -1;
            int pages = ((int)_allCands.size() + 8) / 9;
            _page = (_page + dir + pages) % pages;
            SlicePage();
            ShowCandidates();
            tyLog("翻页 page=%d/%d", _page + 1, pages);
            return;
        }
        if (!ShiftDown() && vk >= '1' && vk <= '9') {
            int idx = vk - '1';
            if (idx < (int)_cands.size()) { CommitCandidate(pic, idx); return; }
        }
        if (vk == VK_SPACE || vk == VK_RETURN) {
            // v40：逐字选字中 空格/回车 = 用「已锁字 + 剩余音节首选」上屏整句
            if (_caretSyl >= 0) CommitLockedWhole(pic);
            else if (!_cands.empty()) CommitCandidate(pic, _selected);
            // v51：无候选时不能什么都不做——否则空格/回车被吞、用户卡在组合里只能按 Esc
            else CancelComposition(pic);
            return;
        }
        // v34：逐字选字（微软/搜狗方式）——←/→ 在音节间移动光标；
        // 普通拼音模式下不再用来在候选间移动（候选用 ↑/↓ 或数字键选）。
        if (vk == VK_LEFT || vk == VK_RIGHT) {
            if (!_pinyin.empty() && _pinyin[0] != 'v' && _pinyin[0] != 'u') {
                MoveCaretSyllable(pic, vk == VK_RIGHT ? 1 : -1);
                return;
            }
        }
        if (vk == VK_DOWN || vk == VK_RIGHT) {
            if (_cands.empty()) return;
            _selected = (_selected + 1) % (int)_cands.size();
            ShowCandidates();
            return;
        }
        if (vk == VK_UP || vk == VK_LEFT) {
            if (_cands.empty()) return;
            _selected = (_selected - 1 + (int)_cands.size()) % (int)_cands.size();
            ShowCandidates();
            return;
        }
        // 中文标点（空组字直接上屏；组字中先上屏当前候选再跟标点）
        // v51：ImeState::ChinesePunct()=false 时也走这里输出半角原字符（ShouldEat 已一律吞键，
        // 不能直接 return，否则组字中按半角标点会被吞掉没反应/标点插进组合）
        if (EffectiveChineseMode() && IsPunctVk(vk)) {
            std::wstring punct;
            if (!ImeState::ChinesePunct()) {
                char hc = ShiftAwareChar(vk);
                if (!hc) return;
                punct = std::wstring(1, (wchar_t)(unsigned char)hc);
            } else if (vk == 0xDE) {  // 引号成对交替
                _openQuote = !_openQuote;
                punct = _openQuote ? L"“" : L"”";
            } else {
                punct = ChinesePunct(vk);
                if (punct.empty()) {
                    // v51：{ } 等没有全角对应 / 无映射的 Shift+数字 → 原样半角输出（原来直接 return 被吞）
                    char hc = ShiftAwareChar(vk);
                    if (!hc) return;
                    punct = std::wstring(1, (wchar_t)(unsigned char)hc);
                }
            }
            if (!_pinyin.empty() && !_cands.empty() &&
                _selected >= 0 && _selected < (int)_cands.size()) {
                std::wstring word = _cands[_selected];
                tyLog("组字中标点 [%ls]+[%ls]", word.c_str(), punct.c_str());
                CommitText(pic, word + punct);
            } else {
                tyLog("标点上屏 [%ls]", punct.c_str());
                CommitText(pic, punct);
            }
            // v30：标点上屏都已经结束组合，残留拼音状态必须一起清掉；
            // 原先候选为空时走 else 只上屏标点、_pinyin 不清，之后打字会接在旧串后面
            _pinyin.clear(); _allCands.clear(); _cands.clear(); _page = 0; _selected = 0;
            ClearCaretState();
            if (s_candWnd) s_candWnd->Hide();
            return;
        }
    }

    // v34：逐字选字——把锁定的字覆盖到整句候选对应位置并去重
    void ApplyLockedOverrides() {
        if (_locked.empty()) return;
        std::vector<std::wstring> out;
        for (auto& c : _allCands) {
            std::wstring t = c;
            for (size_t i = 0; i < _locked.size() && i < t.size(); ++i)
                if (_locked[i]) t[i] = _locked[i];
            if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
        }
        _allCands.swap(out);
    }

    // v53：去掉拼音串里的音节分隔符 '（引擎只认 a-z，习惯库键也不带 '）
    static std::string StripSep(const std::string& s) {
        std::string r;
        r.reserve(s.size());
        for (char c : s) if (c != '\'') r.push_back(c);
        return r;
    }
    // v53：按候选字数算要从 _pinyin 头部裁掉的长度（raw 坐标，跳过 ' 分隔符并把它一并吞掉）
    size_t PinyinCutFor(size_t chars) const {
        size_t p = 0, i = 0;
        while (p < _pinyin.size() && i < chars) {
            if (_pinyin[p] == '\'') { ++p; continue; }
            size_t len = i < _syls.size() ? _syls[i].size() : 0;
            if (len == 0) break;
            p += len;
            ++i;
        }
        while (p < _pinyin.size() && _pinyin[p] == '\'') ++p;
        return p;
    }
    // v59：多音节候选的拼音裁切长度。若候选本身是「整串拼音（含末尾声母简拼）」的命中词，
    // 说明它已经用掉了末尾简拼字母（如 xiaoxues -> 小学生 中的 s 是「生」的声母），
    // 必须整串裁掉，不能把 s 留在组字区、随后按空格/回车原样吐出。
    // 单字候选（逐字选词）不走这个扩展，保证长句连续选字照常续拼。
    size_t CutForCandidate(const std::wstring& word, size_t chars) const {
        size_t cut = PinyinCutFor(chars);
        if (word.size() > 1 && cut > 0 && cut < _pinyin.size()) {
            std::string full = StripSep(_pinyin);
            auto fullCands = s_engine->GetCandidates(full.c_str(), 60);
            s_udict.ApplyHabit(full, fullCands, false);
            if (std::find(fullCands.begin(), fullCands.end(), word) != fullCands.end())
                cut = _pinyin.size();
        }
        return cut;
    }

    // 确保音节切分：以整句首选候选为提示（字数约束 + 逐字校验歧义）
    void EnsureSyllables() {
        WaitEngineLoaded();   // v52：后台加载未完成时等就绪（已就绪时零开销）
        if (!_syls.empty() && _syls.size() == _locked.size()) return;
        std::wstring hint;
        if (!_allCands.empty()) hint = _allCands[0];
        // v56：贪心兜底切分——从头逐段取最长合法音节；连一个音节都取不到的散字母
        // 单独成一节（1 个字母），保证 _syls 覆盖全串、首字单字与逐字裁切永不失效。
        auto greedySplit = [&](const std::string& raw) {
            std::vector<std::string> out;
            std::string rem;
            for (char c : raw) if (c != '\'') rem.push_back(c);
            while (!rem.empty()) {
                std::string syl = s_engine->FirstSyllable(rem);
                if (syl.empty()) syl = rem.substr(0, 1);
                out.push_back(syl);
                rem.erase(0, syl.size());
            }
            return out;
        };
        if (_pinyin.find('\'') != std::string::npos) {
            // v53：显式分隔符（xi'an）→ 每段各自切分，边界以用户写的为准
            _syls.clear();
            size_t start = 0;
            while (start <= _pinyin.size()) {
                size_t p = _pinyin.find('\'', start);
                if (p == std::string::npos) p = _pinyin.size();
                std::string seg = _pinyin.substr(start, p - start);
                if (!seg.empty()) {
                    auto part = s_engine->SplitSyllables(seg, L"");
                    if (part.empty()) part = greedySplit(seg);
                    _syls.insert(_syls.end(), part.begin(), part.end());
                }
                if (p >= _pinyin.size()) break;
                start = p + 1;
            }
        } else {
            _syls = s_engine->SplitSyllables(_pinyin, hint);
            if (_syls.empty() && !_pinyin.empty()) {
                _syls = greedySplit(_pinyin);
                std::string joined;
                for (auto& s : _syls) { if (!joined.empty()) joined += "|"; joined += s; }
                tyLog("音节切分 DP 失败，贪心兜底 [%s] -> %s", _pinyin.c_str(), joined.c_str());
            }
        }
        _locked.assign(_syls.size(), L'\0');
    }

    // 分段续拼：显示首音节的单字候选（习惯词频提权，保证「你」这类常用首字排第一）
    void RefreshCaretCandidates() {
        WaitEngineLoaded();
        if (_caretSyl < 0 || _caretSyl >= (int)_syls.size()) return;
        auto raw = s_engine->GetCandidates(_syls[_caretSyl].c_str(), 80);
        _allCands.clear();
        for (auto& c : raw) {
            if (c.size() == 1 &&
                std::find(_allCands.begin(), _allCands.end(), c) == _allCands.end())
                _allCands.push_back(c);
            if (_allCands.size() >= 60) break;
        }
        s_udict.ApplyHabit(_syls[_caretSyl], _allCands, false);
        _page = 0;
        SlicePage();
        ShowCandidates();
        tyLog("分段续拼: 首音节=%s 单字候选=%zu", _syls[_caretSyl].c_str(), _allCands.size());
    }

    // v41：分段上屏——选中的字/词立即上屏，从拼音头部裁掉对应音节，剩余拼音继续组字
    void CommitSegmentText(ITfContext* pic, const std::wstring& word, size_t cutLen) {
        if (word.empty()) return;
        if (cutLen == 0 || cutLen >= _pinyin.size()) {
            // 已是最后一段：整串上屏并结束
            if (!_pinyin.empty() && _pinyin[0] != 'v' && _pinyin[0] != 'u') {
                s_udict.AddCount(StripSep(_pinyin), word);
                if (_segSteps >= 1) LearnWholeSentence(word);   // v57：前面分段选的 + 最后这段 = 完整自选句
                else s_udict.NoteCommitted(word);
            } else {
                ResetSegHabit();
            }
            CommitText(pic, ChineseConvert::ForCommit(word));
            _pinyin.clear(); _allCands.clear(); _cands.clear();
            _page = 0; _selected = 0;
            ClearCaretState();
            if (s_candWnd) s_candWnd->Hide();
            return;
        }
        std::string py = _pinyin.substr(0, cutLen);
        if (_segSteps == 0) { _segOrigPy = StripSep(_pinyin); _segText.clear(); }
        _segText += word;
        ++_segSteps;
        s_udict.AddCount(StripSep(py), word);
        s_udict.NoteCommitted(word);
        tyLog("分段续拼 上屏 [%ls] 拼音[%s] 剩余[%s]（累计%d段）",
              word.c_str(), py.c_str(), _pinyin.substr(cutLen).c_str(), _segSteps);
        CommitText(pic, ChineseConvert::ForCommit(word));
        _pinyin.erase(0, cutLen);
        ClearCaretState();
        _segRefreshTick = GetTickCount64();   // v60：标记进入分段续拼窗口
        RefreshCandidates(pic);   // 剩余拼音自动出候选（如「在干什么呀」）
    }

    void CommitSegment(ITfContext* pic, int idx) {
        if (idx < 0 || idx >= (int)_cands.size()) return;
        std::wstring word = _cands[idx];
        size_t chars = _syls.size() < word.size() ? _syls.size() : word.size();
        size_t cut = CutForCandidate(word, chars);
        CommitSegmentText(pic, word, cut);
    }

    // v40：逐字选字完成——已锁字 + 剩余音节的整句首选整体提交
    void CommitLockedWhole(ITfContext* pic) {
        WaitEngineLoaded();
        std::vector<std::wstring> saved = _allCands;
        std::string q = StripSep(_pinyin);
        _allCands = s_engine->GetCandidates(q.c_str(), 54);
        ApplyLockedOverrides();
        std::wstring word = _allCands.empty() ? L"" : _allCands[0];
        _allCands.swap(saved);
        if (word.empty()) { CancelComposition(pic); return; }
        tyLog("逐字选字 整句上屏 [%ls]", word.c_str());
        if (!_pinyin.empty() && _pinyin[0] != 'v' && _pinyin[0] != 'u') {
            s_udict.AddCount(q, word);
            s_udict.NoteCommitted(word);
        }
        CommitText(pic, ChineseConvert::ForCommit(word));
        _pinyin.clear();
        _allCands.clear();
        _cands.clear();
        _page = 0;
        _selected = 0;
        ClearCaretState();
        if (s_candWnd) s_candWnd->Hide();
    }

    // v41：←/→ 切换「分段续拼」模式（显示首字候选，选中即上屏并裁掉首音节）
    void MoveCaretSyllable(ITfContext* pic, int delta) {
        (void)delta;
        if (_pinyin.empty() || !s_engineReady) return;
        if (_pinyin[0] == 'v' || _pinyin[0] == 'u') return;
        EnsureSyllables();
        if (_syls.size() < 2) return;   // 单个音节本身就是选字候选
        if (_caretSyl < 0) {
            _caretSyl = 0;
            RefreshCaretCandidates();
        } else {
            _caretSyl = -1;
            RefreshCandidates(pic);
        }
    }

    void RefreshCandidates(ITfContext* pic) {
        WaitEngineLoaded();   // v52：后台加载未完成时等就绪，避免首键无候选
        if (!_pinyin.empty() && (_pinyin[0] == 'v' || _pinyin[0] == 'u')) {
            RefreshUvCandidates();
        } else {
            // v53：引擎只认 a-z，'_pinyin' 里的分隔符先剥掉查词；习惯库键同样不带分隔符
            std::string q = StripSep(_pinyin);
            _allCands = s_engine->GetCandidates(q.c_str(), 54);
            if (_pinyin.find('\'') != std::string::npos) {
                // 显式分隔符（xi'an）→ 按分隔出的音节数重排，优先同字数的词（西安/西岸排前）
                EnsureSyllables();
                size_t want = _syls.size();
                if (want >= 1 && s_engine->IsCompletePinyin(q)) {
                    std::vector<std::wstring> pref, rest;
                    pref.reserve(_allCands.size());
                    for (auto& c : _allCands) (c.size() == want ? pref : rest).push_back(c);
                    pref.insert(pref.end(), rest.begin(), rest.end());
                    _allCands.swap(pref);
                }
            }
            ApplyLockedOverrides();   // v34：逐字选字锁定的字覆盖到候选对应位置
            // 习惯提权：历史词频 + 时间衰减 + 相邻词联想（上文=上次上屏词）
            // 注意：习惯库按简体键记录，必须在简繁转换之前提权
            // v46：完整音节只做精确习惯匹配；只有尾部未拼完才允许前缀预测
            s_udict.ApplyHabit(q, _allCands, s_udict.LastWord(),
                               !s_engine->IsCompletePinyin(q));
            // v42：微软拼音式分页候选——长句时把「首字/首词 + 剩余拼音候选」融入翻页列表，
            // 这样 -/= 翻页就能选到首字，选中短候选即上屏并裁掉对应拼音、剩余自动续拼。
            // 整句首选仍排第 1 位，不挡在前面。
            // v45：多音节，或「首音节完整 + 尾部未拼完」（如 haix = hai + x）都要融入单字，
            // 否则未拼完时引擎只给前缀词（海鲜/还需要…），第二个字没法单独选。
            if (q.size() >= 2 && q[0] != 'v' && q[0] != 'u') {
                EnsureSyllables();
                bool needSingles = (_syls.size() >= 2) ||
                                   (_syls.size() == 1 && _syls[0].size() < q.size());
                const std::vector<std::wstring>* emojiHits = EmojiPinyin::Lookup(q);
                if (needSingles || emojiHits) {
                    std::vector<std::wstring> seg;
                    // v56：limit 指「本条来源最多取几条」，不能拿 seg.size() 比（否则 seg 满 30 后两音节词永远进不来）
                    auto pushUnique = [&](const std::vector<std::wstring>& src, int limit) {
                        int added = 0;
                        for (int i = 0; i < (int)src.size() && added < limit; ++i) {
                            if (src[i].empty()) continue;
                            if (std::find(seg.begin(), seg.end(), src[i]) == seg.end()) {
                                seg.push_back(src[i]);
                                ++added;
                            }
                        }
                    };
                    // v48：精确拼音命中表情/符号表 → 紧跟整句前 4 条，排在单字之前
                    // （weixiao -> 😀 / ^_^ / 颜文字；jiahao -> +；jianhao -> -）
                    if (emojiHits) {
                        pushUnique(*emojiHits, 8);
                        tyLog("表情符号候选 拼音[%s] 条数=%zu", q.c_str(), emojiHits->size());
                    }
                    // 首音节单字（习惯词频让「你」这类常用首字排最前）
                    if (!_syls.empty()) {
                        auto first = s_engine->GetCandidates(_syls[0].c_str(), 30);
                        s_udict.ApplyHabit(_syls[0], first, false);
                        std::vector<std::wstring> firstSingle;
                        for (auto& c : first)
                            if (c.size() == 1 &&
                                std::find(firstSingle.begin(), firstSingle.end(), c) == firstSingle.end())
                                firstSingle.push_back(c);
                        // v44：首音节全部单字候选都进翻页列表（ni 有 22 个、hai 14 个、xia 19 个），
                        // 不再只取 5 个，避免选单字时翻页找不到想要的字
                        pushUnique(firstSingle, 30);
                        // 首两音节词（如「你在」）
                        if (_syls.size() >= 2) {
                            std::string two = _syls[0] + _syls[1];
                            auto twoC = s_engine->GetCandidates(two.c_str(), 20);
                            s_udict.ApplyHabit(two, twoC, false);
                            pushUnique(twoC, 3);
                        }
                    }
                    // v58：3~4 个完整音节的词组输入（如 sheshidu）优先真实词表词条与前两音节真词，
                    // 符号插第 4 位起，机械「词头+尾字」拼接（设施度/设施独…）压到列表末尾；
                    // 首字单字给前 8 个排在真词之后（仍在第 1 页内，也能直接选）。
                    bool groupWord = s_engine->IsCompletePinyin(q) &&
                                     _syls.size() >= 3 && _syls.size() <= 4;
                    if (groupWord && !seg.empty()) {
                        auto exactWhole = s_engine->GetExactTerms(q.c_str(), 16);
                        std::string twoPy = _syls[0] + _syls[1];
                        auto twoExact = s_engine->GetExactTerms(twoPy.c_str(), 12);
                        s_udict.ApplyHabit(twoPy, twoExact, false);

                        std::vector<std::wstring> merged, stitchTail;
                        auto addOne = [&](std::vector<std::wstring>& dst, const std::wstring& w) {
                            if (!w.empty() && std::find(dst.begin(), dst.end(), w) == dst.end())
                                dst.push_back(w);
                        };
                        if (!_allCands.empty()) addOne(merged, _allCands[0]);
                        for (size_t i = 0; i < exactWhole.size() && i < 2; ++i) addOne(merged, exactWhole[i]);
                        for (size_t i = 0; i < twoExact.size() && i < 2; ++i) addOne(merged, twoExact[i]);
                        // 符号（℃ / °C 等）紧跟在头部真词后：sheshidu 时 ℃ 就在第 4 位
                        if (emojiHits)
                            for (size_t i = 0; i < emojiHits->size() && i < 3; ++i) addOne(merged, (*emojiHits)[i]);
                        for (auto& w : exactWhole) addOne(merged, w);
                        for (auto& w : twoExact) addOne(merged, w);
                        // 首字单字前 8 个（seg 里前 30 个是首字单字，过滤掉 emoji/多字词取 8 个单字）
                        int singleCnt = 0;
                        for (auto& w : seg) {
                            if (w.size() == 1 && !EmojiPinyin::IsSpecial(w)) {
                                addOne(merged, w);
                                if (++singleCnt >= 8) break;
                            }
                        }
                        // 剩余整句候选：把「某二字真词 + 单字尾」的机械拼接（设施度等）单独放最后
                        for (size_t i = 1; i < _allCands.size(); ++i) {
                            const std::wstring& w = _allCands[i];
                            bool isStitch = false;
                            if (w.size() == 3) {
                                std::wstring head2 = w.substr(0, 2);
                                if (std::find(twoExact.begin(), twoExact.end(), head2) != twoExact.end())
                                    isStitch = true;
                            }
                            if (isStitch) addOne(stitchTail, w); else addOne(merged, w);
                        }
                        for (auto& w : stitchTail) addOne(merged, w);
                        _allCands.swap(merged);
                    } else if (!seg.empty()) {
                        // v56：顺序对齐微软拼音截图——第 1~3 位保留整句/词首选，第 4 位起紧跟首音节单字
                        // （首字第 1 个固定在候选第 4 位，数字键 4 直达），其余分段词和整句候选接在后面
                        std::vector<std::wstring> merged;
                        int head = std::min<size_t>(3, _allCands.size());
                        for (int i = 0; i < head; ++i) merged.push_back(_allCands[i]);
                        for (auto& w : seg)
                            if (std::find(merged.begin(), merged.end(), w) == merged.end())
                                merged.push_back(w);
                        for (size_t i = head; i < _allCands.size(); ++i)
                            if (std::find(merged.begin(), merged.end(), _allCands[i]) == merged.end())
                                merged.push_back(_allCands[i]);
                        _allCands.swap(merged);
                    }
                }
            }
            // 繁体模式2：候选也转繁（模式1仅上屏转繁，候选保持简体）
            if (ChineseConvert::Mode() == 2) {
                for (auto& c : _allCands)
                    if (!EmojiPinyin::IsSpecial(c)) c = ChineseConvert::ForCandidate(c);
            }
            _page = 0;
            SlicePage();
        }
        std::wstring wp(_pinyin.begin(), _pinyin.end());
        RequestEdit(pic, _composition ? TyEditSession::OP_SET : TyEditSession::OP_START, wp, true);
        ShowCandidates();
    }

    void SlicePage() {
        const int per = 9;
        int total = (int)_allCands.size();
        int pages = (total + per - 1) / per;
        if (pages <= 0) pages = 1;
        if (_page >= pages) _page = pages - 1;
        if (_page < 0) _page = 0;
        _cands.clear();
        for (int i = _page * per; i < total && i < (_page + 1) * per; ++i)
            _cands.push_back(_allCands[i]);
        _selected = 0;
    }

    // 统一的编辑会话请求：取光标位置
    // v51：会话持有 this 的引用（owner），异步执行期间实例被释放也不会出现悬空指针；
    //      pending 仅作诊断标志（TSF 会按请求顺序执行会话，不能靠丢弃请求来"防竞态"）
    void RequestEdit(ITfContext* pic, TyEditSession::Op op, const std::wstring& text, bool wantCaret) {
        if (!pic) return;
        TyEditSession* session = new (std::nothrow) TyEditSession(
            pic, _clientId, static_cast<ITfCompositionSink*>(this), &_composition,
            op, text, &_pendingEdit, wantCaret ? &_caretPos : nullptr,
            static_cast<ITfTextInputProcessorEx*>(this));
        if (!session) return;
        InterlockedExchange(&_pendingEdit, 1);
        if (wantCaret) _caretValid = true;
        HRESULT hrSession = E_FAIL;
        // v55：必须用 TF_ES_ASYNC（保证同一上下文的编辑会话按请求顺序 FIFO 执行），
        // 不能用 TF_ES_ASYNCDONTCARE（不保证顺序：选字时 OP_COMMIT 与紧随其后的
        // OP_START/OP_SET 在微信/Chromium 里会倒序执行，表现为按数字/空格选不上字、
        // 上屏内容被旧拼音覆盖、候选与组合文本脱节）。ASYNC 同时避免 TF_ES_SYNC 的死锁风险。
        HRESULT hr = pic->RequestEditSession(_clientId, session,
            TF_ES_ASYNC | TF_ES_READWRITE, &hrSession);
        if (FAILED(hr)) InterlockedExchange(&_pendingEdit, 0);
        tyLog("RequestEditSession(op=%d) req=0x%08lX session=0x%08lX",
              (int)op, (unsigned long)hr, (unsigned long)hrSession);
        session->Release();
    }

    void ShowCandidates() {
        if (!s_candWnd) return;
        if (_cands.empty()) { s_candWnd->Hide(); return; }  // 候选清空时必须隐藏，否则残留旧候选
        POINT pt = _caretPos;
        // v51：位置尚未测到（仍为 0,0）时退回鼠标位置，避免候选窗出现在屏幕左上角
        if (!_caretValid || (pt.x == 0 && pt.y == 0)) GetCursorPos(&pt);
        // v44：老板要求不显示候选栏上方提示行
        s_candWnd->Show(_cands, _selected, pt.x, pt.y, IsMoneyMode(), L"");
    }

    // 通用上屏：组合存在则替换组合文本并结束；无组合则瞬时组合插入
    void CommitText(ITfContext* pic, const std::wstring& text) {
        RequestEdit(pic, TyEditSession::OP_COMMIT, text, false);
    }

    void CommitCandidate(ITfContext* pic, int idx) {
        if (idx < 0 || idx >= (int)_cands.size()) return;
        // v48：表情/颜文字/符号整串直接上屏——不裁拼音续拼、不转繁、不写汉字习惯库
        if (EmojiPinyin::IsSpecial(_cands[idx])) {
            std::wstring sp = _cands[idx];
            ResetSegHabit();   // v57：中途上屏表情不拼进整句
            tyLog("表情符号上屏 [%ls]", sp.c_str());
            CommitText(pic, sp);
            _pinyin.clear(); _allCands.clear(); _cands.clear();
            _page = 0; _selected = 0;
            ClearCaretState();
            if (s_candWnd) s_candWnd->Hide();
            return;
        }
        // v34：逐字选字模式：选中候选 = 把该音节锁定为该字，不整句上屏，
        // 随后回到整句候选（已锁定位置被覆盖），可继续 ←/→ 改别的字或直接选整句。
        if (_caretSyl >= 0 && _caretSyl < (int)_locked.size() && !_cands[idx].empty()) {
            // v41：微软拼音式分段上屏——选中即上屏，剩余拼音继续组字
            CommitSegment(pic, idx);
            return;
        }
        std::wstring word = _cands[idx];
        tyLog("上屏候选 [%ls]", word.c_str());
        if (!_pinyin.empty() && _pinyin[0] != 'v' && _pinyin[0] != 'u') {
            // v42：选中的是短于整串拼音的首字/首词（如选「你」）→ 只上屏这一段，
            // 裁掉对应拼音，剩余拼音自动继续组字（微软拼音式连续选字）
            EnsureSyllables();
            size_t chars = _syls.size() < word.size() ? _syls.size() : word.size();
            size_t cut = CutForCandidate(word, chars);
            if (chars == word.size() && cut > 0 && cut < _pinyin.size()) {
                CommitSegmentText(pic, word, cut);
                return;
            }
            s_udict.AddCount(StripSep(_pinyin), word);   // 记词频 + 最后使用时间
            if (_segSteps >= 1) LearnWholeSentence(word);   // v57：逐字选前几段 + 剩余一次选词 = 也记整句
            else s_udict.NoteCommitted(word);        // 训练相邻词联想（上文->当前词）
        } else {
            ResetSegHabit();
        }
        // 繁体模式：上屏转繁（繁转繁幂等，模式2候选已繁不受影响）
        CommitText(pic, ChineseConvert::ForCommit(word));
        _pinyin.clear();
        _allCands.clear();
        _cands.clear();
        _page = 0;
        _selected = 0;
        _segRefreshTick = 0;
        ClearCaretState();
        if (s_candWnd) s_candWnd->Hide();
    }

    void CancelComposition(ITfContext* pic) {
        if (_composition && pic) {
            RequestEdit(pic, TyEditSession::OP_COMMIT, L"", false);
        }
        _segRefreshTick = 0;
        ResetSegHabit();   // v57：未完成的组字取消，不记半截整句
        _pinyin.clear();
        _allCands.clear();
        _cands.clear();
        _page = 0;
        _selected = 0;
        ClearCaretState();
        if (s_candWnd) s_candWnd->Hide();
    }
};

PinyinEngine* TextService::s_engine = nullptr;
volatile LONG TextService::s_engineReady = 0;
HANDLE TextService::s_engineDone = nullptr;
bool TextService::s_shellInit = false;
UvMode* TextService::s_uv = nullptr;
UserDict TextService::s_udict;
CandidateWindow* TextService::s_candWnd = nullptr;
ZihuiDict TextService::s_zihui;
HandwriteWindow* TextService::s_handWnd = nullptr;
SettingsWindow* TextService::s_setWnd = nullptr;
DictionaryWindow* TextService::s_dictWnd = nullptr;
StatusBar* TextService::s_statusBar = nullptr;
volatile LONG TextService::s_activeCount = 0;
EmojiPanel* TextService::s_emojiWnd = nullptr;
TextService* TextService::s_lastSvc = nullptr;
ITfContext* TextService::s_lastCtx = nullptr;

// ==================== ClassFactory ====================
class ClassFactory : public IClassFactory {
public:
    ClassFactory() : _ref(1) { DllAddRef(); }
    virtual ~ClassFactory() { DllRelease(); }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG v = InterlockedDecrement(&_ref);
        if (v == 0) delete this;
        return (ULONG)v;
    }
    STDMETHODIMP CreateInstance(IUnknown* pOuter, REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (pOuter) return CLASS_E_NOAGGREGATION;
        TextService* svc = new (std::nothrow) TextService();
        if (!svc) return E_OUTOFMEMORY;
        HRESULT hr = svc->QueryInterface(riid, ppv);
        svc->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) DllAddRef(); else DllRelease();
        return S_OK;
    }
private:
    LONG _ref;
};

// ==================== 注册表辅助 ====================
static HRESULT SetRegStr(HKEY root, const wchar_t* path, const wchar_t* name, const wchar_t* val) {
    HKEY k = nullptr;
    LONG e = RegCreateKeyExW(root, path, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr);
    if (e != ERROR_SUCCESS) return HRESULT_FROM_WIN32(e);
    e = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val, (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return HRESULT_FROM_WIN32(e);
}

static HRESULT RegisterAll() {
    tyLog("RegisterAll begin");
    wchar_t clsidStr[64], profStr[64];
    GuidToStr(CLSID_TongyuNativeTest, clsidStr, 64);
    GuidToStr(GUID_Profile_TongyuNativeTest, profStr, 64);
    wchar_t modulePath[MAX_PATH] = {};
    GetModuleFileNameW(g_module, modulePath, MAX_PATH);

    wchar_t key[512];
    swprintf(key, 512, L"CLSID\\%ls", clsidStr);
    SetRegStr(HKEY_CLASSES_ROOT, key, nullptr, TONGYU_DISPLAY_NAME);
    swprintf(key, 512, L"CLSID\\%ls\\InprocServer32", clsidStr);
    SetRegStr(HKEY_CLASSES_ROOT, key, nullptr, modulePath);
    SetRegStr(HKEY_CLASSES_ROOT, key, L"ThreadingModel", L"Apartment");

    ITfCategoryMgr* catMgr = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TF_CategoryMgr_LOCAL, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_ITfCategoryMgr_LOCAL, (void**)&catMgr);
    if (SUCCEEDED(hr)) {
        const GUID cats[] = {
            GUID_TFCAT_TIP_KEYBOARD_LOCAL,
            GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER_LOCAL,
            GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT_LOCAL,
            GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT_LOCAL,
            GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT_LOCAL,
            GUID_TIPCAP_UIELEMENTENABLED_LOCAL,
            GUID_TFCAT_TIPCAP_COMLESS_LOCAL,
        };
        for (const auto& c : cats)
            catMgr->RegisterCategory(CLSID_TongyuNativeTest, c, CLSID_TongyuNativeTest);
        catMgr->Release();
    }

    ITfInputProcessorProfiles* profiles = nullptr;
    hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles_LOCAL, nullptr, CLSCTX_INPROC_SERVER,
                          IID_ITfInputProcessorProfiles_LOCAL, (void**)&profiles);
    if (SUCCEEDED(hr)) {
        profiles->Register(CLSID_TongyuNativeTest);
        profiles->RemoveLanguageProfile(CLSID_TongyuNativeTest, TONGYU_LANGID, GUID_Profile_TongyuNativeTest);
        profiles->AddLanguageProfile(CLSID_TongyuNativeTest, TONGYU_LANGID, GUID_Profile_TongyuNativeTest,
                                     TONGYU_DISPLAY_NAME, (ULONG)wcslen(TONGYU_DISPLAY_NAME), modulePath, (ULONG)wcslen(modulePath), 0);
        profiles->EnableLanguageProfile(CLSID_TongyuNativeTest, TONGYU_LANGID, GUID_Profile_TongyuNativeTest, TRUE);
        profiles->EnableLanguageProfileByDefault(CLSID_TongyuNativeTest, TONGYU_LANGID, GUID_Profile_TongyuNativeTest, TRUE);
        profiles->Release();
    }
    tyLog("RegisterAll done");
    return S_OK;
}

static HRESULT UnregisterAll() {
    ITfInputProcessorProfiles* profiles = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles_LOCAL, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITfInputProcessorProfiles_LOCAL, (void**)&profiles))) {
        profiles->RemoveLanguageProfile(CLSID_TongyuNativeTest, TONGYU_LANGID, GUID_Profile_TongyuNativeTest);
        profiles->Unregister(CLSID_TongyuNativeTest);
        profiles->Release();
    }
    wchar_t clsidStr[64];
    GuidToStr(CLSID_TongyuNativeTest, clsidStr, 64);
    wchar_t key[128];
    swprintf(key, 128, L"CLSID\\%ls", clsidStr);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, key);
    return S_OK;
}

BOOL APIENTRY DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = h;
        DisableThreadLibraryCalls(h);
        InitializeCriticalSection(&g_cs);
    } else if (reason == DLL_PROCESS_DETACH) {
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    tyLog("DllGetClassObject called");
    if (!IsEqualCLSID(rclsid, CLSID_TongyuNativeTest)) return CLASS_E_CLASSNOTAVAILABLE;
    ClassFactory* f = new (std::nothrow) ClassFactory();
    if (!f) return E_OUTOFMEMORY;
    HRESULT hr = f->QueryInterface(riid, ppv);
    f->Release();
    return hr;
}

STDAPI DllCanUnloadNow() { return g_dllRef.load() == 0 ? S_OK : S_FALSE; }
STDAPI DllRegisterServer() { CoInitialize(nullptr); HRESULT hr = RegisterAll(); CoUninitialize(); return hr; }
STDAPI DllUnregisterServer() { CoInitialize(nullptr); HRESULT hr = UnregisterAll(); CoUninitialize(); return hr; }
