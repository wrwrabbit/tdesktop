#include "fakepasscode/actions/fake_action_resolver.h"

#include "apiwrap.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_histories.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_user.h"
#include "fakepasscode/log/fake_log.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "mtproto/sender.h"

namespace FakePasscode {
namespace {

void ClearLocalPeer(
		not_null<Main::Session*> session,
		PeerId id,
		TimeId cutoff) {
	const auto peer = session->data().peer(id);
	session->data().stories().clearStoriesForPeer(id);
	const auto history = session->data().historyLoaded(peer);
	const auto last = history ? history->lastServerMessage() : nullptr;
	if (last && last->date() > cutoff) {
		history->destroyMessagesByDates(0, cutoff);
		return;
	}
	Core::App().closeChatFromWindows(peer);
	session->data().deleteConversationLocally(peer);
}

struct HistoryRequest final {
	not_null<Main::Session*> session;
	int id = 0;

	~HistoryRequest() {
		session->data().histories().cancelRequest(id);
	}
};

void DeleteUserHistory(
		not_null<Main::Session*> session,
		PeerId id,
		TimeId cutoff) {
	const auto tracked = std::make_shared<HistoryRequest>(HistoryRequest{ session });
	ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
		session->data().histories().cancelRequest(tracked->id);
		tracked->id = session->data().histories().sendRequest(
			session->data().history(id),
			Data::Histories::RequestType::Delete,
			[=, &sender](Fn<void()> finish) {
			return sender.request(MTPmessages_DeleteHistory(
			MTP_flags(MTPmessages_DeleteHistory::Flag::f_max_date),
			session->data().peer(id)->input(),
			MTP_int(0),
			MTPint(),
			MTP_int(cutoff)
		)).done([=](const MTPmessages_AffectedHistory &result) {
			const auto more = session->api().applyAffectedHistory(
				session->data().peer(id), result);
			if (more > 0) {
				DeleteUserHistory(session, id, cutoff);
			}
			finish();
			done(true);
		}).fail([=] {
			finish();
			done(false);
		}).handleAllErrors().send();
		});
	});
}

void QueueContacts(
		not_null<Main::Session*> session,
		const QVector<MTPInputUser> &contacts) {
	if (contacts.empty()) {
		return;
	}
	ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
		sender.request(MTPcontacts_DeleteContacts(MTP_vector(contacts))).done([=](
				const MTPUpdates &updates) {
			session->api().applyUpdates(updates);
			done(true);
		}).fail([=] { done(false); }).handleAllErrors().send();
	});
}

void QueueUnblock(not_null<Main::Session*> session, PeerId id) {
	ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
		sender.request(MTPcontacts_Unblock(
			MTP_flags(0),
			session->data().peer(id)->input()
		)).done([=] {
			session->data().peer(id)->setIsBlocked(false);
			done(true);
		}).fail([=] { done(false); }).handleAllErrors().send();
	});
}

void LoadBlocked(
		not_null<Main::Session*> session,
		int offset,
		std::shared_ptr<base::flat_set<PeerId>> peers) {
	ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
		sender.request(MTPcontacts_GetBlocked(
			MTP_flags(0), MTP_int(offset), MTP_int(100)
		)).done([=](const MTPcontacts_Blocked &result) {
			auto count = 0;
			auto total = 0;
			result.match([&](const auto &data) {
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				count = int(data.vblocked().v.size());
				for (const auto &blocked : data.vblocked().v) {
					const auto id = blocked.match([](const MTPDpeerBlocked &entry) {
						return peerFromMTP(entry.vpeer_id());
					});
					peers->emplace(id);
				}
			});
			result.match([&](const MTPDcontacts_blockedSlice &data) {
				total = data.vcount().v;
			}, [&](const MTPDcontacts_blocked &) {
				total = offset + count;
			});
			if (count && offset + count < total) {
				LoadBlocked(session, offset + count, peers);
			} else {
				for (const auto &id : *peers) {
					QueueUnblock(session, id);
				}
			}
			done(true);
		}).fail([=] { done(false); }).handleAllErrors().send();
	});
}

