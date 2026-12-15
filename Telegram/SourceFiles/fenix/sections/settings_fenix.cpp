/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/sections/settings_fenix.h"

#include "fenix/sections/settings_call_recording.h"
#include "fenix/fenix_settings.h"
#include "fenix/admin_folders.h"
#include "fenix/fenix_deep_links.h"
#include "fenix/chat_lock.h"
#include "fenix/chat_lock_box.h"
#include "fenix/hidden_accounts_box.h"
#include "fenix/message_cache.h"
#include "fenix/reminder.h"
#include "fenix/saved_history.h"
#include "fenix/translit/translit.h"
#include "fenix/voice/voice_changer.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "media/audio/media_audio_track.h"
#include "base/timer.h"
#include "data/data_auto_download.h"
#include "data/data_session.h"
#include "data/data_peer.h"
#include "lang/lang_keys.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/fields/password_input.h"
#include "ui/widgets/labels.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/text/format_values.h"
#include "ui/ui_utility.h"
#include "settings/settings_builder.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "settings/settings_common.h"
#include "settings/settings_common_session.h"
#include "settings/sections/settings_main.h"
#include "ui/vertical_list.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_fenix.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_share_box.h"
#include "styles/style_widgets.h"

namespace Settings {
namespace {

using namespace Builder;

[[nodiscard]] QString ControlId(const QString &name) {
	return u"novagram/"_q + name;
}

// Every Novagram row goes through these two helpers so that each one gets a
// stable id: that is what makes it findable in settings search, highlightable
// when a tg://settings/novagram?highlight=... link is opened, and copyable as
// such a link from its own context menu.
Ui::SettingsButton *AddToggle(
		SectionBuilder &builder,
		const QString &name,
		rpl::producer<QString> title,
		const style::icon *icon,
		QStringList keywords,
		Fn<bool()> checked,
		Fn<void(bool)> set,
		rpl::producer<bool> value) {
	const auto id = ControlId(name);
	const auto controller = builder.controller();
	const auto button = builder.addButton({
		.id = id,
		.title = std::move(title),
		.icon = { icon },
		.toggled = std::move(value),
		.keywords = std::move(keywords),
	});
	if (!button) {
		return nullptr;
	}
	button->toggledValue(
	) | rpl::filter([=](bool now) {
		return (now != checked());
	}) | rpl::on_next([=](bool now) {
		set(now);
	}, button->lifetime());
	if (controller) {
		Fenix::SetupCopyDeepLink(button, controller, FenixId(), id);
	}
	return button;
}

Ui::SettingsButton *AddAction(
		SectionBuilder &builder,
		const QString &name,
		rpl::producer<QString> title,
		const style::icon *icon,
		QStringList keywords,
		Fn<void()> click,
		rpl::producer<QString> label = nullptr) {
	const auto id = ControlId(name);
	const auto controller = builder.controller();
	const auto button = builder.addButton({
		.id = id,
		.title = std::move(title),
		.icon = { icon },
		.label = std::move(label),
		.onClick = std::move(click),
		.keywords = std::move(keywords),
	});
	if (button && controller) {
		Fenix::SetupCopyDeepLink(button, controller, FenixId(), id);
	}
	return button;
}

void AddGroupTitle(SectionBuilder &builder, rpl::producer<QString> title) {
	builder.addSkip();
	builder.addSubsectionTitle(std::move(title));
}

void AddGroupCaption(SectionBuilder &builder, rpl::producer<QString> text) {
	builder.addSkip();
	builder.addDividerText(std::move(text));
}

[[nodiscard]] rpl::producer<QString> JoinedText(
		rpl::producer<QString> first,
		rpl::producer<QString> second) {
	return rpl::combine(
		std::move(first),
		std::move(second)
	) | rpl::map([](const QString &a, const QString &b) {
		return a + QChar(' ') + b;
	});
}

void BuildHeader(SectionBuilder &builder) {
	builder.add([](const WidgetContext &ctx) {
		const auto parent = ctx.container;
		const auto divider = Ui::CreateChild<Ui::BoxContentDivider>(
			parent.get());
		const auto layout = parent->add(
			object_ptr<Ui::VerticalLayout>(parent.get()));

		const auto size = st::settingsFilterIconSize;
		const auto logo = layout->add(
			object_ptr<Ui::RpWidget>(layout),
			st::settingsFilterIconPadding);
		logo->resize(size, size);
		const auto ratio = style::DevicePixelRatio();
		const auto image = logo->lifetime().make_state<QImage>(
			QImage(u":/gui/art/logo_256.png"_q).scaled(
				size * ratio,
				size * ratio,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation));
		image->setDevicePixelRatio(ratio);
		logo->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(logo);
			const auto left = (logo->width() - size) / 2;
			p.drawImage(QRect(left, 0, size, size), *image);
		}, logo->lifetime());

		layout->add(
			object_ptr<Ui::FlatLabel>(
				layout,
				tr::lng_fenix_features_about(),
				st::settingsFilterDividerLabel),
			st::settingsFilterDividerLabelPadding,
			style::al_top)->setTryMakeSimilarLines(true);

		layout->geometryValue(
		) | rpl::on_next([=](const QRect &r) {
			divider->setGeometry(r);
		}, divider->lifetime());

		return SectionBuilder::WidgetToAdd{};
	});
}

