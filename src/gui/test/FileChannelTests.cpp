/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "../src/FileChannel.h"
#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <atomic>

using namespace fileclip;

namespace {

const QString kCode = QStringLiteral("abcdefgh2345");

void ensureApp()
{
    static int argc = 1;
    static char arg0[] = "guiunittests";
    static char* argv[] = {arg0, nullptr};
    if (!QCoreApplication::instance()) {
        static QCoreApplication app(argc, argv);
        (void) app;
    }
}

// runs blocking work off the main thread while the main thread's sockets keep working
void offThread(const std::function<void()>& work)
{
    QEventLoop loop;
    std::unique_ptr<QThread> thread(QThread::create(work));
    QObject::connect(thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
    thread->start();
    loop.exec();
    thread->wait();
}

void write(const QString& path, const QByteArray& data)
{
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write(data);
}

Listing listOf(const QVector<Entry>& entries)
{
    Listing list;
    list.id = "id";
    list.entries = entries;
    return list;
}

bool survives(const QVector<Entry>& entries)
{
    Listing out;
    return decode(encode(listOf(entries)), &out);
}

// a PC with files on its clipboard
struct Source {
    PeerLink link;
    Listing list;
    std::atomic<bool> hangUp{false};
    std::atomic<int> resumed{0};
    QList<QThread*> threads;

    explicit Source(const QStringList& paths)
    {
        ensureApp();
        list = listFiles(paths);
        list.id = "kept";
        link.setFileHandler([this](QTcpSocket* socket, const QByteArray& session, const QByteArray& id) {
            if (!id.isEmpty()) ++resumed;
            QThread* thread = QThread::create([this, socket, session, id] {
                const std::unique_ptr<QTcpSocket> own(socket);
                Channel channel(socket, session, true, [this] { return bool(hangUp); });
                serve(channel, list, !id.isEmpty());
            });
            socket->moveToThread(thread);
            threads << thread;
            thread->start();
        });
        EXPECT_TRUE(link.listen(0, kCode));
    }
    ~Source() { stop(); }
    void stop()
    {
        hangUp = true;
        for (QThread* thread : threads) { thread->wait(); delete thread; }
        threads.clear();
        hangUp = false;
    }
    Peer peer(const QString& code = kCode) const { return {{"127.0.0.1"}, link.serverPort(), peerlink::deriveKey(code)}; }
};

} // namespace

// RFC 8439, 2.4.2
TEST(FileChannelTests, ChaCha20)
{
    QByteArray key;
    for (int i = 0; i < 32; ++i) key += char(i);
    QByteArray text = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    chacha20(key, 0x4a000000, 1, text.data(), text.size());
    EXPECT_EQ(text.toHex(),
              "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0bf91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d8"
              "07ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab77937365af90bbf74a35be6b40b8eedf2785e42874d");
}

TEST(FileChannelTests, ListingRoundTrip)
{
    Listing in = listOf({{-1, QString::fromUtf8("사진"), -1, 5}, {0, "a.txt", 0, 7}, {-1, "b", 9, 8}}), out;
    in.skipped = 2;
    ASSERT_TRUE(decode(encode(in), &out));
    EXPECT_EQ(out.id, in.id);
    EXPECT_EQ(out.skipped, 2);
    ASSERT_EQ(out.entries.size(), 3);
    EXPECT_EQ(out.entries[1].parent, 0);
    EXPECT_EQ(out.entries[0].name, QString::fromUtf8("사진"));
    EXPECT_EQ(out.entries[2].size, 9);
}

// a list from the network must not be able to write outside the folder being pasted into
TEST(FileChannelTests, ListingRefusesWhatCouldEscape)
{
    EXPECT_TRUE(survives({{-1, "a", 1, 0}}));
    EXPECT_FALSE(survives({}));
    EXPECT_FALSE(survives({{-1, "..", 1, 0}}));
    EXPECT_FALSE(survives({{-1, "a/b", 1, 0}}));
    EXPECT_FALSE(survives({{-1, "", 1, 0}}));
    EXPECT_FALSE(survives({{-1, QString("a") + QChar(0), 1, 0}}));
    EXPECT_FALSE(survives({{0, "own parent", 1, 0}}));
    EXPECT_FALSE(survives({{-2, "a", 1, 0}}));
    EXPECT_FALSE(survives({{-1, "file", 1, 0}, {0, "in a file", 1, 0}}));
    EXPECT_FALSE(survives({{-1, "a", -2, 0}}));
    EXPECT_FALSE(survives({{-1, "a", qint64(1) << 50, 0}, {-1, "b", 1, 0}}));

    const QByteArray whole = encode(listOf({{-1, "abc", 1, 0}}));
    Listing out;
    for (qsizetype n = 0; n < whole.size(); ++n)
        EXPECT_FALSE(decode(whole.left(n), &out)) << n;
}

TEST(FileChannelTests, Names)
{
    EXPECT_EQ(safeName("a:b?.txt", false), "a:b?.txt");
    EXPECT_EQ(safeName("a:b?.txt", true), "a_b_.txt");
    EXPECT_EQ(safeName("..\\..\\x", true), ".._.._x");
    EXPECT_EQ(safeName("con.txt", true), "_con.txt");
    EXPECT_EQ(safeName("console.txt", true), "console.txt");
    EXPECT_EQ(safeName("end. ", true), "end._");
    EXPECT_EQ(safeName("..", true), "");

    EXPECT_EQ(relativePaths({{-1, "d", -1, 0}, {0, "A.txt", 1, 0}, {0, "a.txt", 1, 0}, {-1, "D", -1, 0}, {3, "x", 1, 0}}, true),
              QStringList({"d", "d/A.txt", "d/a (2).txt", "D (2)", "D (2)/x"}));
}

TEST(FileChannelTests, ChangedOrRepeatedFramesAreRefused)
{
    ensureApp();
    // what one side sends, received by a channel after `change`
    const auto passes = [](const QByteArray& receiverKey, const std::function<void(QByteArray&)>& change) {
        QTcpServer server;
        EXPECT_TRUE(server.listen(QHostAddress::LocalHost));
        QTcpSocket out, middle;
        out.connectToHost(QHostAddress::LocalHost, server.serverPort());
        EXPECT_TRUE(out.waitForConnected(3000) && server.waitForNewConnection(3000));
        std::unique_ptr<QTcpSocket> in(server.nextPendingConnection());
        Channel sender(&out, "key", true, [] { return false; });
        EXPECT_TRUE(sender.send('D', "hello"));
        const int frame = 4 + 6 + 32;
        while (in->bytesAvailable() < frame && in->waitForReadyRead(3000)) {}
        QByteArray bytes = in->readAll();
        EXPECT_EQ(bytes.size(), frame);
        EXPECT_FALSE(bytes.contains("hello"));
        change(bytes);
        middle.connectToHost(QHostAddress::LocalHost, server.serverPort());
        EXPECT_TRUE(middle.waitForConnected(3000) && server.waitForNewConnection(3000));
        std::unique_ptr<QTcpSocket> last(server.nextPendingConnection());
        middle.write(bytes);
        middle.waitForBytesWritten(3000);
        Channel receiver(last.get(), receiverKey, false, [] { return false; });
        int good = 0;
        char type;
        QByteArray body;
        while (receiver.receive(&type, &body, 300)) good += type == 'D' && body == "hello";
        return good;
    };
    EXPECT_EQ(passes("key", [](QByteArray&) {}), 1);
    EXPECT_EQ(passes("other", [](QByteArray&) {}), 0);
    EXPECT_EQ(passes("key", [](QByteArray& b) { b[5] = char(b[5] ^ 1); }), 0);
    EXPECT_EQ(passes("key", [](QByteArray& b) { b.back() = char(b.back() ^ 1); }), 0);
    EXPECT_EQ(passes("key", [](QByteArray& b) { b.chop(1); }), 0);
    EXPECT_EQ(passes("key", [](QByteArray& b) { b += b; }), 1);   // the same frame again is not a second frame
}

TEST(FileChannelTests, CopiesAFolder)
{
    QTemporaryDir dir;
    const QString root = dir.path() + "/top";
    ASSERT_TRUE(QDir().mkpath(root + "/sub/empty"));
    QByteArray big(kChunk + 12345, 0);
    for (qsizetype i = 0; i < big.size(); ++i) big[i] = char(i * 7 + i / 251);
    write(root + "/sub/big.bin", big);
    write(root + "/none.txt", {});
    ASSERT_TRUE(QFile::link(root + "/none.txt", root + "/link.lnk"));

    Source source({root});
    offThread([&] {
        Remote remote(source.peer(), [] { return false; });
        QString why;
        ASSERT_TRUE(remote.list(&why)) << qPrintable(why);
        const auto& entries = remote.listing().entries;
        QStringList paths = relativePaths(entries, false);
        const int at = int(paths.indexOf("top/sub/big.bin"));
        ASSERT_GE(at, 0);
        EXPECT_EQ(entries[at].size, big.size());
        ASSERT_TRUE(paths.contains("top/none.txt"));
        EXPECT_EQ(entries[paths.indexOf("top/none.txt")].size, 0);
        EXPECT_TRUE(paths.contains("top/sub/empty"));
        EXPECT_EQ(remote.listing().skipped, 1);

        QByteArray first, second;
        ASSERT_TRUE(remote.piece(at, 0, &first, &why)) << qPrintable(why);
        source.hangUp = true;                 // the Wi-Fi drops between two pieces
        QThread::msleep(300);
        source.hangUp = false;
        ASSERT_TRUE(remote.piece(at, kChunk, &second, &why)) << qPrintable(why);
        EXPECT_TRUE(first + second == big);
        EXPECT_GE(source.resumed, 2);
    });
}

TEST(FileChannelTests, AChangedFileIsNotDelivered)
{
    QTemporaryDir dir;
    const QString path = dir.path() + "/a.txt";
    write(path, "before");
    Source source({path});
    offThread([&] {
        Remote remote(source.peer(), [] { return false; });
        QString why;
        ASSERT_TRUE(remote.list(&why));
        write(path, "after, longer");
        QByteArray piece;
        EXPECT_FALSE(remote.piece(0, 0, &piece, &why));
        EXPECT_TRUE(why.contains("a.txt")) << qPrintable(why);
    });
}

TEST(FileChannelTests, WrongCodeGetsNothing)
{
    QTemporaryDir dir;
    write(dir.path() + "/a.txt", "x");
    Source source({dir.path() + "/a.txt"});
    offThread([&] {
        Remote remote(source.peer("zzzzzzzz9999"), [] { return false; });
        QString why;
        EXPECT_FALSE(remote.list(&why));
        EXPECT_FALSE(why.isEmpty());
        QTcpSocket socket;
        EXPECT_EQ(peerlink::dial(&socket, "127.0.0.1", source.link.serverPort(), source.peer("zzzzzzzz9999").key, {}, nullptr, [] { return false; }),
                  peerlink::Dial::WrongCode);
        EXPECT_EQ(peerlink::dial(&socket, "127.0.0.1", source.link.serverPort(), source.peer().key, {}, nullptr, [] { return false; }),
                  peerlink::Dial::Ok);
    });
    EXPECT_TRUE(source.threads.isEmpty());
}
