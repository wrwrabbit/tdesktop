#include "fakepasscode/actions/fake_action_resolver.h"

#include "base/timer.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "fakepasscode/log/fake_log.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "mtproto/sender.h"

namespace FakePasscode {
namespace {

class FakeActionResolver final
	: public std::enable_shared_from_this<FakeActionResolver> {
public:
	explicit FakeActionResolver(not_null<Main::Session*> session);
	void start();
	void add(ResolvedAction action, bool network = true);
	void logout();

private:
	struct Job {
		ResolvedAction run;
		bool network = true;
		bool sent = false;
		int attempts = 0;
	};

	void pump();
	void schedule();
	void expire();
	void finish(bool logout);

	const not_null<Main::Session*> _session;
	std::unique_ptr<MTP::Sender> _sender;
	base::flat_map<int, std::shared_ptr<Job>> _jobs;
	base::Timer _deadline;
	base::Timer _logoutDeadline;
	rpl::lifetime _lifetime;
	int _nextId = 0;
	int _generation = 0;
	bool _posted = false;
	bool _waiting = false;
	bool _logout = false;
	bool _finished = false;

};

auto &Resolvers() {
	static auto result = base::flat_map<
		not_null<Main::Session*>,
		std::shared_ptr<FakeActionResolver>>();
	return result;
}

std::shared_ptr<FakeActionResolver> Resolver(
		not_null<Main::Session*> session) {
	auto &entry = Resolvers()[session];
	if (!entry) {
		entry = std::make_shared<FakeActionResolver>(session);
		entry->start();
	}
	return entry;
}

FakeActionResolver::FakeActionResolver(not_null<Main::Session*> session)
: _session(session)
, _deadline([=] { expire(); })
, _logoutDeadline([=] { finish(true); }) {
}

void FakeActionResolver::start() {
	const auto weak = weak_from_this();
	_session->account().sessionChanges(
	) | rpl::on_next([weak](Main::Session *session) {
		if (!session) {
			if (const auto strong = weak.lock()) {
				strong->finish(false);
			}
		}
	}, _lifetime);
	Core::App().settings().proxy().connectionTypeChanges(
	) | rpl::on_next([weak] {
		if (const auto strong = weak.lock()) {
			if (strong->_waiting
				&& strong->_session->mtp().dcstate() == MTP::ConnectedState) {
				strong->_waiting = false;
				strong->schedule();
			}
		}
	}, _lifetime);
}

void FakeActionResolver::add(ResolvedAction action, bool network) {
	_jobs.emplace(++_nextId, std::make_shared<Job>(Job{
		.run = std::move(action),
		.network = network,
	}));
	schedule();
}

void FakeActionResolver::logout() {
	_logout = true;
	_session->account().setHiddenMode(true);
	_logoutDeadline.callOnce(15 * 1000);
	schedule();
}

void FakeActionResolver::schedule() {
	if (_posted || _finished) {
		return;
	}
	_posted = true;
	Core::App().postponeCall([weak = weak_from_this()] {
		if (const auto strong = weak.lock()) {
			strong->_posted = false;
			strong->pump();
		}
	});
}

void FakeActionResolver::pump() {
	if (_finished) {
		return;
	} else if (_jobs.empty()) {
		finish(_logout);
		return;
	}
	const auto runnable = ranges::any_of(_jobs, [&](const auto &entry) {
		return !entry.second->sent && (!_waiting || !entry.second->network);
	});
	if (!runnable) {
		return;
	}
	if (!_sender) {
		_sender = std::make_unique<MTP::Sender>(&_session->mtp());
		_deadline.callOnce(60 * 1000);
	}
	const auto generation = _generation;
	const auto snapshot = _jobs;
	for (const auto &[id, job] : snapshot) {
		if (_finished) {
			break;
		} else if (job->sent || (_waiting && job->network)) {
			continue;
		}
		job->sent = true;
		++job->attempts;
		job->run(*_sender, [weak = weak_from_this(), id, generation](bool ok) {
			const auto strong = weak.lock();
			if (!strong || strong->_finished || strong->_generation != generation) {
				return;
			}
			const auto i = strong->_jobs.find(id);
			if (i == end(strong->_jobs)) {
				return;
			}
			if (ok) {
				strong->_jobs.erase(i);
			} else if (i->second->network
				&& strong->_session->mtp().dcstate() != MTP::ConnectedState) {
				i->second->sent = false;
				strong->_waiting = true;
			} else if (i->second->attempts < 2) {
				i->second->sent = false;
			} else {
				FAKE_LOG(qsl("Fake action request failed."));
				strong->_jobs.erase(i);
			}
			if (strong->_jobs.empty()) {
				strong->_waiting = false;
			}
			strong->schedule();
		});
	}
}

void FakeActionResolver::expire() {
	if (_finished) {
		return;
	}
	++_generation;
	_sender = nullptr;
	if (!_logout && _session->mtp().dcstate() != MTP::ConnectedState) {
		auto expired = std::vector<int>();
		for (auto &[id, job] : _jobs) {
			if (job->network) {
				job->sent = false;
				job->attempts = 0;
			} else {
				expired.push_back(id);
			}
		}
		for (const auto id : expired) {
			_jobs.remove(id);
		}
		if (_jobs.empty()) {
			finish(false);
			return;
		}
		_waiting = true;
		FAKE_LOG(qsl("Fake action requests deferred until reconnection."));
	} else {
		FAKE_LOG(qsl("Fake action execution timed out."));
		finish(_logout);
	}
}

void FakeActionResolver::finish(bool logout) {
	const auto keepAlive = shared_from_this();
	if (std::exchange(_finished, true)) {
		return;
	}
	++_generation;
	_deadline.cancel();
	_logoutDeadline.cancel();
	_sender = nullptr;
	_jobs.clear();
	_lifetime.destroy();
	Resolvers().remove(_session);
	if (logout) {
		Core::App().logoutWithChecksAndClear(&_session->account());
	}
}

} // namespace

void ResolveFakeAction(not_null<Main::Session*> session, ResolvedAction action) {
	Resolver(session)->add(std::move(action));
}

void ResolveFakeLocalAction(
		not_null<Main::Session*> session,
		Fn<void(Fn<void(bool)>)> action) {
	Resolver(session)->add([action = std::move(action)](
			MTP::Sender&,
			Fn<void(bool)> done) {
		action(std::move(done));
	}, false);
}

void DeferFakeLogout(not_null<Main::Account*> account) {
	if (const auto session = account->maybeSession()) {
		Resolver(session)->logout();
	} else {
		Core::App().logoutWithChecksAndClear(account);
	}
}

} // namespace FakePasscode
