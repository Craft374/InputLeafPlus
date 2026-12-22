/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "FileChannel.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageAuthenticationCode>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QThread>
#include <filesystem>
#include <QtEndian>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace fileclip {
namespace {
constexpr int kMaxFrame = 16 * 1024 * 1024;     // a full listing; contents use kChunk
constexpr int kTag = 32;
constexpr int kStallMs = 10000;       // then one new connection
constexpr int kListMs = 120000;       // the other PC may be waiting for an "allow" click
constexpr int kIdleMs = 60000;        // source: hang up, the paste reconnects by itself

quint32 rotl(quint32 v, int n) { return (v << n) | (v >> (32 - n)); }
void quarter(quint32& a, quint32& b, quint32& c, quint32& d)
{
    a += b; d = rotl(d ^ a, 16); c += d; b = rotl(b ^ c, 12);
    a += b; d = rotl(d ^ a, 8);  c += d; b = rotl(b ^ c, 7);
}
QByteArray hmac(const QByteArray& key, const QByteArray& message)
{
    return QMessageAuthenticationCode::hash(message, key, QCryptographicHash::Sha256);
}
}

void chacha20(const QByteArray& key, quint64 nonce, quint32 counter, char* data, qint64 size)
{
    Q_ASSERT(key.size() == 32);
    quint32 s[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
    for (int i = 0; i < 8; ++i) s[4 + i] = qFromLittleEndian<quint32>(key.constData() + 4 * i);
    s[12] = counter;
    s[14] = quint32(nonce);
    s[15] = quint32(nonce >> 32);
    for (; size > 0; ++s[12]) {
        quint32 x[16];
        memcpy(x, s, sizeof x);
        for (int i = 0; i < 10; ++i) {
            quarter(x[0], x[4], x[8], x[12]);  quarter(x[1], x[5], x[9], x[13]);
            quarter(x[2], x[6], x[10], x[14]); quarter(x[3], x[7], x[11], x[15]);
            quarter(x[0], x[5], x[10], x[15]); quarter(x[1], x[6], x[11], x[12]);
            quarter(x[2], x[7], x[8], x[13]);  quarter(x[3], x[4], x[9], x[14]);
        }
        char block[64];
        for (int i = 0; i < 16; ++i) qToLittleEndian<quint32>(x[i] + s[i], block + 4 * i);
        const qint64 n = qMin<qint64>(size, 64);
        for (qint64 i = 0; i < n; ++i) data[i] ^= block[i];
        data += n;
        size -= n;
    }
}

Listing listFiles(const QStringList& copied)
{
    Listing out;
    const std::function<bool(const QFileInfo&, qint32)> add = [&](const QFileInfo& info, qint32 parent) {
        if (info.fileName() == QLatin1String(".DS_Store")) return true;
        if (info.fileName().isEmpty()) { out.error = QObject::tr("드라이브 전체는 복사할 수 없습니다"); return false; }
        if (info.isSymbolicLink() || info.isJunction() || (!info.isDir() && !info.isFile())) { ++out.skipped; return true; }
        if (out.entries.size() >= kMaxEntries) { out.error = QObject::tr("파일이 %1개보다 많습니다. 압축해서 복사해 주세요").arg(kMaxEntries); return false; }
        std::error_code denied;     // QDir would show a folder we may not read as empty
        if (info.isDir()) std::filesystem::directory_iterator(info.filesystemFilePath(), denied);
        if (denied || (info.isFile() && !QFile(info.filePath()).open(QIODevice::ReadOnly))) { out.error = QObject::tr("'%1'을(를) 읽을 권한이 없습니다").arg(info.fileName()); return false; }
        const qint32 self = qint32(out.entries.size());
        out.entries.append({parent, info.fileName().normalized(QString::NormalizationForm_C),
                            info.isDir() ? -1 : info.size(), info.lastModified().toMSecsSinceEpoch()});
        out.paths.append(info.filePath());
        if (info.isDir()) {
            const auto children = QDir(info.filePath()).entryInfoList(
                QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::NoSort);
            for (const QFileInfo& child : children)
                if (!add(child, self)) return false;
        }
        return true;
    };
    for (const QString& path : copied)
        if (!add(QFileInfo(QDir::cleanPath(path)), -1)) return out;
    if (out.entries.isEmpty()) out.error = QObject::tr("복사할 수 있는 파일이 없습니다");
    return out;
}

QByteArray encode(const Listing& list)
{
    QByteArray data;
    QDataStream s(&data, QIODevice::WriteOnly);
    s.setVersion(QDataStream::Qt_6_0);
    s << list.id << list.skipped;
    for (const Entry& e : list.entries) s << e.parent << e.name << e.size << e.mtime;
    return data;
}

bool decode(const QByteArray& data, Listing* list)
{
    QDataStream s(data);
    s.setVersion(QDataStream::Qt_6_0);
    Listing result;
    s >> result.id >> result.skipped;
    QVector<Entry>& out = result.entries;
    qint64 total = 0;
    while (!s.atEnd()) {
        Entry e;
        s >> e.parent >> e.name >> e.size >> e.mtime;
        const qint32 self = qint32(out.size());
        if (s.status() != QDataStream::Ok || self >= kMaxEntries || e.size < -1 || e.size > (qint64(1) << 50) - total || e.parent < -1 || e.parent >= self
            || (e.parent >= 0 && out[e.parent].size != -1) || safeName(e.name, false).isEmpty())
            return false;
        total += qMax<qint64>(e.size, 0);
        out.append(e);
    }
    if (out.isEmpty()) return false;
    *list = result;
    return true;
}

QString safeName(QString name, bool windows)
{
    if (name.isEmpty() || name == "." || name == ".." || name.size() > 255 || name.contains('/') || name.contains(QChar(0)))
        return {};
    if (!windows) return name;
    for (QChar& c : name)
        if (c < QChar(32) || QStringLiteral("<>:\"\\|?*").contains(c)) c = '_';
    if (name.endsWith('.') || name.endsWith(' ')) name.back() = '_';
    static const QSet<QString> devices = [] {
        QSet<QString> d{"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"};
        for (const char* p : {"COM", "LPT"})
            for (const QChar c : QStringLiteral("0123456789¹²³")) d.insert(QString(p) + c);
        return d;
    }();
    return devices.contains(name.section('.', 0, 0).trimmed().toUpper()) ? "_" + name : name;
}

QStringList relativePaths(const QVector<Entry>& entries, bool windows)
{
    QStringList out;
    QSet<QString> used;     // both PCs treat A.txt and a.txt as the same file
    for (const Entry& e : entries) {
        const QString dir = e.parent < 0 ? QString() : out[e.parent] + '/';
        const QString name = safeName(e.name, windows);
        QString path = dir + name;
        const int dot = e.size < 0 ? -1 : int(name.lastIndexOf('.'));
        for (int n = 2; used.contains(path.toCaseFolded()); ++n)
            path = dir + (dot > 0 ? name.left(dot) + QString(" (%1)").arg(n) + name.mid(dot) : name + QString(" (%1)").arg(n));
        used.insert(path.toCaseFolded());
        out.append(path);
    }
    return out;
}

static QByteArray tag(const QByteArray& key, quint64 n, const QByteArray& sealed)
{
    QMessageAuthenticationCode mac(QCryptographicHash::Sha256, key);
    char number[8];
    qToBigEndian(n, number);
    mac.addData(number, 8);
    mac.addData(sealed);
    return mac.result();
}

Channel::Channel(QTcpSocket* socket, const QByteArray& sessionKey, bool source, Stopped stopped)
    : socket_(socket), stopped_(std::move(stopped))
{
    const auto key = [&](const char* use, bool fromSource) { return hmac(sessionKey, QByteArray(use) + (fromSource ? "S" : "D")); };
    sendKey_ = key("enc", source);  sendMac_ = key("mac", source);
    recvKey_ = key("enc", !source); recvMac_ = key("mac", !source);
    socket_->setReadBufferSize(kMaxFrame + 64);
    // a big transfer must not queue up in front of the keyboard and mouse packets
    socket_->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 256 * 1024);
    socket_->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 256 * 1024);
}

