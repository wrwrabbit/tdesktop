#include "delete_contacts.h"
#include "fakepasscode/actions/fake_action_resolver.h"

#include "lang/lang_keys.h"
#include "fakepasscode/log/fake_log.h"
#include "fakepasscode/mtp_holder/crit_api.h"

#include "main/main_account.h"
#include "main/main_session.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/data_stories.h"
#include "history/history.h"
#include "apiwrap.h"

using namespace FakePasscode;

void DeleteContactsAction::ExecuteAccountAction(int index, Main::Account* account, const ToggleAction&) {
    //TODO check with logout
    FAKE_LOG(qsl("Executing DeleteContactsAction on account %1.").arg(index));
    if (!account->sessionExists()) {
        FAKE_LOG(qsl("Account %1 session doesn't exists.").arg(index));
        return;
    }

    ResolveFakeContactCleanup(account->maybeSession());
}

ActionType DeleteContactsAction::GetType() const {
    return ActionType::DeleteContacts;
}

QString DeleteContactsAction::GetDescriptionFor(qint32 account) const {
    if (HasAction(account)) {
        return tr::lng_delete_contacts(tr::now);
    }
    return QString();
}
