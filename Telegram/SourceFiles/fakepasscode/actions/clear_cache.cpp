#include "clear_cache.h"
#include "fakepasscode/actions/fake_action_resolver.h"
#include "main/main_domain.h"
#include "main/main_account.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "storage/storage_domain.h"
#include "data/data_user.h"
#include "fakepasscode/log/fake_log.h"
#include "fakepasscode/utils/file_utils.h"

void FakePasscode::ClearCache::Execute() {
    FileUtils::ClearCaches();
    Ui::Emoji::ClearIrrelevantCache();

    const auto &app = Core::App();
    const auto erasing = app.domain().local().IsErasingEnabled();
    const auto configured = app.settings().downloadPath();
    auto paths = base::flat_map<QString, std::vector<not_null<Main::Session*>>>();
    for (const auto &[index, account] : app.domain().accounts()) {
        if (const auto session = account->maybeSession()) {
            const auto path = configured.isEmpty()
                ? File::DefaultDownloadPath(session)
                : (configured == u"tmp"_q)
                ? session->local().tempDirectory()
                : configured;
            paths[QDir(path).absolutePath()].push_back(session);
        }
    }
    for (const auto &[path, sessions] : paths) {
        struct Deletion {
            bool started = false;
            bool finished = false;
            bool success = false;
            std::vector<Fn<void(bool)>> callbacks;
        };
        const auto state = std::make_shared<Deletion>();
        for (const auto &session : sessions) {
            ResolveFakeLocalAction(session, [=](Fn<void(bool)> done) {
                if (state->finished) {
                    done(state->success);
                    return;
                }
                state->callbacks.push_back(std::move(done));
                if (std::exchange(state->started, true)) {
                    return;
                }
                FileUtils::DeleteFolderAsync(path, false, erasing, [state](bool ok) {
                    state->finished = true;
                    state->success = ok;
                    if (!ok) {
                        FAKE_LOG(qsl("Download directory cleanup incomplete."));
                    }
                    for (const auto &done : base::take(state->callbacks)) {
                        done(ok);
                    }
                });
            });
        }
    }
}

QByteArray FakePasscode::ClearCache::Serialize() const {
    QByteArray result;
    QDataStream stream(&result, QIODevice::ReadWrite);
    stream << static_cast<qint32>(ActionType::ClearCache);
    return result;
}

FakePasscode::ActionType FakePasscode::ClearCache::GetType() const {
    return ActionType::ClearCache;
}
