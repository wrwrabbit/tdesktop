#include "file_utils.h"
#include "fakepasscode/actions/fake_action_resolver.h"

#include <QtCore/QTemporaryDir>
#include "core/file_utilities.h"
#include "fakepasscode/log/fake_log.h"
#include <random>
#include "core/application.h"
#include "main/main_domain.h"
#include "storage/storage_domain.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "data/data_session.h"

constexpr qint64 kBufferSize = 1024;

namespace FakePasscode::FileUtils {
    FileResult DeleteFile(QString path, bool erasing) {
        QFile file(path);
        ushort result = FileResult::Success;
        if (erasing) {
            result |= (file.open(QIODevice::OpenModeFlag::ReadWrite) ? FileResult::Success : FileResult::NotOpened);
            qint64 fileSize = file.size();

            std::random_device rd;
            std::mt19937 gen(rd());
            std::vector<uint8_t> buffer(kBufferSize);

            for (size_t step = 1; step <= 2; step++) {
                if (step == 1) {
                    buffer.assign(kBufferSize, 0);
                } else {
                    buffer.assign(kBufferSize, 255);
                }
                file.seek(0);
                for (qint64 i = 0; i < fileSize; i += kBufferSize) {
                    file.write(reinterpret_cast<char *>(buffer.data()), std::min(kBufferSize, fileSize - i));
                }
            }

            std::uniform_int_distribution<int> byteRange(0, 255);
            file.seek(0);
            for (qint64 j = 0; j < fileSize; j += kBufferSize) {
                for (qint64 i = 0; i < kBufferSize; i++) {
                    buffer[i] = byteRange(gen);
                }

                file.write(reinterpret_cast<char *>(buffer.data()), std::min(kBufferSize, fileSize - j));
            }

            std::uniform_int_distribution<int> hourRange(0, 23), minsecRange(0, 59),
                    yearRange(0, 10), monthRange(1, 12), dayRange(1, 28);
            for (size_t i = 0; i < 4; i++) {
                if (i != 2) {
                    if (!file.setFileTime(QDateTime(QDate(yearRange(gen) + 2010, monthRange(gen), dayRange(gen)),
                                                    QTime(hourRange(gen), minsecRange(gen), minsecRange(gen))),
                                          (QFileDevice::FileTime) i)) {
                        result |= FileResult::MetadataNotChanged;
                    }
                }
            }
            file.close();

            const auto directory = QFileInfo(path).dir();
            const auto newName = directory.absoluteFilePath(GetRandomName(directory));

            result |= (file.rename(newName) ?
                       FileResult::Success : FileResult::NotRenamed);

        }
        if (!file.remove()) {
            result |= FileResult::NotDeleted;
        }

        return (FileResult) result;
    }

    bool DeleteFolderRecursively(QString path, bool deleteRoot, bool erasing) {
        if (path.isEmpty() || QDir(path).isRoot()) {
            return false;
        }
        if (QFileInfo(path).isSymLink()) {
            return QFile::remove(path);
        }
        QDir dir(path);
        bool isOk = true;
        for (auto &entry: dir.entryList(QDir::Dirs | QDir::Filter::NoDotAndDotDot | QDir::Filter::Hidden)) {
            if (!DeleteFolderRecursively(dir.path() + QDir::separator() + entry, true, erasing)) {
                isOk = false;
            }
        }
        for (auto &entry: dir.entryList(QDir::Filter::Files | QDir::Filter::Hidden)) {
            if (DeleteFile(dir.path() + QDir::separator() + entry, erasing) != FileResult::Success) {
                isOk = false;
            }
        }
        if (deleteRoot) {
            if (!dir.rmdir(path)) {
                isOk = false;
            }
        }
        return isOk;
    }

    QDir GetRandomDir() {
        QDir dir(cWorkingDir());
        const int kDepth = 5;
        QStringList entries;
        std::random_device rd;
        std::mt19937 gen(rd());
        for (int i = 0; i < kDepth; i++) {
            entries = dir.entryList(QDir::Dirs);
            int ind = std::uniform_int_distribution<int>(0, entries.size() - 1)(gen);
            if (QFileInfo(dir.absolutePath() + QDir::separator() + entries[ind]).isWritable())
                dir.cd(entries[ind]);
        }
        return dir;
    }

