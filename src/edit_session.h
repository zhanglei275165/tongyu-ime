#pragma once
#include <windows.h>
#include <msctf.h>
#include <string>

// 组合会话：启动组合 + 设置拼音文本；上屏会话：结束组合 + 写入候选
class TyEditSession : public ITfEditSession {
public:
    enum Op { OP_START, OP_SET, OP_COMMIT };
    TyEditSession(ITfContext* ctx, TfClientId cid, ITfCompositionSink* sink,
                  ITfComposition** comp, Op op, const std::wstring& text,
                  volatile LONG* pending = nullptr, POINT* caretOut = nullptr,
                  IUnknown* owner = nullptr);
    virtual ~TyEditSession();

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;
    STDMETHODIMP DoEditSession(TfEditCookie ec) override;

private:
    bool EnsureComposition(TfEditCookie ec);
    void CaptureCaret(TfEditCookie ec);
    LONG ref_ = 1;
    ITfContext* ctx_ = nullptr;
    TfClientId cid_ = TF_CLIENTID_NULL;
    ITfCompositionSink* sink_ = nullptr;
    ITfComposition** comp_ = nullptr;
    Op op_;
    std::wstring text_;
    volatile LONG* pending_ = nullptr;
    POINT* caretOut_ = nullptr;
    IUnknown* owner_ = nullptr;   // v51：会话期间持有 TextService 引用，防止 owner 先被释放导致悬空指针
};
