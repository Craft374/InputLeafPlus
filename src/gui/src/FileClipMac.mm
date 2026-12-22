/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "FileClip.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QSemaphore>
#include <QStorageInfo>
#include <QThread>

#import <AppKit/AppKit.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace fileclip;

namespace {
NSString* const kMarker = @"com.inputleafplus.files";       // also in OSXClipboard.cpp
constexpr qint64 kEagerBytes = 5000000;     // fetched at once: pastes instantly and into any app. Raise it should Finder not wait.
constexpr int kEagerEntries = 200;
constexpr int kMaxGuarded = 2000;           // files; each one read costs Finder more the more presenters there are
constexpr int kKeepMs = 600000;             // after something else was copied and nobody has read for this long

NSPasteboard* board()
{
    return NSPasteboard.generalPasteboard;
}
}

struct Stage {
    std::atomic<bool> probing{true}, probed{false};
    std::atomic<int> readers{0};
    QSemaphore wanted, ready;               // Finder asks / everything is here or gone
};

// One per file: Finder asks each file it is about to copy; a presenter on a plain folder is not asked for the files inside.
@interface ILPFilePresenter : NSObject <NSFilePresenter> { @public std::shared_ptr<Stage> stage; }
@property (copy) NSURL* presentedItemURL;
@property (strong) NSOperationQueue* presentedItemOperationQueue;
@end
@implementation ILPFilePresenter
- (void)letIn:(void (^)(void (^)(void)))reader
{
    if (stage->probing) { stage->probed = true; reader(nil); return; }
    const std::shared_ptr<Stage> s = stage;
    ++s->readers;
    s->wanted.release();
    s->ready.acquire();
    s->ready.release();
    reader(^{ --s->readers; });             // always called, also after a failure, or Finder waits forever
}
- (void)relinquishPresentedItemToReader:(void (^)(void (^)(void)))reader { [self letIn:reader]; }
- (void)relinquishPresentedItemToWriter:(void (^)(void (^)(void)))writer { [self letIn:writer]; }   // Finder's "move here"
@end

namespace fileclip {

quint64 clipboardStamp() { return quint64(board().changeCount); }

QString remoteMarker()
{
    NSPasteboard* pb = board();
    if (![pb.types containsObject:kMarker] || [pb.types containsObject:NSPasteboardTypeFileURL]) return {};
    return QString::fromNSString([pb stringForType:kMarker] ?: @"").left(64);
}

QStringList copiedPaths()
{
    NSPasteboard* pb = board();
    if ([pb.types containsObject:kMarker]) return {};       // came from the other PC: never send it back
    QStringList out;
    for (NSURL* url in [pb readObjectsForClasses:@[NSURL.class] options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}])
        if (NSString* path = url.filePathURL.path) out << QString::fromNSString(path);
    return out;
}

void publish(const OfferPtr& offer)
{
    NSPasteboard* pb = board();
    if (quint64(pb.changeCount) != offer->stamp) return;    // something newer is there: leave it alone
    NSMutableArray* items = [NSMutableArray array];
    for (const QString& path : std::as_const(offer->top)) {
        NSPasteboardItem* item = [NSPasteboardItem new];
        [item setString:[NSURL fileURLWithPath:path.toNSString()].absoluteString forType:NSPasteboardTypeFileURL];
        if (items.count == 0) [item setString:offer->marker.toNSString() forType:kMarker];
        [items addObject:item];
    }
    if (!items.count) return;
    [pb prepareForNewContentsWithOptions:NSPasteboardContentsCurrentHostOnly];     // not to the user's iPhone
    [pb writeObjects:items];
    offer->stamp = quint64(pb.changeCount);
    offer->retired = false;
}

void withdraw(const OfferPtr& offer)
{
    if (!offer->top.isEmpty() && quint64(board().changeCount) == offer->stamp) [board() clearContents];
}

std::shared_ptr<void> keepAwake()
{
    id<NSObject> activity = [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated reason:@"file transfer"];
    return std::shared_ptr<void>(nullptr, [activity](void*) { [NSProcessInfo.processInfo endActivity:activity]; });
}

// Empty files that are already on the pasteboard step aside first (same inode, so Finder's file references stay good):
// if this app dies now, Finder finds nothing instead of an empty file.
static bool receiveAll(Offer& offer, const QStringList& paths, const QString& part, QString* why)
{
    const auto& entries = offer.remote.listing().entries;
    const auto spare = [&](int i) { return part + '/' + QString::number(i); };
    offer.done = 0;
    if (QStorageInfo(part).bytesAvailable() < offer.total + 200000000) {
        *why = QObject::tr("이 Mac의 빈 공간이 모자랍니다. (필요: %1)").arg(QLocale().formattedDataSize(offer.total));
        return false;
    }
    for (int i = 0; i < entries.size(); ++i)
        if (entries[i].size >= 0) ::rename(QFile::encodeName(paths[i]), QFile::encodeName(spare(i)));
    for (int i = 0; i < entries.size(); ++i) {
        if (entries[i].size < 0) continue;
        QFile file(spare(i));
        bool ok = file.open(QIODevice::WriteOnly | QIODevice::Truncate);
        for (qint64 at = 0; ok && at < entries[i].size;) {
            QByteArray piece;
            if (!offer.remote.piece(i, at, &piece, why)) return false;
            ok = file.write(piece) == piece.size();
            at += piece.size();
            offer.done += piece.size();
        }
        ok = ok && file.flush() && file.setFileTime(QDateTime::fromMSecsSinceEpoch(entries[i].mtime), QFileDevice::FileModificationTime);
        file.close();
        const QByteArray from = QFile::encodeName(spare(i));
        if (!ok || ::chmod(from, 0644) != 0 || ::rename(from, QFile::encodeName(paths[i])) != 0) {
            *why = QObject::tr("받은 파일을 이 Mac에 저장하지 못했습니다.");
            return false;
        }
    }
    return true;
}

