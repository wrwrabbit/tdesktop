#include "delete_actions_ui.h"
#include "lang/lang_keys.h"
#include "settings/settings_common.h"
#include "ui/widgets/buttons.h"
#include "ui/vertical_list.h"
#include "styles/style_settings.h"
#include "main/main_domain.h"
#include "storage/storage_domain.h"
#include "fakepasscode/log/fake_log.h"
#include "styles/style_menu_icons.h"
#include "window/window_session_controller.h"
#include "window/window_controller.h"
#include "ui/layers/generic_box.h"
#include "styles/style_layers.h" // st::boxLabel
#include "ui/boxes/confirm_box.h"
#include "core/application.h"

#include "fakepasscode/ptg.h"
#include "fakepasscode/actions/logout.h"

namespace {

std::shared_ptr<FakePasscode::LogoutAction> FindLogoutAction(
		not_null<Main::Domain*> domain,
		size_t index) {
	const auto &passcodes = domain->local().GetFakePasscodes();
	if (index >= passcodes.size()) {
		return nullptr;
	}
	auto result = std::shared_ptr<FakePasscode::LogoutAction>();
	auto lifetime = rpl::lifetime();
	passcodes[index].GetActions(
	) | rpl::take(1) | rpl::on_next([&](const auto actions) {
		const auto i = actions->find(FakePasscode::ActionType::Logout);
		if (i != end(*actions)) {
			result = std::dynamic_pointer_cast<FakePasscode::LogoutAction>(i->second);
		}
	}, lifetime);
	return result;
}

} // namespace

void DeleteActionsUI::Create(
		not_null<Ui::VerticalLayout*> content,
		Window::SessionController* session) {
	const auto toggled = content->lifetime().make_state<rpl::event_stream<bool>>();
	const auto button = Settings::AddButtonWithIcon(
		content,
		tr::lng_delete_actions(),
		st::settingsButton,
		{ &st::menuIconRemove }
	)->toggleOn(toggled->events_starting_with_copy(
		_domain->local().ContainsAction(_index, FakePasscode::ActionType::DeleteActions)));
	const auto expected = std::weak_ptr<FakePasscode::LogoutAction>(
		FindLogoutAction(_domain, _index));
	const auto weak = base::make_weak(this);
	const auto weakButton = base::make_weak(button);
	button->addClickHandler([=] {
		const auto action = expected.lock();
		if (!action || FindLogoutAction(_domain, _index) != action) {
			return;
		}
		if (button->toggled()) {
			FAKE_LOG(qsl("Add action DeleteActions to %1").arg(_index));
			if (action && action->HasHiddenAccounts()) {
				toggled->fire(false);
				Core::App().hideMediaView();
				const auto use = session
					? &session->window()
					: Core::App().activeWindow();
				const auto confirm = [weak, weakButton, expected, toggled](Fn<void()> hide) {
					const auto editor = weak.get();
					const auto action = expected.lock();
					if (!editor || !weakButton || !action
						|| FindLogoutAction(editor->_domain, editor->_index) != action) {
						hide();
						return;
					}
					const auto domain = editor->_domain;
					const auto index = editor->_index;
					domain->local().AddAction(index, FakePasscode::ActionType::DeleteActions);
					if (FindLogoutAction(domain, index) == action) {
						action->UpdateHiddenAccountsToLogout();
						domain->local().writeAccounts();
						PTG::FireFakePasscodeUpdates();
						if (weak && weakButton) {
							toggled->fire(true);
						}
					}
					hide();
				};
				use->show(Box([confirm](not_null<Ui::GenericBox*> box) {
					Ui::ConfirmBox(box, {
						.text = tr::lng_delete_actions_confirm(tr::now),
						.confirmed = confirm,
						.confirmText = tr::lng_box_yes(),
					});
				}));
				return;
			}
			_domain->local().AddAction(_index, FakePasscode::ActionType::DeleteActions);
		} else {
			FAKE_LOG(qsl("Remove action DeleteActions from %1").arg(_index));
			_domain->local().RemoveAction(_index, FakePasscode::ActionType::DeleteActions);
		}
		_domain->local().writeAccounts();
	});
	Ui::AddDividerText(content, tr::lng_delete_actions_help());
	Ui::AddSkip(content, st::settingsCheckboxesSkip);
}

DeleteActionsUI::DeleteActionsUI(QWidget * parent, gsl::not_null<Main::Domain*> domain, size_t index)
: ActionUI(parent, domain, index) {}