bool Channel::send(char type, const QByteArray& body)
{
    if (stopped_()) return false;               // below only a stalled connection asks: a fast one would hold up quitting
    QByteArray sealed = type + body;
    chacha20(sendKey_, sent_, 0, sealed.data(), sealed.size());
    char size[4];
    qToBigEndian(quint32(sealed.size()), size);
    socket_->write(size, 4);
    socket_->write(sealed);
    socket_->write(tag(sendMac_, sent_++, sealed));
    QDeadlineTimer stall(kStallMs);
    for (qint64 left = socket_->bytesToWrite(); left > 0; left = socket_->bytesToWrite()) {   // at most one frame in memory
        socket_->waitForBytesWritten(50);       // may fail spuriously on Windows: only state and time decide
        if (socket_->bytesToWrite() < left) stall.setRemainingTime(kStallMs);
        else if (stopped_() || stall.hasExpired() || socket_->state() != QAbstractSocket::ConnectedState) return false;
    }
    return true;
}

bool Channel::receive(char* type, QByteArray* body, int timeoutMs)
{
    QDeadlineTimer stall(timeoutMs);
    const auto need = [&](qint64 n) {
        for (qint64 had = socket_->bytesAvailable(); had < n;) {
            socket_->waitForReadyRead(50);
#ifdef Q_OS_WIN
            MSG message;                        // lets a sent WM_DESTROYCLIPBOARD through, or the core hangs in EmptyClipboard
            PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
#endif
            const qint64 now = socket_->bytesAvailable();
            if (now > had) stall.setRemainingTime(timeoutMs);
            else if (stopped_() || stall.hasExpired() || socket_->state() != QAbstractSocket::ConnectedState) return false;
            had = now;
        }
        return true;
    };
    *type = 0;
    if (!need(4)) return false;
    const QByteArray head = socket_->read(4);
    if (head[0] == '{') { *type = '{'; return false; }      // an older app answers with a line of JSON
    const quint32 size = qFromBigEndian<quint32>(head.constData());
    if (size < 1 || size > quint32(kMaxFrame) || !need(qint64(size) + kTag)) return false;
    QByteArray sealed = socket_->read(size);
    if (!peerlink::constantTimeEquals(socket_->read(kTag), tag(recvMac_, received_, sealed))) return false;
    chacha20(recvKey_, received_++, 0, sealed.data(), sealed.size());
    *type = sealed[0];
    *body = sealed.mid(1);
    return true;
}

