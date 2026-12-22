/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "FileClip.h"

#include <QApplication>
#include <QDir>
#include <QLocale>
#include <QProgressDialog>
#include <QThread>
#include <QTimer>

using namespace fileclip;

FileClip::FileClip(std::function<Peer()> peer, QObject* parent) : QObject(parent), peer_(std::move(peer))
{
    const QDir temp = QDir::temp();             // left by a power cut; one app at a time, so none is in use
    for (const QString& old : temp.entryList({QStringLiteral("InputLeafPlus-files-*")}, QDir::Dirs)) QDir(temp.filePath(old)).removeRecursively();
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &FileClip::tick);
    timer->start(500);
    connect(this, &FileClip::reached, this, [this] { problem_.clear(); });
}

FileClip::~FileClip()
{
    quitting_ = true;
    for (QThread* thread : std::as_const(threads_)) { thread->wait(); delete thread; }
    if (current_) withdraw(current_);
}

void FileClip::run(const std::function<void()>& work, QTcpSocket* socket)
{
    QThread* thread = QThread::create(work);
    if (socket) socket->moveToThread(thread);
    threads_ << thread;
    connect(thread, &QThread::finished, this, [this, thread] { threads_.removeOne(thread); thread->deleteLater(); });
    thread->start();
}

// Copying alone never pops up: most copies are not meant for the other PC.
void FileClip::tell(const QString& text, bool popup)
{
    if (!popup) {
        problem_ = text;
        emit notice(text, false);
        return;
    }
    if (text == lastNotice_ && !noticeAgain_.hasExpired()) return;
    lastNotice_ = text;
    noticeAgain_.setRemainingTime(60000);
    emit notice(text, true);
}

void FileClip::filesCopiedOnOtherPc()
{
    const quint64 stamp = clipboardStamp();
    const QString marker = remoteMarker();
    if (marker.isEmpty()) return;               // a replayed log line, or something newer is there
    const Peer peer = peer_();
    if (peer.key.isEmpty()) return;             // the settings page says that a code is needed
    if (current_ && current_->marker == marker && !current_->gone) {    // the core sends one copy twice at times
        current_->stamp = stamp;
        if (current_->listed) publish(current_);
        return;
    }
    if (current_) current_->retired = true;
    const OfferPtr offer = std::make_shared<Offer>(peer, marker, quitting_);
    offer->stamp = stamp;
    offer->notice = [this, raw = offer.get()](const QString& text) {    // raw: the offer must not own itself
        QMetaObject::invokeMethod(this, [this, text, popup = bool(raw->pasting)] { tell(text, popup); });
    };
    current_ = offer;
    offers_ << offer;
    run([this, offer] {
        QString why;
        if (offer->remote.list(&why)) {
            offer->arrived = true;
            for (const Entry& e : offer->remote.listing().entries) offer->total += qMax<qint64>(e.size, 0);
            QMetaObject::invokeMethod(this, [this, host = offer->remote.host()] { emit reached(host); });
            if (const int n = offer->remote.listing().skipped) offer->notice(tr("링크 %1개는 빼고 복사됩니다.").arg(n));
            why = present(offer);
        } else {
            offer->gone = true;
        }
        if (!why.isEmpty() && !quitting_) offer->notice(why);
    });
    QTimer::singleShot(3000, this, [this, offer] {
        if (!offer->arrived && !offer->gone) tell(tr("다른 PC의 파일 목록을 기다리는 중입니다. 그 PC 화면에 '허용' 창이 떠 있으면 눌러 주세요."), false);
    });
}

void FileClip::serve(QTcpSocket* socket, const QByteArray& session, const QByteArray& id)
{
    const QStringList paths = id.isEmpty() ? copied() : QStringList();
    const int code = codeVersion_;
    run([this, socket, session, id, paths, code] {
        const std::unique_ptr<QTcpSocket> own(socket);
        const auto awake = keepAwake();
        std::shared_ptr<const Listing> list;
        if (id.isEmpty()) {
            Listing fresh = listFiles(paths);
            fresh.id = peerlink::randomNonce();
            list = std::make_shared<Listing>(std::move(fresh));
            const QMutexLocker lock(&keptMutex_);
            kept_.prepend(list);
            while (kept_.size() > 4) kept_.removeLast();
        } else {
            const QMutexLocker lock(&keptMutex_);
            for (const auto& kept : std::as_const(kept_)) if (kept->id == id) list = kept;
        }
        if (!list) {
            Listing lost;
            lost.error = tr("복사한 파일을 찾지 못했습니다. 다시 복사해 주세요.");
            list = std::make_shared<Listing>(lost);
        }
        Channel channel(own.get(), session, true, [this, code] { return quitting_ || codeVersion_ != code; });
        fileclip::serve(channel, *list, !id.isEmpty());
    }, socket);
}

void FileClip::testPeer(const std::function<void(peerlink::Dial)>& done)
{
    run([this, peer = peer_(), done] {
        peerlink::Dial best = peerlink::Dial::Unreachable;
        QString host;
        for (const QString& h : peer.hosts) {
            if (quitting_) break;
            QTcpSocket socket;
            const auto result = peerlink::dial(&socket, h, peer.port, peer.key, {}, nullptr, [this] { return bool(quitting_); });
            if (result != peerlink::Dial::Unreachable) best = result;
            if (result == peerlink::Dial::Ok) { host = h; break; }
        }
        QMetaObject::invokeMethod(this, [this, done, best, host] {
            if (!host.isEmpty()) emit reached(host);
            done(best);
            if (best == peerlink::Dial::Ok) filesCopiedOnOtherPc();     // copied before the code was there
        });
    });
}

void FileClip::tick()
{
    OfferPtr busy;
    for (qsizetype i = offers_.size(); i-- > 0;) {
        const OfferPtr offer = offers_[i].lock();
        if (!offer || offer->gone) { offers_.removeAt(i); continue; }
        if (offer->listed && offer->stamp != clipboardStamp()) offer->retired = true;    // publish() takes that back
        if (offer->filling) busy = offer;
    }
    if (!busy) { if (progress_) progress_->deleteLater(); progress_ = nullptr; return; }
    if (!progress_) {
        progress_ = new QProgressDialog(nullptr, Qt::Tool | Qt::WindowStaysOnTopHint);
        progress_->setAttribute(Qt::WA_ShowWithoutActivating);          // Finder keeps the keyboard
        progress_->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
        progress_->setWindowTitle(tr("파일 받는 중"));
        progress_->setCancelButtonText(tr("취소"));
        progress_->setRange(0, 1000);
        progress_->setAutoClose(false);
        progress_->setAutoReset(false);
        progress_->setMinimumDuration(1000);
        connect(progress_, &QProgressDialog::canceled, this, [busy] { busy->cancelled = true; });
    }
    const Listing& list = busy->remote.listing();
    progress_->setLabelText(tr("%1 — %2 / %3").arg(list.entries[0].name + (list.entries.size() > 1 ? tr(" 외 %1개").arg(list.entries.size() - 1) : QString()),
                                                   QLocale().formattedDataSize(busy->done), QLocale().formattedDataSize(busy->total)));
    progress_->setValue(busy->total ? int(busy->done * 1000 / busy->total) : 0);
}
