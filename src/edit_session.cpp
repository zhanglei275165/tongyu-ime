#include "edit_session.h"
#include "log.h"

TyEditSession::TyEditSession(ITfContext* ctx, TfClientId cid, ITfCompositionSink* sink,
                             ITfComposition** comp, Op op, const std::wstring& text,
                             volatile LONG* pending, POINT* caretOut, IUnknown* owner)
    : ctx_(ctx), cid_(cid), sink_(sink), comp_(comp), op_(op), text_(text),
      pending_(pending), caretOut_(caretOut), owner_(owner) {
    if (ctx_) ctx_->AddRef();
    if (owner_) owner_->AddRef();
}
TyEditSession::~TyEditSession() {
    if (owner_) owner_->Release();
    if (ctx_) ctx_->Release();
}

// v51：取组合范围在屏幕上的位置（光标跟随定位）
void TyEditSession::CaptureCaret(TfEditCookie ec) {
    if (!caretOut_ || !comp_ || !*comp_) return;
    ITfRange* pr = nullptr;
    if (SUCCEEDED((*comp_)->GetRange(&pr)) && pr) {
        ITfContextView* view = nullptr;
        if (SUCCEEDED(ctx_->GetActiveView(&view)) && view) {
            RECT rc = {};
            BOOL clipped = FALSE;
            if (SUCCEEDED(view->GetTextExt(ec, pr, &rc, &clipped))) {
                caretOut_->x = rc.left;
                caretOut_->y = rc.bottom;
            }
            view->Release();
        }
        pr->Release();
    }
}

STDMETHODIMP TyEditSession::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditSession)) {
        *ppv = static_cast<ITfEditSession*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}
STDMETHODIMP_(ULONG) TyEditSession::AddRef() { return (ULONG)InterlockedIncrement(&ref_); }
STDMETHODIMP_(ULONG) TyEditSession::Release() {
    LONG v = InterlockedDecrement(&ref_);
    if (v == 0) delete this;
    return (ULONG)v;
}

static void SetCaretToEnd(ITfContext* ctx, TfEditCookie ec, ITfRange* range) {
    TF_SELECTION sel = {};
    sel.range = range;
    sel.style.ase = TF_AE_END;
    sel.style.fInterimChar = FALSE;
    ctx->SetSelection(ec, 1, &sel);
}

STDMETHODIMP TyEditSession::DoEditSession(TfEditCookie ec) {
    if (pending_) InterlockedExchange(pending_, 0);
    if (!ctx_) return E_FAIL;

    // COMMIT：写入候选/标点文本并结束组合；无组合时创建瞬时组合（Chromium 只认组合内写入）
    if (op_ == OP_COMMIT) {
        EnsureComposition(ec);
        if (comp_ && *comp_) {
            ITfRange* range = nullptr;
            HRESULT hr = (*comp_)->GetRange(&range);
            ITfRange* after = nullptr;
            if (SUCCEEDED(hr) && range) {
                HRESULT hrSet = range->SetText(ec, 0, text_.c_str(), (LONG)text_.size());
                if (FAILED(hrSet)) tyLog("OP_COMMIT SetText failed hr=0x%08lX", (unsigned long)hrSet);
                // v50：上屏后的光标落点用「写入后的组合范围」折叠到末尾。
                // 原先用 InsertTextAtSelection(TF_IAS_QUERYONLY) 再 Collapse(END)，
                // 在 Word 里查询到的插入点在刚写入的文字之前，导致每次上屏光标被拉回一格、
                // 打字时文字总是插到前面（"光标往前面跑"）。
                // 注意必须在 EndComposition 之前取好范围，结束后应用会释放组合。
                if (SUCCEEDED((*comp_)->GetRange(&after)) && after)
                    after->Collapse(ec, TF_ANCHOR_END);
                range->Release();
            }
            (*comp_)->EndComposition(ec);
            (*comp_)->Release();
            *comp_ = nullptr;
            tyLog("OP_COMMIT 完成 len=%zu", text_.size());
            if (after) {
                TF_SELECTION sel = {};
                sel.range = after;
                sel.style.ase = TF_AE_END;
                sel.style.fInterimChar = FALSE;
                ctx_->SetSelection(ec, 1, &sel);
                after->Release();
            }
        }
        return S_OK;
    }

    // START / SET：确保有组合，写入拼音文本
    EnsureComposition(ec);
    if (comp_ && *comp_) {
        ITfRange* range = nullptr;
        HRESULT hr = (*comp_)->GetRange(&range);
        if (SUCCEEDED(hr) && range) {
            range->SetText(ec, 0, text_.c_str(), (LONG)text_.size());
            // v50：SetText 后重新取组合范围再折叠到末尾——避免范围未随文本扩展时
            // 光标被定位到拼音前面（Word 里会表现为光标往前面跑）
            ITfRange* endR = nullptr;
            if (SUCCEEDED((*comp_)->GetRange(&endR)) && endR) {
                SetCaretToEnd(ctx_, ec, endR);
                endR->Release();
            } else {
                SetCaretToEnd(ctx_, ec, range);
            }
            range->Release();
        }
    }
    // v51：取位置放到 EnsureComposition 之后——OP_START 时组合是刚创建的，
    // 原先把取位置放在最前面，*comp_ 还是空，第一键永远拿不到位置（候选窗跑到屏幕左上角）
    CaptureCaret(ec);
    return S_OK;
}

bool TyEditSession::EnsureComposition(TfEditCookie ec) {
    if (comp_ && *comp_) return true;
    ITfInsertAtSelection* insert = nullptr;
    HRESULT hr = ctx_->QueryInterface(IID_ITfInsertAtSelection, (void**)&insert);
    if (FAILED(hr) || !insert) return false;
    ITfRange* insertionRange = nullptr;
    hr = insert->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &insertionRange);
    insert->Release();
    if (FAILED(hr) || !insertionRange) return false;

    ITfContextComposition* cc = nullptr;
    hr = ctx_->QueryInterface(IID_ITfContextComposition, (void**)&cc);
    if (SUCCEEDED(hr) && cc) {
        hr = cc->StartComposition(ec, insertionRange, sink_, comp_);
        cc->Release();
    }
    insertionRange->Release();
    if (FAILED(hr) || !comp_ || !*comp_) {
        tyLog("StartComposition failed hr=0x%08lX", (unsigned long)hr);
        return false;
    }
    tyLog("StartComposition OK");
    return true;
}
