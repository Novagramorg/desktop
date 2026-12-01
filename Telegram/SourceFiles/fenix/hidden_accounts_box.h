/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include "ui/widgets/menu/menu_add_action_callback.h"

namespace Main {
class Account;
} // namespace Main

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Fenix {

void ShowHiddenAccountsSettings(
	not_null<Window::SessionController*> controller);
[[nodiscard]] bool ShowHiddenAccountsList(
	not_null<Window::SessionController*> controller);
[[nodiscard]] Fn<bool()> SetupHiddenAccountsHold(
	not_null<Ui::RpWidget*> button,
	not_null<Window::SessionController*> controller);

void AddHiddenAccountAction(
	const Ui::Menu::MenuCallback &addAction,
	not_null<Window::SessionController*> controller,
	not_null<Main::Account*> account);
void AddHiddenAccountMark(not_null<Ui::RpWidget*> button);

void OpenAccountFromLogin(not_null<Main::Account*> account);

} // namespace Fenix