void BuildMessagesRows(SectionBuilder &builder) {
	AddGroupTitle(builder, tr::lng_fenix_section_messages());

	AddToggle(
		builder,
		u"save_deleted"_q,
		tr::lng_fenix_save_deleted_msg(),
		&st::menuIconDelete,
		{ u"deleted"_q, u"messages"_q, u"save"_q },
		[] { return Fenix::Get().saveDeletedMsg(); },
		[](bool value) { Fenix::Get().setSaveDeletedMsg(value); },
		Fenix::Get().saveDeletedMsgValue());

	AddToggle(
		builder,
		u"save_edit_history"_q,
		tr::lng_fenix_save_edit_history(),
		&st::novagramMenuIconEditHistory,
		{ u"edit"_q, u"history"_q, u"messages"_q },
		[] { return Fenix::Get().saveEditHistory(); },
		[](bool value) { Fenix::Get().setSaveEditHistory(value); },
		Fenix::Get().saveEditHistoryValue());

	AddGroupCaption(
		builder,
		JoinedText(
			tr::lng_fenix_save_deleted_msg_about(),
			tr::lng_fenix_save_edit_history_about()));
}

void AddClearSavedHistoryRow(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto session = builder.session();

	// The size of the account's saved history on its row, as on Android,
	// measured again once it is cleared, with its cache of messages.
	const auto cleared = std::make_shared<rpl::event_stream<>>();
	auto filesSize = rpl::single(rpl::empty) | rpl::then(
		cleared->events()
	) | rpl::map([=] {
		return Fenix::SavedHistorySize(session);
	});
	const auto id = ControlId(u"clear_saved_history"_q);
	const auto button = builder.addButton({
		.id = id,
		.title = tr::lng_fenix_saved_history_clear(),
		.icon = { &st::menuIconClear },
		.label = rpl::combine(
			std::move(filesSize),
			Fenix::GetMessageCache(session).sizeValue(),
			[](int64 files, int64 cache) {
				return Ui::FormatSizeText(files + cache);
			}),
		.onClick = [=] {
			if (!controller) {
				return;
			}
			controller->show(Ui::MakeConfirmBox({
				.text = tr::lng_fenix_saved_history_clear_sure(),
				.confirmed = [=](Fn<void()> close) {
					Fenix::ClearSavedHistory(session);
					cleared->fire({});
					controller->showToast(
						tr::lng_fenix_saved_history_cleared(tr::now));
					close();
				},
				.confirmText = tr::lng_fenix_deleted_messages_clear(),
				.confirmStyle = &st::attentionBoxButton,
			}));
		},
		.keywords = { u"clear"_q, u"deleted"_q, u"edit"_q, u"history"_q },
	});
	if (button && controller) {
		Fenix::SetupCopyDeepLink(button, controller, FenixId(), id);
	}
}