    QString GetRandomName(QDir dir) {
        QString name;
        std::random_device rd;
        std::mt19937 gen(rd());
        do {
            name = QString::number(gen());
        } while (QFileInfo(dir.absolutePath() + QDir::separator() + name).exists());
        return name;
    }

    void DeleteFolderAsync(
            QString path,
            bool deleteRoot,
            bool erasing,
            Fn<void(bool)> done) {
        crl::async([path = std::move(path), deleteRoot, erasing, done = std::move(done)] {
            const auto ok = DeleteFolderRecursively(path, deleteRoot, erasing);
            crl::on_main([done, ok] {
                if (done) {
                    done(ok);
                }
            });
        });
    }

namespace {

void RestoreSessionCache(not_null<Main::Session*> session, bool restore) {
    if (restore && (!Core::App().passcodeLocked()
        || !Core::App().domain().local().IsCacheCleanedUpOnLock())) {
        session->data().resetCaches();
    }
}

void ClearSessionCache(
        not_null<Main::Session*> session,
        bool restore,
        Fn<void(bool)> done,
        int attempt = 0) {
    const auto locked = Core::App().passcodeLocked();
    const auto weak = base::make_weak(session);
    const auto path = QDir(session->local().getDatabasePath()).absolutePath();
    const auto erasing = Core::App().domain().local().IsErasingEnabled();
    session->data().cache().close([=] {
        crl::on_main([=] {
            const auto session = weak.get();
            if (!session) {
                done(false);
                return;
            }
            if (!restore && !Core::App().passcodeLocked()) {
                done(true);
                return;
            }
            if (restore && locked != Core::App().passcodeLocked()) {
                if (attempt < 1) {
                    ClearSessionCache(session, restore, done, attempt + 1);
                } else {
                    done(false);
                }
                return;
            }
            session->data().cacheBigFile().close([=] {
                crl::on_main([=] {
                    const auto session = weak.get();
                    if (!session) {
                        done(false);
                        return;
                    }
                    if (!restore && !Core::App().passcodeLocked()) {
                        done(true);
                        return;
                    }
                    if (restore && locked != Core::App().passcodeLocked()) {
                        if (attempt < 1) {
                            ClearSessionCache(session, restore, done, attempt + 1);
                        } else {
                            done(false);
                        }
                        return;
                    }
                    if (!QFileInfo::exists(path)) {
                        RestoreSessionCache(session, restore);
                        done(true);
                        return;
                    }
                    auto detached = QTemporaryDir(path + u".cleanup-XXXXXX"_q);
                    if (!detached.isValid()
                        || !QDir().rename(path, detached.path() + u"/cache"_q)) {
                        RestoreSessionCache(session, restore);
                        FAKE_LOG(qsl("Could not detach cache directory for cleanup."));
                        done(false);
                        return;
                    }
                    detached.setAutoRemove(false);
                    RestoreSessionCache(session, restore);
                    DeleteFolderAsync(detached.path(), true, erasing, [done](bool ok) {
                        if (!ok) {
                            FAKE_LOG(qsl("Detached cache cleanup incomplete."));
                        }
                        done(ok);
                    });
                });
            });
        });
    });
}

} // namespace

    void ClearCaches(bool restore) {
        const auto &domain = Core::App().domain();
        for (const auto &[index, account] : domain.accounts()) {
            if (const auto session = account->maybeSession()) {
                const auto weak = base::make_weak(session);
                const auto run = [weak, restore](Fn<void(bool)> done) {
                    if (const auto session = weak.get()) {
                        ClearSessionCache(session, restore, std::move(done));
                    } else {
                        done(false);
                    }
                };
                if (restore) {
                    ResolveFakeLocalAction(session, run);
                } else {
                    run([](bool) {});
                }
            }
        }
    }
}  // namespace FakePasscode::FileUtils
