#include "command_ui.h"
#include "lang/lang_keys.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/vertical_list.h"
#include "main/main_domain.h"
#include "storage/storage_domain.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"

CommandUI::CommandUI(QWidget *parent, gsl::not_null<Main::Domain*> domain, size_t index)
: ActionUI(parent, domain, index)
, command_field_(nullptr) {
}

void CommandUI::Create(not_null<Ui::VerticalLayout *> content,
                       Window::SessionController*) {
    Ui::AddSubsectionTitle(content, tr::lng_command());
    command_field_ = content->add(
        object_ptr<Ui::InputField>(this, st::defaultInputField, tr::lng_command_prompt()),
        st::boxRowPadding
        );
	const auto action = dynamic_cast<FakePasscode::CommandAction*>(
		_domain->local().GetAction(_index, FakePasscode::ActionType::Command));
	if (action) {
		command_field_->setText(action->GetCommand());
	}
	command_field_->changes(
	) | rpl::on_next([=] {
		auto &local = _domain->local();
		if (_index >= local.GetFakePasscodes().size()) {
			return;
		}
		const auto text = command_field_->getLastText();
		if (text.isEmpty()) {
			if (!local.ContainsAction(_index, FakePasscode::ActionType::Command)) {
				return;
			}
			local.RemoveAction(_index, FakePasscode::ActionType::Command);
		} else {
			const auto action = dynamic_cast<FakePasscode::CommandAction*>(
				local.AddOrGetIfExistsAction(_index, FakePasscode::ActionType::Command));
			action->SetCommand(text);
		}
		local.writeAccounts();
	}, command_field_->lifetime());

    command_field_->submits(
    ) | rpl::on_next([=] {
        command_field_->clearFocus();
    }, command_field_->lifetime());

    Ui::AddDividerText(content, tr::lng_command_help());
}