// One temporary folder, from empty files to the last paste. True: a download failed, offer the same files again.
static bool stageOnce(const OfferPtr& offer, bool eager, QString* why)
{
    const auto& entries = offer->remote.listing().entries;
    const auto quitting = [&] { return bool(offer->quitting); };
    *why = QObject::tr("이 Mac에 임시 폴더를 만들지 못했습니다.");
    QByteArray folder = QFile::encodeName(QDir::tempPath()) + "/InputLeafPlus-files-XXXXXX";
    if (!::mkdtemp(folder.data())) return false;                        // 0700
    // a child that deletes the folder as soon as this process is gone, however it went
    FILE* guard = ::popen(("trap '' INT TERM HUP; read x; rm -rf '" + folder + "'").constData(), "w");
    if (!guard) { ::rmdir(folder); return false; }
    ::fcntl(::fileno(guard), F_SETFD, FD_CLOEXEC);
    const QString root = QFile::decodeName(folder) + "/files", part = QFile::decodeName(folder) + "/part";

    bool ok = QDir().mkdir(root) && QDir().mkdir(part);
    QStringList paths, top;
    for (const QString& relative : relativePaths(entries, false)) paths << root + '/' + relative;
    for (int i = 0; i < entries.size() && ok; ++i) {
        if (entries[i].parent < 0) top << paths[i];
        if (entries[i].size < 0) ok = QDir().mkdir(paths[i]);
        else if (!eager) {
            const int fd = ::open(QFile::encodeName(paths[i]), O_CREAT | O_EXCL | O_WRONLY, 0600);   // never 000: Finder would ask for an administrator
            ok = fd >= 0 && ::close(fd) == 0;
        }
    }

    const auto stage = std::make_shared<Stage>();
    bool full = false, failed = false;
    const auto fill = [&] {
        const auto awake = keepAwake();
        offer->cancelled = false;
        offer->filling = true;
        offer->pasting = !eager;
        why->clear();
        full = receiveAll(*offer, paths, part, why);
        offer->remote.hangUp();
        offer->filling = false;
        if (offer->cancelled) *why = QObject::tr("파일 받기를 취소했습니다.");
        failed = !full;
        if (failed) QDir(root).removeRecursively();     // before Finder goes on: no half-finished folder to copy
        stage->ready.release();
    };
    NSMutableArray<ILPFilePresenter*>* presenters = [NSMutableArray array];
    if (ok && eager) {
        fill();
    } else if (ok) {
        NSOperationQueue* queue = [NSOperationQueue new];       // never the main queue: Finder's question blocks it for minutes
        queue.maxConcurrentOperationCount = 1;
        for (int i = 0; i < entries.size(); ++i) {
            if (entries[i].size < 0) continue;
            ILPFilePresenter* presenter = [ILPFilePresenter new];
            presenter->stage = stage;
            presenter.presentedItemURL = [NSURL fileURLWithPath:paths[i].toNSString() isDirectory:NO];
            presenter.presentedItemOperationQueue = queue;
            [NSFileCoordinator addFilePresenter:presenter];
            [presenters addObject:presenter];
        }
        // registration is asynchronous: nothing goes on the pasteboard before the last file really is guarded
        for (int i = 0; presenters.count && !stage->probed && ok; ++i) {
            [[[NSFileCoordinator alloc] initWithFilePresenter:nil] coordinateReadingItemAtURL:presenters.lastObject.presentedItemURL
                                                                                      options:0 error:nil byAccessor:^(NSURL*) {}];
            ok = i < 150 && !quitting();
            if (!stage->probed) QThread::msleep(100);
        }
        stage->probing = false;
        full = presenters.count == 0;                           // folders only
    }
    if (ok && !failed) {
        why->clear();
        QMetaObject::invokeMethod(qApp, [offer, top] { offer->top = top; offer->listed = true; publish(offer); });
        QDeadlineTimer quiet(kKeepMs);
        while (!quitting() && !failed && !quiet.hasExpired()) {
            if (stage->wanted.tryAcquire(1, 200) && !full) fill();
            if (!offer->retired || stage->readers > 0) quiet.setRemainingTime(kKeepMs);
        }
    }
    if (!full) { QDir(root).removeRecursively(); stage->ready.release(); }      // a reader that comes too late finds nothing
    for (ILPFilePresenter* presenter in presenters) [NSFileCoordinator removeFilePresenter:presenter];
    ::pclose(guard);                                            // closes the pipe and waits for the cleanup
    return failed && !quitting() && !offer->retired;
}

QString present(const OfferPtr& offer)
{
    const auto& entries = offer->remote.listing().entries;
    const auto files = std::count_if(entries.begin(), entries.end(), [](const Entry& e) { return e.size >= 0; });
    bool eager = offer->total <= kEagerBytes && entries.size() <= kEagerEntries;
    QString why;
    if (files > kMaxGuarded) why = QObject::tr("파일이 %1개보다 많습니다. 압축해서 복사해 주세요.").arg(kMaxGuarded);
    else
        for (bool again = true; again; eager = false) {
            @autoreleasepool { again = stageOnce(offer, eager, &why); }
            if (again) offer->notice(why);
        }
    offer->gone = true;
    return why;
}

} // namespace fileclip
