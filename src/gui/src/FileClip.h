/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#pragma once
#include "FileChannel.h"

#include <QDeadlineTimer>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <atomic>

class QProgressDialog;
class QThread;

namespace fileclip {

// one copy from the other PC, waiting on this PC to be pasted
struct Offer {
    Offer(const Peer& peer, const QString& marker, const std::atomic<bool>& quitting)
        : remote(peer, [this, &quitting] { return cancelled || quitting; }), marker(marker), quitting(quitting) {}
    Remote remote;
    std::function<void(const QString&)> notice; // tells the user, from any thread. Set before the worker starts, never after
    const QString marker;                       // the core's value: the same one again means the same copy
    const std::atomic<bool>& quitting;
    std::atomic<bool> cancelled{false};         // this download only; pasting again starts a new one
    std::atomic<bool> arrived{false};           // the list is here
    std::atomic<bool> pasting{false};           // the user pasted it: only then a failure may pop up
    std::atomic<bool> listed{false},             // ready to be put on the clipboard
                      retired{false}, gone{false}, filling{false};
    std::atomic<quint64> stamp{0};              // clipboard change number this offer belongs to
    std::atomic<qint64> done{0};
    qint64 total = 0;
    QStringList top;                            // Mac: what goes on the pasteboard
};
using OfferPtr = std::shared_ptr<Offer>;

// per OS: FileClipMac.mm, FileClipWin.cpp
quint64 clipboardStamp();
QString remoteMarker();                         // GUI thread. "" unless the core's bare marker is there
QStringList copiedPaths();                      // GUI thread. files copied on this PC itself
void publish(const OfferPtr& offer);            // GUI thread. puts it on the clipboard if that is still at offer->stamp
QString present(const OfferPtr& offer);         // worker thread. "" or why not
void withdraw(const OfferPtr& offer);           // quitting, core already stopped
std::shared_ptr<void> keepAwake();              // until released, on the same thread

} // namespace fileclip

class FileClip : public QObject {
    Q_OBJECT
public:
    explicit FileClip(std::function<fileclip::Peer()> peer, QObject* parent = nullptr);
    ~FileClip() override;                       // stop the core first, or it takes the emptied clipboard for a new copy
    void filesCopiedOnOtherPc();                // the core logged that its marker is on this clipboard
    void serve(QTcpSocket* socket, const QByteArray& session, const QByteArray& id);   // PeerLink's file handler
    void codeChanged() { ++codeVersion_; }      // cuts what was opened with the old code
    void testPeer(const std::function<void(peerlink::Dial)>& done);   // same code on both PCs?
    const QString& problem() const { return problem_; }     // why the last copy did not get here, "" if it did
    std::function<QStringList()> copied = fileclip::copiedPaths;
signals:
    void notice(const QString& text, bool popup);
    void reached(const QString& host);
private:
    void run(const std::function<void()>& work, QTcpSocket* socket = nullptr);   // socket: moves along
    void tell(const QString& text, bool popup);
    void tick();
    std::function<fileclip::Peer()> peer_;
    std::atomic<bool> quitting_{false};
    std::atomic<int> codeVersion_{0};
    QList<QThread*> threads_;
    QMutex keptMutex_;
    QList<std::shared_ptr<const fileclip::Listing>> kept_;   // last few lists handed out, for reconnects
    fileclip::OfferPtr current_;
    QList<std::weak_ptr<fileclip::Offer>> offers_;
    QPointer<QProgressDialog> progress_;
    QString problem_, lastNotice_;
    QDeadlineTimer noticeAgain_{0};
};
