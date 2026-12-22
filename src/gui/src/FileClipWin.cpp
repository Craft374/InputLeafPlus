/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "FileClip.h"

#include <QCoreApplication>
#include <QThread>

#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <shldisp.h>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <vector>

using namespace fileclip;

namespace {

// Literals, not CFSTR_*: those are TEXT() and turn narrow without UNICODE.
CLIPFORMAT fmtDescriptor() { static const UINT f = RegisterClipboardFormatW(L"FileGroupDescriptorW"); return static_cast<CLIPFORMAT>(f); }
CLIPFORMAT fmtContents()   { static const UINT f = RegisterClipboardFormatW(L"FileContents"); return static_cast<CLIPFORMAT>(f); }
CLIPFORMAT fmtEffect()     { static const UINT f = RegisterClipboardFormatW(L"Preferred DropEffect"); return static_cast<CLIPFORMAT>(f); }
CLIPFORMAT fmtOwned()      { static const UINT f = RegisterClipboardFormatW(L"InputLeapOwnership"); return static_cast<CLIPFORMAT>(f); }
CLIPFORMAT fmtRemote()     { static const UINT f = RegisterClipboardFormatW(L"InputLeafPlusFiles"); return static_cast<CLIPFORMAT>(f); }
CLIPFORMAT fmtNoHistory()  { static const UINT f = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"); return static_cast<CLIPFORMAT>(f); }

FILETIME fileTime(qint64 msSinceEpoch)
{
    const quint64 t = static_cast<quint64>(msSinceEpoch + 11644473600000LL) * 10000;
    FILETIME f;
    f.dwLowDateTime = static_cast<DWORD>(t & 0xffffffffu);
    f.dwHighDateTime = static_cast<DWORD>(t >> 32);
    return f;
}

std::vector<std::wstring> windowsPaths(const Offer& offer)
{
    std::vector<std::wstring> out;
    for (const QString& path : relativePaths(offer.remote.listing().entries, true)) out.push_back(QString(path).replace('/', '\\').toStdWString());
    return out;
}

class RemoteStream final : public IStream {
public:
    RemoteStream(OfferPtr offer, int index)
        : offer_(std::move(offer)), index_(index) {}

    STDMETHODIMP QueryInterface(REFIID iid, void** out) override
    {
        if (!out) return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(ISequentialStream) || iid == __uuidof(IStream)) {
            *out = static_cast<IStream*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override { const ULONG n = --refs_; if (!n) delete this; return n; }

    STDMETHODIMP Read(void* out, ULONG cb, ULONG* got) override
    {
        if (got) *got = 0;
        if (!out) return STG_E_INVALIDPOINTER;
        ULONG done = 0;
        while (done < cb && pos_ < size()) {
            if (pos_ < pieceAt_ || pos_ >= pieceAt_ + piece_.size()) {
                pieceAt_ = pos_ - pos_ % kChunk;
                QString why;
                if (!offer_->remote.piece(index_, pieceAt_, &piece_, &why)) {
                    piece_.clear();
                    offer_->pasting = true;
                    if (offer_->notice && !why.isEmpty()) offer_->notice(why);
                    return HRESULT_FROM_WIN32(ERROR_NETNAME_DELETED);   // never a short S_OK: that would look like a finished file
                }
            }
            const ULONG step = static_cast<ULONG>(std::min<qint64>(cb - done, pieceAt_ + piece_.size() - pos_));
            std::memcpy(static_cast<char*>(out) + done, piece_.constData() + (pos_ - pieceAt_), step);
            pos_ += step;
            done += step;
        }
        if (got) *got = done;
        return done == cb ? S_OK : S_FALSE;
    }
    STDMETHODIMP Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* now) override
    {
        const qint64 base = origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? pos_ : origin == STREAM_SEEK_END ? size() : -1;
        if (base < 0) return STG_E_INVALIDFUNCTION;
        const qint64 to = base + move.QuadPart;
        if (to < 0 || to > size()) return STG_E_INVALIDFUNCTION;
        pos_ = to;
        if (now) now->QuadPart = static_cast<ULONGLONG>(pos_);
        return S_OK;
    }
    STDMETHODIMP Stat(STATSTG* st, DWORD) override
    {
        if (!st) return STG_E_INVALIDPOINTER;
        std::memset(st, 0, sizeof(*st));                // pwcsName stays null; the name is in the descriptor
        st->type = STGTY_STREAM;
        st->cbSize.QuadPart = static_cast<ULONGLONG>(size());
        st->mtime = fileTime(entry().mtime);
        st->grfMode = STGM_READ;
        return S_OK;
    }
    STDMETHODIMP Write(const void*, ULONG, ULONG*) override { return STG_E_ACCESSDENIED; }
    STDMETHODIMP SetSize(ULARGE_INTEGER) override { return STG_E_ACCESSDENIED; }
    STDMETHODIMP CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    STDMETHODIMP Commit(DWORD) override { return S_OK; }
    STDMETHODIMP Revert() override { return E_NOTIMPL; }
    STDMETHODIMP LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }
    STDMETHODIMP UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }
    STDMETHODIMP Clone(IStream**) override { return E_NOTIMPL; }

private:
    const Entry& entry() const { return offer_->remote.listing().entries[index_]; }
    qint64 size() const { return entry().size; }
    std::atomic<ULONG> refs_{1};
    const OfferPtr offer_;
    const int index_;
    qint64 pos_ = 0, pieceAt_ = 0;
    QByteArray piece_;
};

