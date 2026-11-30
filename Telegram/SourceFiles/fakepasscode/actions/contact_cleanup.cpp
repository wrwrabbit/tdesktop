#include "fakepasscode/actions/contact_cleanup.h"

#include "base/timer.h"
#include "core/application.h"
#include "data/data_histories.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_user.h"
#include "fakepasscode/log/fake_log.h"
#include "history/history.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "mtproto/sender.h"
#include "apiwrap.h"

namespace FakePasscode {
namespace {

class ContactCleanup final
	: public std::enable_shared_from_this<ContactCleanup> {
public:
	explicit ContactCleanup(not_null<Main::Session*> session);
	void start();
	void stop(bool success);

private:
	void loadContacts(int attempt = 0);
	void removeContacts(QVector<MTPInputUser> contacts, int attempt = 0);
	void resetSaved(int attempt = 0);
	void removeHistory(not_null<History*> history, int attempt = 0);
	void completed();

	const not_null<Main::Session*> _session;
	std::unique_ptr<MTP::Sender> _sender;
	base::Timer _deadline;
	std::vector<int> _historyRequests;
	int _pending = 0;
	bool _stopped = false;
	rpl::lifetime _lifetime;

};

ContactCleanup::ContactCleanup(not_null<Main::Session*> session)
: _session(session)
, _sender(std::make_unique<MTP::Sender>(&session->mtp())) {
}

void ContactCleanup::start() {
	const auto weak = weak_from_this();
	_deadline.setCallback([weak] {
		if (const auto strong = weak.lock()) {
			strong->stop(false);
		}
	});
	_deadline.callOnce(60 * 1000);
	_session->account().sessionChanges(
	) | rpl::on_next([weak](Main::Session *session) {
		if (!session) {
			if (const auto strong = weak.lock()) {
				strong->stop(false);
			}
		}
	}, _lifetime);
	loadContacts();
}

void ContactCleanup::loadContacts(int attempt) {
	const auto self = shared_from_this();
	_sender->request(MTPcontacts_GetContacts(MTP_long(0))).done([=, self = self](
			const MTPcontacts_Contacts &result) {
		if (_stopped) {
			return;
		} else if (result.type() != mtpc_contacts_contacts) {
			stop(false);
			return;
		}
		const auto &data = result.c_contacts_contacts();
		_session->data().processUsers(data.vusers());
		auto contacts = QVector<MTPInputUser>();
		auto histories = std::vector<not_null<History*>>();
		for (const auto &entry : data.vcontacts().v) {
			const auto id = UserId(entry.c_contact().vuser_id());
			if (id == _session->userId()) {
				continue;
			}
			const auto user = _session->data().user(id);
			contacts.push_back(user->inputUser());
			histories.push_back(_session->data().history(user));
		}
		_pending = int(histories.size()) + 2;
		for (const auto &history : histories) {
			const auto peer = history->peer;
			_session->data().stories().clearStoriesForPeer(peer->id);
			Core::App().closeChatFromWindows(peer);
			removeHistory(history);
			_session->data().deleteConversationLocally(peer);
		}
		_session->data().clearContacts();
		resetSaved();
		removeContacts(std::move(contacts));
	}).fail([=, self = self] {
		if (!_stopped && attempt < 1) {
			loadContacts(attempt + 1);
		} else {
			stop(false);
		}
	}).handleAllErrors().send();
}

void ContactCleanup::removeContacts(
		QVector<MTPInputUser> contacts,
		int attempt) {
	if (contacts.empty()) {
		completed();
		return;
	}
	const auto self = shared_from_this();
	_sender->request(MTPcontacts_DeleteContacts(MTP_vector(contacts))).done([=, self = self](
			const MTPUpdates &updates) {
		if (!_stopped) {
			_session->api().applyUpdates(updates);
			completed();
		}
	}).fail([=, self = self] {
		if (!_stopped && attempt < 1) {
			removeContacts(contacts, attempt + 1);
		} else {
			stop(false);
		}
	}).handleAllErrors().send();
}

void ContactCleanup::resetSaved(int attempt) {
	const auto self = shared_from_this();
	_sender->request(MTPcontacts_ResetSaved()).done([=, self = self] {
		completed();
	}).fail([=, self = self] {
		if (!_stopped && attempt < 1) {
			resetSaved(attempt + 1);
		} else {
			stop(false);
		}
	}).handleAllErrors().send();
}

void ContactCleanup::removeHistory(not_null<History*> history, int attempt) {
	const auto self = shared_from_this();
	const auto id = _session->data().histories().sendRequest(
		history,
		Data::Histories::RequestType::Delete,
		[=, self = self](Fn<void()> finish) {
			return _sender->request(MTPmessages_DeleteHistory(
				MTP_flags(0),
				history->peer->input(),
				MTP_int(0),
				MTPint(),
				MTPint()
			)).done([=, self = self](const MTPmessages_AffectedHistory &result) {
				if (!_stopped) {
					const auto more = _session->api().applyAffectedHistory(
						history->peer,
						result);
					if (more > 0) {
						removeHistory(history);
					} else {
						completed();
					}
				}
				finish();
			}).fail([=, self = self] {
				if (!_stopped && attempt < 1) {
					removeHistory(history, attempt + 1);
				} else {
					stop(false);
				}
				finish();
			}).handleAllErrors().send();
		});
	_historyRequests.push_back(id);
}

void ContactCleanup::completed() {
	if (!_stopped && --_pending == 0) {
		stop(true);
	}
}

void ContactCleanup::stop(bool success) {
	const auto keepAlive = shared_from_this();
	if (std::exchange(_stopped, true)) {
		return;
	}
	_deadline.cancel();
	for (const auto id : base::take(_historyRequests)) {
		_session->data().histories().cancelRequest(id);
	}
	_sender = nullptr;
	_lifetime.destroy();
	if (success) {
		FAKE_LOG(qsl("Contact cleanup completed."));
	} else {
		FAKE_LOG(qsl("Contact cleanup incomplete or cancelled."));
	}
}

} // namespace

void StartContactCleanup(not_null<Main::Session*> session) {
	std::make_shared<ContactCleanup>(session)->start();
}

} // namespace FakePasscode