void BuildDataRows(SectionBuilder &builder) {
	const auto session = builder.session();

	AddGroupTitle(builder, tr::lng_fenix_section_data_storage());

	// Directly drive Telegram's own auto-download config — the same one under
	// Settings > Advanced > Automatic media download. Turning the toggle on
	// forces every type (photo/video/file/...) off for every source (private/
	// group/channel); turning it off restores the user's previous config.
	const auto apply = [=](bool stop) {
		using Full = Data::AutoDownload::Full;
		auto &settings = session->settings();
		if (stop) {
			const auto serialized = settings.autoDownload().serialize();
			Fenix::Get().setAutoDownloadBackup(
				QString::fromLatin1(serialized.toBase64()));
			settings.autoDownload() = Full::FullDisabled();
		} else {
			const auto raw = QByteArray::fromBase64(
				Fenix::Get().autoDownloadBackup().toLatin1());
			auto restored = Full();
			if (!raw.isEmpty() && restored.setFromSerialized(raw)) {
				settings.autoDownload() = std::move(restored);
			} else {
				// No backup — re-enable every source/type at the max limit.
				auto full = Full();
				for (auto s = 0; s != Data::AutoDownload::kSourcesCount; ++s) {
					for (auto t = 0; t != Data::AutoDownload::kTypesCount; ++t) {
						full.setBytesLimit(
							static_cast<Data::AutoDownload::Source>(s),
							static_cast<Data::AutoDownload::Type>(t),
							Data::AutoDownload::kMaxBytesLimit);
					}
				}
				settings.autoDownload() = std::move(full);
			}
		}
		session->saveSettingsDelayed();
	};

	AddToggle(
		builder,
		u"stop_auto_download"_q,
		tr::lng_fenix_stop_auto_download(),
		&st::menuIconDownloadOff,
		{ u"download"_q, u"auto"_q, u"media"_q, u"traffic"_q },
		[] { return Fenix::Get().stopAutoDownload(); },
		[=](bool value) {
			Fenix::Get().setStopAutoDownload(value);
			apply(value);
		},
		Fenix::Get().stopAutoDownloadValue());

	AddClearSavedHistoryRow(builder);

	AddGroupCaption(builder, tr::lng_fenix_stop_auto_download_about());
}

void BuildInterfaceRows(SectionBuilder &builder) {
	AddGroupTitle(builder, tr::lng_fenix_section_interface());

	AddToggle(
		builder,
		u"hide_folder_tabs"_q,
		tr::lng_fenix_hide_folder_tabs(),
		&st::menuIconShowInFolder,
		{ u"folder"_q, u"tabs"_q, u"filters"_q, u"hide"_q },
		[] { return Fenix::Get().hideFolderTabs(); },
		[](bool value) { Fenix::Get().setHideFolderTabs(value); },
		Fenix::Get().hideFolderTabsValue());

	AddToggle(
		builder,
		u"hide_stories"_q,
		tr::lng_fenix_hide_stories(),
		&st::menuIconStoriesArchive,
		{ u"stories"_q, u"hide"_q },
		[] { return Fenix::Get().hideStories(); },
		[](bool value) { Fenix::Get().setHideStories(value); },
		Fenix::Get().hideStoriesValue());

	AddToggle(
		builder,
		u"avatar_opens_profile"_q,
		tr::lng_fenix_avatar_profile(),
		&st::menuIconProfile,
		{ u"avatar"_q, u"profile"_q, u"userpic"_q },
		[] { return Fenix::Get().avatarOpensProfile(); },
		[](bool value) { Fenix::Get().setAvatarOpensProfile(value); },
		Fenix::Get().avatarOpensProfileValue());

	AddToggle(
		builder,
		u"show_seconds"_q,
		tr::lng_fenix_show_seconds(),
		&st::menuIconReschedule,
		{ u"seconds"_q, u"time"_q, u"clock"_q },
		[] { return Fenix::Get().showSeconds(); },
		[](bool value) { Fenix::Get().setShowSeconds(value); },
		Fenix::Get().showSecondsValue());

	AddGroupCaption(builder, tr::lng_fenix_avatar_profile_about());
}