class RemoteFilesObject final : public IDataObject, public IDataObjectAsyncCapability {
public:
    explicit RemoteFilesObject(OfferPtr offer) : offer_(std::move(offer)), paths_(windowsPaths(*offer_)) {}

    STDMETHODIMP QueryInterface(REFIID iid, void** out) override
    {
        if (!out) return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDataObject))
            *out = static_cast<IDataObject*>(this);
        else if (iid == __uuidof(IDataObjectAsyncCapability))
            *out = static_cast<IDataObjectAsyncCapability*>(this);
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override { const ULONG n = --refs_; if (!n) delete this; return n; }

    STDMETHODIMP QueryGetData(FORMATETC* f) override
    {
        if (!f) return E_INVALIDARG;
        for (const FORMATETC& have : formats())
            if (have.cfFormat == f->cfFormat)
                return !(have.tymed & f->tymed) ? DV_E_TYMED : f->dwAspect != DVASPECT_CONTENT ? DV_E_DVASPECT : S_OK;
        return DV_E_FORMATETC;
    }
    STDMETHODIMP GetData(FORMATETC* f, STGMEDIUM* m) override
    {
        if (!f || !m) return E_INVALIDARG;
        std::memset(m, 0, sizeof(*m));
        const HRESULT hr = QueryGetData(f);
        if (hr != S_OK) return hr;
        if (f->cfFormat == fmtContents()) {
            const auto& entries = offer_->remote.listing().entries;
            if (f->lindex < 0 || f->lindex >= entries.size() || entries[f->lindex].size < 0) return DV_E_LINDEX;
            m->tymed = TYMED_ISTREAM;
            m->pstm = new RemoteStream(offer_, static_cast<int>(f->lindex));
            return S_OK;
        }
        if (f->cfFormat == fmtDescriptor()) return descriptor(m);
        if (f->cfFormat == fmtRemote()) return bytes(m, offer_->marker.toLatin1() + '\0');
        const DWORD value = f->cfFormat == fmtEffect() ? DROPEFFECT_COPY : 1;     // never "move": the other PC keeps its files
        return bytes(m, QByteArray(reinterpret_cast<const char*>(&value), sizeof value));
    }
    STDMETHODIMP EnumFormatEtc(DWORD dir, IEnumFORMATETC** out) override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        const std::vector<FORMATETC> f = formats();
        return dir == DATADIR_GET ? SHCreateStdEnumFmtEtc(static_cast<UINT>(f.size()), f.data(), out) : E_NOTIMPL;
    }
    STDMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    STDMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override { if (out) out->ptd = nullptr; return E_NOTIMPL; }
    STDMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

    STDMETHODIMP SetAsyncMode(BOOL) override { return S_OK; }
    STDMETHODIMP GetAsyncMode(BOOL* on) override { if (!on) return E_POINTER; *on = VARIANT_TRUE; return S_OK; }
    STDMETHODIMP StartOperation(IBindCtx*) override { inOp_ = true; return S_OK; }
    STDMETHODIMP InOperation(BOOL* on) override { if (!on) return E_POINTER; *on = inOp_ ? VARIANT_TRUE : VARIANT_FALSE; return S_OK; }
    STDMETHODIMP EndOperation(HRESULT, IBindCtx*, DWORD) override { inOp_ = false; return S_OK; }