void serve(Channel& channel, const Listing& list, bool resumed)
{
    if (!list.error.isEmpty()) { channel.send('E', list.error.toUtf8()); return; }
    if (!channel.send('L', resumed ? QByteArray() : encode(list))) return;
    QFile file;
    char type;
    QByteArray body;
    while (channel.receive(&type, &body, kIdleMs)) {
        if (type != 'G' || body.size() != 12) return;
        const quint32 i = qFromBigEndian<quint32>(body.constData());
        const qint64 offset = qFromBigEndian<qint64>(body.constData() + 4);
        if (i >= quint32(list.entries.size()) || offset < 0 || offset >= list.entries[i].size) return;   // folders have size -1
        const Entry& e = list.entries[i];
        if (file.fileName() != list.paths[i] || !file.isOpen()) {
            file.close();
            file.setFileName(list.paths[i]);
            (void)file.open(QIODevice::ReadOnly | QIODevice::Unbuffered);   // isOpen() is checked below
        }
        const qint64 want = qMin<qint64>(kChunk, e.size - offset);
        const QByteArray piece = file.isOpen() && file.seek(offset) ? file.read(want) : QByteArray();
        const QFileInfo now(list.paths[i]);     // checked after reading: a file saved meanwhile must not arrive half old, half new
        const bool ok = file.isOpen() && piece.size() == want && now.isFile() && !now.isSymbolicLink() && now.size() == e.size
            && now.lastModified().toMSecsSinceEpoch() == e.mtime;
        if (!ok || offset + want == e.size) file.close();     // never keep the user's file locked
        if (!channel.send(ok ? 'D' : 'E', ok ? piece : QObject::tr("'%1' 파일이 복사한 뒤에 바뀌었거나 없어졌습니다. 다시 복사해 주세요.").arg(e.name).toUtf8()))
            return;
    }
}