void FindPeer(
		not_null<Main::Session*> session,
		PeerId target,
		Fn<void()> ready,
		int folder = 0,
		TimeId offsetDate = 0,
		MsgId offsetId = 0,
		MTPInputPeer offsetPeer = MTP_inputPeerEmpty()) {
	ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
		using Flag = MTPmessages_GetDialogs::Flag;
		sender.request(MTPmessages_GetDialogs(
			MTP_flags(Flag::f_folder_id
				| (offsetDate ? Flag::f_exclude_pinned : Flag(0))),
			MTP_int(folder),
			MTP_int(offsetDate),
			MTP_int(offsetId),
			offsetPeer,
			MTP_int(100),
			MTP_long(0)
		)).done([=](const MTPmessages_Dialogs &result) {
			result.match([&](const MTPDmessages_dialogsNotModified &) {
				done(false);
			}, [&](const auto &data) {
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				if (session->data().peerLoaded(target)) {
					ready();
					done(true);
					return;
				}
				auto date = TimeId(0);
				auto id = MsgId(0);
				auto peer = PeerId(0);
				for (const auto &dialog : ranges::views::reverse(data.vdialogs().v)) {
					dialog.match([&](const MTPDdialog &entry) {
						const auto top = entry.vtop_message().v;
						const auto from = peerFromMTP(entry.vpeer());
						for (const auto &message : data.vmessages().v) {
							if (top && IdFromMessage(message) == top
								&& PeerFromMessage(message) == from) {
								date = DateFromMessage(message);
								id = top;
								peer = from;
								break;
							}
						}
					}, [](const auto &) {});
					if (date) {
						break;
					}
				}
				if (result.type() == mtpc_messages_dialogsSlice
					&& date && (date != offsetDate || id != offsetId)) {
					FindPeer(session, target, ready, folder, date, id,
						session->data().peer(peer)->input());
				} else if (!folder) {
					FindPeer(session, target, ready, 1);
				} else {
					FAKE_LOG(qsl("Fake action target no longer has a dialog."));
				}
				done(true);
			});
		}).fail([=] { done(false); }).handleAllErrors().send();
	});
}

} // namespace

void ResolveFakeContactCleanup(not_null<Main::Session*> session) {
	const auto cutoff = base::unixtime::now();
	auto cleaned = std::make_shared<base::flat_set<PeerId>>();
	auto contacts = QVector<MTPInputUser>();
	const auto cleanup = [=](not_null<UserData*> user) {
		if (user->isSelf()) {
			return;
		}
		user->setIsContact(false);
		if (!cleaned->emplace(user->id).second) {
			return;
		}
		DeleteUserHistory(session, user->id, cutoff);
		ClearLocalPeer(session, user->id, cutoff);
	};
	auto users = std::vector<not_null<UserData*>>();
	for (const auto &row : session->data().contactsList()->all()) {
		if (const auto history = row->history()) {
			if (const auto user = history->peer->asUser()) {
				contacts.push_back(user->inputUser());
				users.push_back(user);
			}
		}
	}
	for (const auto &user : users) {
		cleanup(user);
	}
	session->data().clearContacts();
	QueueContacts(session, contacts);
	ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
		sender.request(MTPcontacts_ResetSaved()).done([=] {
			done(true);
		}).fail([=] { done(false); }).handleAllErrors().send();
	});
	ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
		sender.request(MTPcontacts_GetContacts(MTP_long(0))).done([=](
				const MTPcontacts_Contacts &result) {
			if (result.type() != mtpc_contacts_contacts) {
				done(false);
				return;
			}
			const auto &data = result.c_contacts_contacts();
			session->data().processUsers(data.vusers());
			auto contacts = QVector<MTPInputUser>();
			for (const auto &entry : data.vcontacts().v) {
				const auto user = session->data().user(UserId(entry.c_contact().vuser_id()));
				if (!user->isSelf()) {
					contacts.push_back(user->inputUser());
					cleanup(user);
				}
			}
			session->data().clearContacts();
			QueueContacts(session, contacts);
			done(true);
		}).fail([=] { done(false); }).handleAllErrors().send();
	});
}

void ResolveFakeUnblockUsers(not_null<Main::Session*> session) {
	LoadBlocked(session, 0, std::make_shared<base::flat_set<PeerId>>());
}

void ResolveFakeChatDeletion(not_null<Main::Session*> session, PeerId id) {
	const auto cutoff = base::unixtime::now();
	const auto peer = session->data().peer(id);
	const auto remove = [=] {
		if (peer->isUser()) {
			DeleteUserHistory(session, id, cutoff);
		} else {
			ResolveFakeAction(session, [=](MTP::Sender &sender, Fn<void(bool)> done) {
				if (const auto channel = peer->asChannel()) {
					sender.request(MTPchannels_LeaveChannel(channel->inputChannel())).done([=](
							const MTPUpdates &updates) {
						session->api().applyUpdates(updates);
						done(true);
					}).fail([=] { done(false); }).handleAllErrors().send();
				} else if (const auto chat = peer->asChat()) {
					sender.request(MTPmessages_DeleteChatUser(
						MTP_flags(0), chat->inputChat(), session->user()->inputUser()
					)).done([=](const MTPUpdates &updates) {
						session->api().applyUpdates(updates);
						DeleteUserHistory(session, id, cutoff);
						done(true);
					}).fail([=] { done(false); }).handleAllErrors().send();
				}
			});
		}
		QueueUnblock(session, id);
	};
	if (session->data().peerLoaded(id)) {
		remove();
	} else {
		FindPeer(session, id, remove);
	}
	ClearLocalPeer(session, id, cutoff);
}

} // namespace FakePasscode