private:
    static std::vector<FORMATETC> formats()
    {
        const auto f = [](CLIPFORMAT cf, DWORD tymed) { FORMATETC e{cf, nullptr, DVASPECT_CONTENT, -1, tymed}; return e; };
        return {f(fmtDescriptor(), TYMED_HGLOBAL), f(fmtContents(), TYMED_ISTREAM), f(fmtEffect(), TYMED_HGLOBAL),
                f(fmtOwned(), TYMED_HGLOBAL), f(fmtRemote(), TYMED_HGLOBAL), f(fmtNoHistory(), TYMED_HGLOBAL)};
    }
    static HRESULT bytes(STGMEDIUM* m, const QByteArray& data)
    {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(data.size()));
        if (!h) return E_OUTOFMEMORY;
        std::memcpy(GlobalLock(h), data.constData(), static_cast<size_t>(data.size()));
        GlobalUnlock(h);
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = h;
        return S_OK;
    }
    HRESULT descriptor(STGMEDIUM* m) const              // from memory only, never the network
    {
        const auto& entries = offer_->remote.listing().entries;
        const size_t n = static_cast<size_t>(entries.size());
        HGLOBAL h = GlobalAlloc(GHND, sizeof(UINT) + n * sizeof(FILEDESCRIPTORW));
        if (!h) return E_OUTOFMEMORY;
        auto* g = static_cast<FILEGROUPDESCRIPTORW*>(GlobalLock(h));
        g->cItems = static_cast<UINT>(n);
        for (size_t i = 0; i < n; ++i) {
            const Entry& e = entries[static_cast<qsizetype>(i)];
            const bool dir = e.size < 0;
            FILEDESCRIPTORW& d = g->fgd[i];
            d.dwFlags = FD_ATTRIBUTES | FD_WRITESTIME | FD_PROGRESSUI | FD_UNICODE | (dir ? 0 : FD_FILESIZE);
            d.dwFileAttributes = dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            d.ftLastWriteTime = fileTime(e.mtime);
            const quint64 size = dir ? 0 : static_cast<quint64>(e.size);
            d.nFileSizeHigh = static_cast<DWORD>(size >> 32);
            d.nFileSizeLow = static_cast<DWORD>(size & 0xffffffffu);
            paths_[i].copy(d.cFileName, MAX_PATH - 1);      // GHND zeroed the terminator; present() checked the length
        }
        GlobalUnlock(h);
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = h;
        return S_OK;
    }

    std::atomic<ULONG> refs_{1};
    std::atomic<bool> inOp_{false};
    const OfferPtr offer_;
    const std::vector<std::wstring> paths_;
};

