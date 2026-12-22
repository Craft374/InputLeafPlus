/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#pragma once
#include "PeerLink.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QTcpSocket>
#include <QVector>
#include <functional>
#include <memory>

// Copied files between the two PCs: list, encryption, pieces. Blocking, so worker threads only.
namespace fileclip {

using Stopped = std::function<bool()>;

void chacha20(const QByteArray& key32, quint64 nonce, quint32 counter, char* data, qint64 size);

struct Entry { qint32 parent = -1; QString name; qint64 size = -1; qint64 mtime = 0; };   // size -1 = folder
struct Listing { QByteArray id; qint32 skipped = 0; QVector<Entry> entries; QStringList paths; QString error; };   // paths: source only

constexpr int kMaxEntries = 20000;
constexpr int kChunk = 1024 * 1024;
Listing listFiles(const QStringList& copied);
QByteArray encode(const Listing& list);
bool decode(const QByteArray& data, Listing* list);                       // refuses anything that could leave the folder
QString safeName(QString name, bool windows);
QStringList relativePaths(const QVector<Entry>& entries, bool windows);   // unique, '/' separated

class Channel {
public:
    Channel(QTcpSocket* socket, const QByteArray& sessionKey, bool source, Stopped stopped);
    bool send(char type, const QByteArray& body = {});
    bool receive(char* type, QByteArray* body, int timeoutMs);            // false: closed, stalled, stopped or tampered
private:
    QTcpSocket* socket_;
    QByteArray sendKey_, sendMac_, recvKey_, recvMac_;
    quint64 sent_ = 0, received_ = 0;
    Stopped stopped_;
};

void serve(Channel& channel, const Listing& list, bool resumed);          // source: listing, then pieces until the peer hangs up

struct Peer { QStringList hosts; quint16 port = 0; QByteArray key; };     // key empty = no code yet

// The files copied on the other PC. Connects when needed and only then, so sleep or a lost Wi-Fi between copy and paste is fine.
class Remote {
public:
    Remote(Peer peer, Stopped stopped) : peer_(std::move(peer)), stopped_(std::move(stopped)) {}
    bool list(QString* why);
    bool piece(int index, qint64 offset, QByteArray* piece, QString* why);   // exactly min(kChunk, size - offset) bytes
    void hangUp() { if (socket_) socket_->abort(); channel_.reset(); socket_.reset(); }   // on the thread that used it last
    const Listing& listing() const { return list_; }
    QString host() const { return peer_.hosts.value(0); }                     // the address that answered
private:
    bool open(QString* why);
    Peer peer_;
    Stopped stopped_;
    Listing list_;
    struct Later { void operator()(QTcpSocket* s) const { s->deleteLater(); } };          // the last owner may be another thread
    std::unique_ptr<QTcpSocket, Later> socket_;
    std::unique_ptr<Channel> channel_;
};

} // namespace fileclip