void BuildSendingRows(SectionBuilder &builder) {
	const auto controller = builder.controller();

	AddGroupTitle(builder, tr::lng_fenix_section_sending());

	AddToggle(
		builder,
		u"confirm_voice"_q,
		tr::lng_fenix_confirm_voice_toggle(),
		&st::menuIconUnmute,
		{ u"confirm"_q, u"voice"_q },
		[] { return Fenix::Get().confirmVoice(); },
		[](bool value) { Fenix::Get().setConfirmVoice(value); },
		Fenix::Get().confirmVoiceValue());

	AddToggle(
		builder,
		u"confirm_sticker"_q,
		tr::lng_fenix_confirm_sticker_toggle(),
		&st::menuIconStickers,
		{ u"confirm"_q, u"sticker"_q },
		[] { return Fenix::Get().confirmSticker(); },
		[](bool value) { Fenix::Get().setConfirmSticker(value); },
		Fenix::Get().confirmStickerValue());

	AddToggle(
		builder,
		u"confirm_gif"_q,
		tr::lng_fenix_confirm_gif_toggle(),
		&st::menuIconGif,
		{ u"confirm"_q, u"gif"_q },
		[] { return Fenix::Get().confirmGif(); },
		[](bool value) { Fenix::Get().setConfirmGif(value); },
		Fenix::Get().confirmGifValue());

	const auto id = ControlId(u"translit_outgoing"_q);
	const auto button = builder.addButton({
		.id = id,
		.title = tr::lng_fenix_translit_outgoing(),
		.icon = { &st::menuIconFont },
		.label = Fenix::Translit::AllChatsTitleValue(),
		.onClick = [=] {
			if (controller) {
				controller->show(
					Box(Fenix::Translit::ChooseModeBox, nullptr));
			}
		},
		.keywords = {
			u"latin"_q,
			u"cyrillic"_q,
			u"alphabet"_q,
			u"translit"_q,
			u"uzbek"_q,
		},
	});
	if (button && controller) {
		Fenix::SetupCopyDeepLink(button, controller, FenixId(), id);
	}

	AddGroupCaption(builder, tr::lng_fenix_translit_about());
}

// The voice changer, as on Android: the row names the chosen effect and
// opens the same list as a right click on the microphone button.
void BuildVoiceAndCallsRows(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto showOther = builder.showOther();

	AddGroupTitle(builder, tr::lng_fenix_section_voice_calls());

	const auto id = ControlId(u"voice_changer"_q);
	const auto button = builder.addButton({
		.id = id,
		.title = tr::lng_fenix_voice_changer(),
		.icon = { &st::menuIconCustomize },
		.label = Fenix::Voice::ChosenTitleValue(),
		.onClick = [=] {
			if (controller) {
				controller->show(Box(Fenix::Voice::VoiceChangerBox));
			}
		},
		.keywords = { u"voice"_q, u"changer"_q, u"effect"_q, u"robot"_q },
	});
	if (button && controller) {
		Fenix::SetupCopyDeepLink(button, controller, FenixId(), id);
	}

	const auto callsId = ControlId(u"voice_changer_calls"_q);
	const auto calls = builder.addButton({
		.id = callsId,
		.title = tr::lng_fenix_voice_changer_in_calls(),
		.icon = { &st::menuIconCallsReceive },
		.label = Fenix::Voice::CallTitleValue(),
		.onClick = [=] {
			if (controller) {
				controller->show(
					Box(Fenix::Voice::CallVoiceChangerBox, false));
			}
		},
		.keywords = { u"voice"_q, u"changer"_q, u"call"_q, u"robot"_q },
	});
	if (calls && controller) {
		Fenix::SetupCopyDeepLink(calls, controller, FenixId(), callsId);
	}

	const auto recordingId = ControlId(u"call_recording_section"_q);
	const auto recording = builder.addButton({
		.id = recordingId,
		.title = tr::lng_fenix_callrec(),
		.icon = { &st::menuIconPhone },
		.label = Fenix::Get().callRecordingValue(
		) | rpl::map([](bool on) {
			return on
				? tr::lng_fenix_callrec_on(tr::now)
				: tr::lng_fenix_callrec_off(tr::now);
		}),
		.onClick = [=] {
			if (showOther) {
				showOther(CallRecordingId());
			}
		},
		.keywords = { u"call"_q, u"record"_q, u"recording"_q },
	});
	if (recording && controller) {
		Fenix::SetupCopyDeepLink(
			recording,
			controller,
			FenixId(),
			recordingId);
	}

	AddGroupCaption(
		builder,
		JoinedText(
			tr::lng_fenix_voice_changer_about(),
			tr::lng_fenix_callrec_about()));
}

