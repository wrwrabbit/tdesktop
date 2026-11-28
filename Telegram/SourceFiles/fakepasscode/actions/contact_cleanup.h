#pragma once

namespace Main {
class Session;
} // namespace Main

namespace FakePasscode {

void StartContactCleanup(not_null<Main::Session*> session);

} // namespace FakePasscode