bool Remote::open(QString* why)
{
    hangUp();
    const QByteArray ask = QJsonDocument(QJsonObject{{"op", "files"}, {"id", QString::fromLatin1(list_.id)}}).toJson(QJsonDocument::Compact);
    *why = QObject::tr("다른 PC에 연결하지 못했습니다. 두 PC에서 앱이 켜져 있는지 확인해 주세요.");
    for (int i = 0; i < peer_.hosts.size() && !stopped_(); ++i) {
        std::unique_ptr<QTcpSocket, Later> socket(new QTcpSocket);
        QByteArray session;
        peerlink::Dial result = peerlink::Dial::Unreachable;
        const auto connect = [&] { result = peerlink::dial(socket.get(), peer_.hosts[i], peer_.port, peer_.key, ask, &session, stopped_); };
#ifdef Q_OS_WIN
        // this thread owns the clipboard: whoever empties it meanwhile waits for us to take messages (see receive())
        QThread* const here = QThread::currentThread();
        const std::unique_ptr<QThread> helper(QThread::create([&] { connect(); socket->moveToThread(here); }));
        socket->moveToThread(helper.get());
        helper->start();
        MSG message;
        while (!helper->wait(50)) PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
#else
        connect();
#endif
        if (result == peerlink::Dial::WrongCode) *why = QObject::tr("두 PC의 연결 코드가 다릅니다.");
        if (result != peerlink::Dial::Ok) continue;
        peer_.hosts.move(i, 0);
        socket_ = std::move(socket);
        channel_ = std::make_unique<Channel>(socket_.get(), session, false, stopped_);
        char type;
        QByteArray body;
        const bool got = channel_->receive(&type, &body, kListMs);
        if (got && type == 'L' && (list_.id.isEmpty() ? decode(body, &list_) : true)) return true;
        *why = got && type == 'E' ? QString::fromUtf8(body).left(300)
             : type == '{'        ? QObject::tr("다른 PC의 앱도 같은 버전으로 업데이트해 주세요.")
                                  : QObject::tr("다른 PC에서 파일 목록을 받지 못했습니다. 다시 복사해 주세요.");
        break;
    }
    hangUp();
    return false;
}

bool Remote::list(QString* why)
{
    const bool ok = open(why);
    hangUp();
    return ok;
}

bool Remote::piece(int index, qint64 offset, QByteArray* piece, QString* why)
{
    char where[12];
    qToBigEndian(quint32(index), where);
    qToBigEndian(offset, where + 4);
    // the source hangs up when idle; Wi-Fi drops. The second time it did answer, so it may be fetching the file from iCloud: wait
    for (int attempt = 0; attempt < 2 && !stopped_(); ++attempt) {
        if (!channel_ && !open(why)) return false;
        char type;
        if (channel_->send('G', QByteArray(where, 12)) && channel_->receive(&type, piece, attempt ? kListMs : kStallMs)) {
            if (type == 'D' && piece->size() == qMin<qint64>(kChunk, list_.entries[index].size - offset)) return true;
            *why = type == 'E' ? QString::fromUtf8(*piece).left(300) : QObject::tr("받은 내용이 올바르지 않습니다.");
            return false;
        }
        hangUp();                               // a late answer must never be taken for the next piece
        *why = QObject::tr("연결이 끊겨 파일을 받지 못했습니다. 다시 붙여넣어 주세요.");
    }
    return false;
}

} // namespace fileclip