void FenixAutoAnswerTextBox(not_null<Ui::GenericBox*> box) {
	box->setTitle(tr::lng_fenix_auto_answer_text());

	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::shareComment,
		Ui::InputField::Mode::MultiLine,
		tr::lng_fenix_auto_answer_placeholder()));
	field->setText(Fenix::Get().autoAnswerText());
	field->setMaxLength(4096);
	box->setFocusCallback([=] { field->setFocusFast(); });

	box->addButton(tr::lng_settings_save(), [=] {
		Fenix::Get().setAutoAnswerText(field->getLastText());
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void AddAutoAnswerRows(SectionBuilder &builder) {
	const auto controller = builder.controller();

	AddToggle(
		builder,
		u"auto_answer"_q,
		tr::lng_fenix_auto_answer(),
		&st::menuIconReply,
		{ u"auto"_q, u"answer"_q, u"reply"_q },
		[] { return Fenix::Get().autoAnswer(); },
		[](bool value) { Fenix::Get().setAutoAnswer(value); },
		Fenix::Get().autoAnswerValue());

	AddAction(
		builder,
		u"auto_answer_text"_q,
		tr::lng_fenix_auto_answer_text(),
		&st::menuIconEdit,
		{ u"auto"_q, u"answer"_q, u"text"_q },
		[=] {
			if (controller) {
				controller->show(Box(FenixAutoAnswerTextBox));
			}
		},
		Fenix::Get().autoAnswerTextValue(
		) | rpl::map([](const QString &text) {
			return text.simplified();
		}));
}

void FenixReminderDelayBox(not_null<Ui::GenericBox*> box) {
	box->setTitle(tr::lng_fenix_reminder_delay());

	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::defaultInputField,
		tr::lng_fenix_reminder_delay_ph()));
	field->setText(QString::number(Fenix::Get().messageReminderDelay()));
	box->setFocusCallback([=] { field->setFocusFast(); });

	box->addButton(tr::lng_settings_save(), [=] {
		const auto minutes = field->getLastText().trimmed().toInt();
		Fenix::Get().setMessageReminderDelay(minutes > 0 ? minutes : 5);
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

[[nodiscard]] QString ReminderSoundName(Fenix::ReminderSound sound) {
	switch (sound) {
	case Fenix::ReminderSound::Alarm:
		return tr::lng_fenix_reminder_sound_alarm(tr::now);
	case Fenix::ReminderSound::Ringtone:
		return tr::lng_fenix_reminder_sound_ringtone(tr::now);
	case Fenix::ReminderSound::Signal:
		return tr::lng_fenix_reminder_sound_signal(tr::now);
	case Fenix::ReminderSound::Notification:
		break;
	}
	return tr::lng_fenix_reminder_sound_notification(tr::now);
}

// Chosen like on Android: picking a sound saves it and plays it for a short
// listen, which stops with the box.
void FenixReminderSoundBox(
		not_null<Ui::GenericBox*> box,
		not_null<Main::Session*> session) {
	constexpr auto kPreviewDuration = crl::time(2500);

	box->setTitle(tr::lng_fenix_reminder_sound());

	const auto group = std::make_shared<Ui::RadiobuttonGroup>(
		int(Fenix::Get().messageReminderSound()));
	for (const auto sound : {
			Fenix::ReminderSound::Notification,
			Fenix::ReminderSound::Alarm,
			Fenix::ReminderSound::Ringtone,
			Fenix::ReminderSound::Signal }) {
		box->addRow(object_ptr<Ui::Radiobutton>(
			box,
			group,
			int(sound),
			ReminderSoundName(sound)));
	}

	const auto preview = box->lifetime().make_state<
		std::unique_ptr<Media::Audio::Track>>();
	const auto stop = box->lifetime().make_state<base::Timer>([=] {
		*preview = nullptr;
	});
	group->setChangedCallback([=](int value) {
		const auto sound = Fenix::ReminderSound(value);
		Fenix::Get().setMessageReminderSound(sound);
		*preview = Fenix::PreviewReminderSound(&session->data(), sound);
		stop->callOnce(kPreviewDuration);
	});

	box->addButton(tr::lng_box_ok(), [=] { box->closeBox(); });
}

void AddReminderRows(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto session = builder.session();

	AddToggle(
		builder,
		u"reminder"_q,
		tr::lng_fenix_reminder(),
		&st::menuIconNotifications,
		{ u"reminder"_q, u"unread"_q },
		[] { return Fenix::Get().messageReminder(); },
		[](bool value) { Fenix::Get().setMessageReminder(value); },
		Fenix::Get().messageReminderValue());

	AddAction(
		builder,
		u"reminder_delay"_q,
		tr::lng_fenix_reminder_delay(),
		&st::menuIconTimer,
		{ u"reminder"_q, u"delay"_q, u"minutes"_q },
		[=] {
			if (controller) {
				controller->show(Box(FenixReminderDelayBox));
			}
		},
		Fenix::Get().messageReminderDelayValue(
		) | rpl::map([](int minutes) {
			return QString::number(minutes);
		}));

	const auto soundId = ControlId(u"reminder_sound"_q);
	const auto sound = builder.addButton({
		.id = soundId,
		.title = tr::lng_fenix_reminder_sound(),
		.icon = { &st::menuIconSoundSelect },
		.label = Fenix::Get().messageReminderSoundValue(
		) | rpl::map(ReminderSoundName),
		.onClick = [=] {
			if (controller) {
				controller->show(Box(FenixReminderSoundBox, session));
			}
		},
		.keywords = { u"reminder"_q, u"sound"_q, u"alarm"_q },
	});
	if (sound && controller) {
		Fenix::SetupCopyDeepLink(sound, controller, FenixId(), soundId);
	}
}

void BuildAutomationRows(SectionBuilder &builder) {
	AddGroupTitle(builder, tr::lng_fenix_section_auto());
	AddAutoAnswerRows(builder);
	AddReminderRows(builder);
	AddGroupCaption(
		builder,
		JoinedText(
			tr::lng_fenix_auto_answer_about(),
			tr::lng_fenix_reminder_about()));
}

void AddChatLockRow(SectionBuilder &builder) {
	const auto controller = builder.controller();

	AddAction(
		builder,
		u"chat_lock_password"_q,
		tr::lng_fenix_chat_lock_section(),
		&st::menuIconLock,
		{ u"lock"_q, u"password"_q, u"passcode"_q },
		[=] {
			if (!controller) {
				return;
			}
			controller->show(Box(Fenix::ChatLockCommonPasswordBox, [=] {
				controller->showToast(
					tr::lng_fenix_chat_lock_changed(tr::now));
			}));
		});
}

void AddHiddenAccountsRow(SectionBuilder &builder) {
	const auto controller = builder.controller();

	AddAction(
		builder,
		u"hidden_accounts"_q,
		tr::lng_fenix_hidden_accounts(),
		&st::menuIconUserHide,
		{ u"hidden"_q, u"hide"_q, u"accounts"_q },
		[=] {
			if (controller) {
				Fenix::ShowHiddenAccountsSettings(controller);
			}
		});
}

void BuildPrivacyRows(SectionBuilder &builder) {
	AddGroupTitle(builder, tr::lng_fenix_section_privacy());

	AddToggle(
		builder,
		u"ghost_mode"_q,
		tr::lng_fenix_ghost_mode(),
		&st::novagramMenuIconGhost,
		{ u"ghost"_q, u"offline"_q, u"online"_q, u"stealth"_q },
		[] { return Fenix::Get().ghostMode(); },
		[](bool value) { Fenix::Get().setGhostMode(value); },
		Fenix::Get().ghostModeValue());

	AddToggle(
		builder,
		u"story_ghost"_q,
		tr::lng_fenix_story_ghost(),
		&st::menuIconStealth,
		{ u"stories"_q, u"ghost"_q, u"anonymous"_q, u"stealth"_q },
		[] { return Fenix::Get().ghostStory(); },
		[](bool value) { Fenix::Get().setGhostStory(value); },
		Fenix::Get().ghostStoryValue());

	AddChatLockRow(builder);
	AddHiddenAccountsRow(builder);

	AddGroupCaption(builder, tr::lng_fenix_ghost_mode_about());
}

void ShowAdminFoldersResult(
		not_null<Window::SessionController*> controller,
		const Fenix::AdminFolders::Result &result) {
	auto lines = QStringList();
	if (!result.blocked.isEmpty()) {
		lines.push_back(result.blocked);
	}
	for (const auto &[title, kept] : result.truncated) {
		lines.push_back(tr::lng_fenix_admin_folders_truncated(
			tr::now,
			lt_folder,
			title,
			lt_chats,
			QString::number(kept)));
	}
	if (result.failed) {
		lines.push_back(tr::lng_fenix_admin_folders_failed(tr::now));
	}
	if (lines.isEmpty()) {
		controller->showToast(tr::lng_fenix_admin_folders_updated(tr::now));
		return;
	}
	controller->show(Ui::MakeInformBox({
		.text = lines.join(u"\n\n"_q),
		.title = tr::lng_fenix_admin_folders(),
	}));
}

// The folders are written to the Telegram account, not to this computer:
// they show on every device of it. So the switch only asks first, and moves
// once they are really made or removed.
void BuildAdminFoldersRows(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto folders = &Fenix::GetAdminFolders(builder.session());
	const auto forced = std::make_shared<rpl::event_stream<bool>>();

	const auto toggleId = ControlId(u"admin_folders"_q);
	const auto toggle = builder.addButton({
		.id = toggleId,
		.title = tr::lng_fenix_admin_folders(),
		.icon = { &st::menuIconAdmin },
		.toggled = rpl::merge(folders->enabledValue(), forced->events()),
		.keywords = {
			u"folders"_q,
			u"admin"_q,
			u"groups"_q,
			u"channels"_q,
		},
	});
	const auto refreshId = ControlId(u"admin_folders_refresh"_q);
	// Settings search lists a row whether it is shown or not (it has no
	// controller): offer Refresh there only while there is something to
	// refresh, or the result would lead to a hidden row.
	const auto refresh = (controller || folders->enabled())
		? builder.addButton({
			.id = refreshId,
			.title = tr::lng_fenix_admin_folders_refresh(),
			.icon = { &st::menuIconRestore },
			.keywords = { u"folders"_q, u"admin"_q, u"refresh"_q },
			.shown = folders->enabledValue(),
		})
		: nullptr;

	if (!controller || !toggle || !refresh) {
		return;
	}
	Fenix::SetupCopyDeepLink(toggle, controller, FenixId(), toggleId);
	Fenix::SetupCopyDeepLink(refresh, controller, FenixId(), refreshId);

	// Back to what is on the account.
	const auto sync = [=] {
		forced->fire_copy(folders->enabled());
	};
	const auto report = crl::guard(toggle, [=](
			Fenix::AdminFolders::Result result) {
		sync();
		ShowAdminFoldersResult(controller, result);
	});
	const auto ask = [=](bool on) {
		auto box = Ui::MakeConfirmBox({
			.text = (on
				? tr::lng_fenix_admin_folders_info()
				: tr::lng_fenix_admin_folders_remove()),
			.confirmed = [=](Fn<void()> close) {
				close();
				// Not from inside the box: a result shown at once would
				// replace it while its button handler is still running.
				crl::on_main(toggle, [=] {
					if (on) {
						folders->enable(report);
					} else {
						folders->disable(crl::guard(toggle, sync));
					}
				});
			},
			.confirmText = (on ? tr::lng_continue() : tr::lng_box_remove()),
			.title = tr::lng_fenix_admin_folders(),
		});
		box->boxClosing() | rpl::on_next(sync, box->lifetime());
		controller->show(std::move(box));
	};
	toggle->toggledValue(
	) | rpl::filter([=](bool now) {
		return (now != folders->enabled());
	}) | rpl::on_next([=](bool now) {
		if (folders->busy()) {
			sync();
		} else {
			ask(now);
		}
	}, toggle->lifetime());

	refresh->addClickHandler([=] {
		if (!folders->busy()) {
			folders->refresh(report);
		}
	});

	// Every operation is a chain of requests and a second one is refused
	// while it runs: grey the rows out meanwhile, so a click that does
	// nothing does not look like a broken button.
	folders->busyValue(
	) | rpl::on_next([=](bool busy) {
		const auto color = busy
			? std::make_optional(st::windowSubTextFg->c)
			: std::optional<QColor>();
		for (const auto button : { toggle, refresh }) {
			button->setDisabled(busy);
			button->setColorOverride(color);
		}
	}, toggle->lifetime());
}

void BuildGroupsAndChannelsRows(SectionBuilder &builder) {
	AddGroupTitle(builder, tr::lng_fenix_section_groups_channels());

	AddToggle(
		builder,
		u"auto_accept_join"_q,
		tr::lng_fenix_auto_accept_join(),
		&st::menuIconInvite,
		{ u"join"_q, u"requests"_q, u"accept"_q, u"channels"_q },
		[] { return Fenix::Get().autoAcceptJoin(); },
		[](bool value) { Fenix::Get().setAutoAcceptJoin(value); },
		Fenix::Get().autoAcceptJoinValue());

	BuildAdminFoldersRows(builder);

	AddGroupCaption(builder, tr::lng_fenix_groups_channels_about());
}

class FenixSection : public Section<FenixSection> {
public:
	FenixSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void setupContent();
};

const auto kMeta = BuildHelper({
	.id = FenixSection::Id(),
	.parentId = MainId(),
	.title = &tr::lng_fenix_features,
	.icon = &st::menuIconShowInFolder,
}, [](SectionBuilder &builder) {
	BuildHeader(builder);
	BuildPrivacyRows(builder);
	BuildMessagesRows(builder);
	BuildSendingRows(builder);
	BuildVoiceAndCallsRows(builder);
	BuildAutomationRows(builder);
	BuildInterfaceRows(builder);
	BuildDataRows(builder);
	BuildGroupsAndChannelsRows(builder);
});

const SectionBuildMethod kFenixSection = kMeta.build;

FenixSection::FenixSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

rpl::producer<QString> FenixSection::title() {
	return tr::lng_fenix_features();
}

void FenixSection::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kFenixSection);
	Ui::ResizeFitChild(this, content);
}

} // namespace

Type FenixId() {
	return FenixSection::Id();
}

} // namespace Settings
