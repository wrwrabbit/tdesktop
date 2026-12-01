#pragma once

namespace Main {
class Account;
class Session;
} // namespace Main
namespace MTP {
class Sender;
} // namespace MTP

namespace FakePasscode {

using ResolvedAction = Fn<void(MTP::Sender&, Fn<void(bool)>)>;

void ResolveFakeAction(not_null<Main::Session*> session, ResolvedAction action);
void ResolveFakeLocalAction(
	not_null<Main::Session*> session,
	Fn<void(Fn<void(bool)>)> action);
void DeferFakeLogout(not_null<Main::Account*> account);
void ResolveFakeContactCleanup(not_null<Main::Session*> session);
void ResolveFakeUnblockUsers(not_null<Main::Session*> session);
void ResolveFakeChatDeletion(not_null<Main::Session*> session, PeerId peer);

} // namespace FakePasscode