// Clipboard and Explorer's reads live here: a slow network must stop neither the app nor, through EmptyClipboard, the core.
class OleThread : public QObject {
public:
    OleThread()
    {
        moveToThread(&thread_);
        thread_.start();
        QMetaObject::invokeMethod(this, [] { OleInitialize(nullptr); });
    }
    void place(const OfferPtr& offer)
    {
        if (GetClipboardSequenceNumber() != offer->stamp) return;       // something newer is there: leave it alone
        if (offer != offer_) {
            if (object_) object_->Release();                            // a paste in progress keeps its own reference
            object_ = new RemoteFilesObject(offer);
            offer_ = offer;
        }
        HRESULT hr = CLIPBRD_E_CANT_OPEN;
        for (int i = 0; i < 10 && hr == CLIPBRD_E_CANT_OPEN; ++i) {
            if (i) Sleep(20);
            hr = OleSetClipboard(object_);
        }
        offer->stamp = GetClipboardSequenceNumber();
    }
    void finish()
    {
        QMetaObject::invokeMethod(this, [this] {
            if (object_ && OleIsCurrentClipboard(object_) == S_OK) OleSetClipboard(nullptr);    // never OleFlushClipboard: it would download everything
            if (object_) object_->Release();
            object_ = nullptr;
            offer_.reset();
            OleUninitialize();
        }, Qt::BlockingQueuedConnection);
        thread_.quit();
        thread_.wait();
    }
private:
    QThread thread_;
    RemoteFilesObject* object_ = nullptr;
    OfferPtr offer_;
};
OleThread* ole_ = nullptr;      // GUI thread creates it with the first publish()

bool localFiles()               // same rule as MSWindowsClipboard::has_local_files() in the core
{
    static const UINT html = RegisterClipboardFormatW(L"HTML Format");
    return IsClipboardFormatAvailable(CF_HDROP) && !IsClipboardFormatAvailable(fmtRemote())
        && !IsClipboardFormatAvailable(CF_UNICODETEXT) && !IsClipboardFormatAvailable(CF_DIB) && !IsClipboardFormatAvailable(html);
}

bool openClipboard()
{
    for (int i = 0; i < 10; ++i) {
        if (OpenClipboard(nullptr)) return true;
        Sleep(20);
    }
    return false;
}

} // namespace

namespace fileclip {

quint64 clipboardStamp() { return GetClipboardSequenceNumber(); }

QString remoteMarker()
{
    if (!IsClipboardFormatAvailable(fmtRemote()) || IsClipboardFormatAvailable(fmtDescriptor()) || !openClipboard()) return {};
    QString marker;
    if (HANDLE h = GetClipboardData(fmtRemote())) {
        if (const char* text = static_cast<const char*>(GlobalLock(h))) {
            marker = QString::fromLatin1(text, static_cast<int>(strnlen(text, std::min<SIZE_T>(GlobalSize(h), 64))));
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return marker;
}

QStringList copiedPaths()
{
    QStringList out;
    if (!localFiles() || !openClipboard()) return out;
    if (HDROP drop = static_cast<HDROP>(GetClipboardData(CF_HDROP))) {      // belongs to the clipboard: never free it
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
            path.resize(DragQueryFileW(drop, i, &path[0], static_cast<UINT>(path.size())));
            out << QString::fromStdWString(path);
        }
    }
    CloseClipboard();
    return out;
}

void publish(const OfferPtr& offer)
{
    if (!ole_) ole_ = new OleThread;
    QMetaObject::invokeMethod(ole_, [offer] { ole_->place(offer); });
}

QString present(const OfferPtr& offer)
{
    for (const std::wstring& path : windowsPaths(*offer))
        if (path.size() > MAX_PATH - 1) {
            offer->gone = true;
            return QObject::tr("이름이 너무 깁니다. 압축해서 복사해 주세요: %1").arg(QString::fromStdWString(path).section('\\', -1));
        }
    offer->listed = true;
    QMetaObject::invokeMethod(qApp, [offer] { publish(offer); });
    return {};
}

void withdraw(const OfferPtr&)
{
    if (ole_) ole_->finish();
    delete ole_;
    ole_ = nullptr;
}

std::shared_ptr<void> keepAwake()
{
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    return std::shared_ptr<void>(nullptr, [](void*) { SetThreadExecutionState(ES_CONTINUOUS); });
}

} // namespace fileclip
