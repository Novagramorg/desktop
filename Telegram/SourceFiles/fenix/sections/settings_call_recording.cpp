/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/sections/settings_call_recording.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "fenix/sections/settings_fenix.h"
#include "fenix/call_recording.h"
#include "fenix/fenix_settings.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings/settings_builder.h"
#include "settings/settings_common_session.h"
#include "storage/localimageloader.h"
#include "storage/storage_media_prepare.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "ui/vertical_list.h"
#include "window/window_session_controller.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

namespace Settings {
namespace {

using namespace Builder;

constexpr auto kKeepOptions = std::array{ 0, 7, 30, 90 };
constexpr auto kQualityOptions = std::array{
	Fenix::CallRecordingQuality::Audio,
	Fenix::CallRecordingQuality::Saver,
	Fenix::CallRecordingQuality::High,
};

[[nodiscard]] QString ControlId(const QString &name) {
	return u"novagram/"_q + name;
}

[[nodiscard]] QString KeepText(int days) {
	switch (days) {
	case 7: return tr::lng_weeks(tr::now, lt_count, 1);
	case 30: return tr::lng_months(tr::now, lt_count, 1);
	case 90: return tr::lng_months(tr::now, lt_count, 3);
	default: return tr::lng_fenix_callrec_keep_forever(tr::now);
	}
}

void KeepBox(not_null<Ui::GenericBox*> box) {
	box->setTitle(tr::lng_fenix_callrec_keep());

	const auto current = Fenix::Get().callRecordingKeepDays();
	const auto group = std::make_shared<Ui::RadiobuttonGroup>(
		ranges::contains(kKeepOptions, current) ? current : 0);
	for (const auto days : kKeepOptions) {
		box->addRow(object_ptr<Ui::Radiobutton>(
			box,
			group,
			days,
			KeepText(days)));
	}
	group->setChangedCallback([=](int days) {
		Fenix::Get().setCallRecordingKeepDays(days);
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

[[nodiscard]] QString QualityText(Fenix::CallRecordingQuality quality) {
	switch (quality) {
	case Fenix::CallRecordingQuality::Audio:
		return tr::lng_fenix_callrec_quality_audio(tr::now);
	case Fenix::CallRecordingQuality::High:
		return tr::lng_fenix_callrec_quality_high(tr::now);
	case Fenix::CallRecordingQuality::Saver:
		break;
	}
	return tr::lng_fenix_callrec_quality_saver(tr::now);
}

void QualityBox(not_null<Ui::GenericBox*> box) {
	box->setTitle(tr::lng_fenix_callrec_quality());

	const auto group = std::make_shared<Ui::RadiobuttonGroup>(
		int(Fenix::Get().callRecordingQuality()));
	for (const auto quality : kQualityOptions) {
		box->addRow(object_ptr<Ui::Radiobutton>(
			box,
			group,
			int(quality),
			QualityText(quality)));
	}
	group->setChangedCallback([=](int value) {
		Fenix::Get().setCallRecordingQuality(
			Fenix::CallRecordingQuality(value));
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

[[nodiscard]] rpl::producer<QString> RecordingsSizeValue() {
	return [](auto consumer) {
		auto result = rpl::lifetime();
		const auto guard = result.make_state<base::has_weak_ptr>();
		const auto load = [=] {
			Fenix::LoadCallRecordings(crl::guard(guard, [=](
					std::vector<Fenix::CallRecordingFile> list) {
				auto total = int64();
				for (const auto &file : list) {
					total += file.size;
				}
				consumer.put_next(list.empty()
					? QString()
					: Ui::FormatSizeText(total));
			}));
		};
		consumer.put_next(QString());
		Fenix::CallRecordingFilesChanges(
		) | rpl::on_next(load, result);
		load();
		return result;
	};
}

void BuildCallRecordingRows(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto showOther = builder.showOther();
	const auto forced = std::make_shared<rpl::event_stream<bool>>();

	builder.addSkip();
	const auto enabled = builder.addButton({
		.id = ControlId(u"call_recording"_q),
		.title = tr::lng_fenix_callrec(),
		.icon = { &st::menuIconPhone },
		.toggled = Fenix::Get().callRecordingValue(),
		.keywords = { u"call"_q, u"record"_q, u"recording"_q },
	});
	const auto automatic = builder.addButton({
		.id = ControlId(u"call_recording_auto"_q),
		.title = tr::lng_fenix_callrec_auto(),
		.icon = { &st::menuIconCallsReceive },
		.toggled = rpl::merge(
			Fenix::Get().callRecordingAutoValue(),
			forced->events()),
		.keywords = { u"call"_q, u"record"_q, u"automatic"_q },
		.shown = Fenix::Get().callRecordingValue(),
	});
	builder.addButton({
		.id = ControlId(u"call_recording_quality"_q),
		.title = tr::lng_fenix_callrec_quality(),
		.icon = { &st::menuIconVideoChat },
		.label = Fenix::Get().callRecordingQualityValue(
		) | rpl::map(QualityText),
		.onClick = [=] {
			if (controller) {
				controller->show(Box(QualityBox));
			}
		},
		.keywords = { u"call"_q, u"record"_q, u"video"_q, u"quality"_q },
		.shown = Fenix::Get().callRecordingValue(),
	});
	builder.addSkip();
	builder.addDividerText(tr::lng_fenix_callrec_about());

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_fenix_callrec_recordings());
	builder.addButton({
		.id = ControlId(u"call_recordings"_q),
		.title = tr::lng_fenix_callrec_list(),
		.icon = { &st::menuIconUnmute },
		.label = RecordingsSizeValue(),
		.onClick = [=] {
			if (showOther) {
				showOther(CallRecordingsListId());
			}
		},
		.keywords = { u"call"_q, u"recordings"_q },
	});
	builder.addButton({
		.id = ControlId(u"call_recording_keep"_q),
		.title = tr::lng_fenix_callrec_keep(),
		.icon = { &st::menuIconTTL },
		.label = Fenix::Get().callRecordingKeepDaysValue(
		) | rpl::map(KeepText),
		.onClick = [=] {
			if (controller) {
				controller->show(Box(KeepBox));
			}
		},
		.keywords = { u"call"_q, u"recordings"_q, u"keep"_q },
	});
	builder.addSkip();
	builder.addDividerText(tr::lng_fenix_callrec_keep_about());

	if (enabled) {
		enabled->toggledValue(
		) | rpl::filter([](bool now) {
			return (now != Fenix::Get().callRecording());
		}) | rpl::on_next([](bool now) {
			Fenix::Get().setCallRecording(now);
		}, enabled->lifetime());
	}
	if (automatic && controller) {
		automatic->toggledValue(
		) | rpl::filter([](bool now) {
			return (now != Fenix::Get().callRecordingAuto());
		}) | rpl::on_next([=](bool now) {
			if (!now || Fenix::Get().callRecordingWarned()) {
				Fenix::Get().setCallRecordingAuto(now);
				return;
			}
			controller->show(Box(Fenix::CallRecordingConsentBox, false, [] {
				Fenix::Get().setCallRecordingWarned(true);
				Fenix::Get().setCallRecordingAuto(true);
			}, [=] {
				forced->fire(false);
			}));
		}, automatic->lifetime());
	}
}

class CallRecordingSection final : public Section<CallRecordingSection> {
public:
	CallRecordingSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void setupContent();

};

const auto kMeta = BuildHelper({
	.id = CallRecordingSection::Id(),
	.parentId = FenixId(),
	.title = &tr::lng_fenix_callrec,
	.icon = &st::menuIconPhone,
}, [](SectionBuilder &builder) {
	BuildCallRecordingRows(builder);
});

const SectionBuildMethod kCallRecordingSection = kMeta.build;

CallRecordingSection::CallRecordingSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

rpl::producer<QString> CallRecordingSection::title() {
	return tr::lng_fenix_callrec();
}

void CallRecordingSection::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kCallRecordingSection);
	Ui::ResizeFitChild(this, content);
}

[[nodiscard]] UserData *FindUser(const Fenix::CallRecordingFile &file) {
	if (!file.sessionId || !file.userId) {
		return nullptr;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account->sessionExists()
			&& account->session().uniqueId() == file.sessionId) {
			return account->session().data().userLoaded(
				UserId(file.userId));
		}
	}
	return nullptr;
}

[[nodiscard]] uint64 NameHash(const QString &name) {
	auto result = uint64();
	for (const auto ch : name) {
		result = (result * 31 + ch.unicode()) & 0x7FFFFFFFULL;
	}
	return result;
}

class RecordingRow final : public Ui::RippleButton {
public:
	RecordingRow(
		QWidget *parent,
		Fenix::CallRecordingFile file,
		UserData *user);

protected:
	void paintEvent(QPaintEvent *e) override;
	int resizeGetHeight(int newWidth) override;

private:
	const Fenix::CallRecordingFile _file;
	UserData *_user = nullptr;
	Ui::PeerUserpicView _userpic;
	Ui::EmptyUserpic _empty;
	QString _status;

};

RecordingRow::RecordingRow(
	QWidget *parent,
	Fenix::CallRecordingFile file,
	UserData *user)
: RippleButton(parent, st::defaultRippleAnimation)
, _file(std::move(file))
, _user(user)
, _empty(
	Ui::EmptyUserpic::UserpicColor(
		Ui::EmptyUserpic::ColorIndex(NameHash(_file.name))),
	_file.name)
, _status((_file.video
		? (tr::lng_in_dlg_video(tr::now) + u" · "_q)
		: QString())
	+ QLocale().toString(_file.date.time(), QLocale::ShortFormat)
	+ u" · "_q
	+ Ui::FormatDurationText(_file.duration / 1000)
	+ u" · "_q
	+ Ui::FormatSizeText(_file.size)) {
	setAccessibleName(_file.name + u", "_q + _status);
	if (_user) {
		const auto session = &_user->session();
		session->downloaderTaskFinished(
		) | rpl::on_next([=] {
			update();
		}, lifetime());
		session->account().sessionChanges(
		) | rpl::filter([=](Main::Session *now) {
			return (now != session);
		}) | rpl::take(1) | rpl::on_next([=] {
			_user = nullptr;
			_userpic = {};
			update();
		}, lifetime());
	}
}

int RecordingRow::resizeGetHeight(int newWidth) {
	return st::peerListBoxItem.height;
}

void RecordingRow::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto &st = st::peerListBoxItem;
	p.fillRect(e->rect(), isOver() ? st::windowBgOver : st::windowBg);
	paintRipple(p, 0, 0);

	const auto photo = st.photoPosition;
	if (_user) {
		_user->paintUserpic(p, _userpic, photo.x(), photo.y(), st.photoSize);
	} else {
		_empty.paintCircle(p, photo.x(), photo.y(), width(), st.photoSize);
	}

	const auto left = st.namePosition.x();
	const auto available = std::max(width() - left - photo.x(), 0);
	p.setPen(st::contactsNameFg);
	p.setFont(st::semiboldFont);
	Ui::DrawTextLeft(
		p,
		left,
		st.namePosition.y(),
		width(),
		st::semiboldFont->elided(_file.name, available));
	p.setPen(st::contactsStatusFg);
	p.setFont(st::contactsStatusFont);
	Ui::DrawTextLeft(
		p,
		left,
		st.statusPosition.y(),
		width(),
		st::contactsStatusFont->elided(_status, available));
}

class CallRecordingsSection final
	: public Section<CallRecordingsSection> {
public:
	CallRecordingsSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;
	void fillTopBarMenu(const Ui::Menu::MenuCallback &addAction) override;

private:
	void setupContent();
	void reload();
	void fill(const std::vector<Fenix::CallRecordingFile> &list);
	void showMenu(const QString &path, bool video);
	void confirmDelete(std::vector<QString> paths, QString text);
	void saveAs(const QString &path, bool video);
	void sendToSaved(const QString &path);

	Ui::VerticalLayout *_content = nullptr;
	std::vector<QString> _paths;
	base::unique_qptr<Ui::PopupMenu> _menu;

};

CallRecordingsSection::CallRecordingsSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

rpl::producer<QString> CallRecordingsSection::title() {
	return tr::lng_fenix_callrec_list();
}

void CallRecordingsSection::fillTopBarMenu(
		const Ui::Menu::MenuCallback &addAction) {
	addAction(tr::lng_fenix_callrec_delete_all(tr::now), [=] {
		if (!_paths.empty()) {
			confirmDelete(_paths, tr::lng_fenix_callrec_delete_all_sure(
				tr::now,
				lt_number,
				QString::number(_paths.size())));
		}
	}, &st::menuIconDelete);
}

void CallRecordingsSection::setupContent() {
	_content = Ui::CreateChild<Ui::VerticalLayout>(this);
	Ui::ResizeFitChild(this, _content);

	Fenix::CallRecordingFilesChanges(
	) | rpl::on_next([=] {
		reload();
	}, lifetime());
	reload();
}

void CallRecordingsSection::reload() {
	Fenix::LoadCallRecordings(crl::guard(this, [=](
			std::vector<Fenix::CallRecordingFile> list) {
		fill(list);
	}));
}

void CallRecordingsSection::fill(
		const std::vector<Fenix::CallRecordingFile> &list) {
	_content->clear();
	_paths.clear();
	if (list.empty()) {
		Ui::AddSkip(_content, st::normalFont->height * 3);
		_content->add(
			object_ptr<Ui::FlatLabel>(
				_content,
				tr::lng_fenix_callrec_empty(),
				st::defaultFlatLabel),
			st::boxRowPadding,
			style::al_top);
		_content->resizeToWidth(width());
		return;
	}

	auto total = int64();
	for (const auto &file : list) {
		total += file.size;
		_paths.push_back(file.path);
	}
	Ui::AddDividerText(
		_content,
		rpl::single(tr::lng_fenix_callrec_count(
			tr::now,
			lt_number,
			QString::number(list.size()),
			lt_size,
			Ui::FormatSizeText(total))));

	auto day = QDate();
	for (const auto &file : list) {
		const auto date = file.date.date();
		if (date != day) {
			if (day.isValid()) {
				Ui::AddSkip(_content);
				Ui::AddDivider(_content);
			}
			Ui::AddSkip(_content);
			Ui::AddSubsectionTitle(
				_content,
				rpl::single(langDayOfMonthFull(date)));
			day = date;
		}
		const auto row = _content->add(object_ptr<RecordingRow>(
			_content,
			file,
			FindUser(file)));
		const auto path = file.path;
		const auto video = file.video;
		row->setClickedCallback([=] {
			showMenu(path, video);
		});
	}
	Ui::AddSkip(_content);
	_content->resizeToWidth(width());
}

void CallRecordingsSection::showMenu(const QString &path, bool video) {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	_menu->addAction(tr::lng_fenix_callrec_play(tr::now), [=] {
		File::Launch(path);
	}, video ? &st::menuIconVideoChat : &st::menuIconUnmute);
	_menu->addAction(tr::lng_context_save_file(tr::now), [=] {
		saveAs(path, video);
	}, &st::menuIconDownload);
	_menu->addAction(tr::lng_fenix_callrec_send_saved(tr::now), [=] {
		sendToSaved(path);
	}, &st::menuIconSavedMessages);
	_menu->addAction(tr::lng_box_delete(tr::now), [=] {
		confirmDelete({ path }, tr::lng_fenix_callrec_delete_sure(tr::now));
	}, &st::menuIconDelete);
	_menu->popup(QCursor::pos());
}

void CallRecordingsSection::confirmDelete(
		std::vector<QString> paths,
		QString text) {
	controller()->show(Ui::MakeConfirmBox({
		.text = std::move(text),
		.confirmed = [=](Fn<void()> close) {
			close();
			Fenix::DeleteCallRecordings(paths);
		},
		.confirmText = tr::lng_box_delete(),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void CallRecordingsSection::saveAs(const QString &path, bool video) {
	const auto name = QFileInfo(path).fileName();
	const auto folder = cDialogLastPath();
	const auto initial = folder.isEmpty()
		? name
		: QDir(folder).absoluteFilePath(name);
	FileDialog::GetWritePath(
		this,
		video ? tr::lng_save_video(tr::now) : tr::lng_save_audio_file(tr::now),
		(video ? u"Video (*.mp4);;"_q : u"Audio (*.m4a);;"_q)
			+ FileDialog::AllFilesFilter(),
		initial,
		crl::guard(this, [=](QString &&result) {
			if (result.isEmpty()
				|| (QFileInfo(result).absoluteFilePath()
					== QFileInfo(path).absoluteFilePath())) {
				return;
			}
			QFile::remove(result);
			if (!QFile::copy(path, result)) {
				controller()->showToast(
					tr::lng_fenix_callrec_save_failed(tr::now));
			}
		}));
}

void CallRecordingsSection::sendToSaved(const QString &path) {
	const auto session = &controller()->session();
	auto list = Storage::PrepareMediaList(
		QStringList(path),
		st::sendMediaPreviewSize,
		session->premium());
	if (list.error != Ui::PreparedList::Error::None) {
		controller()->showToast(tr::lng_fenix_callrec_save_failed(tr::now));
		return;
	}
	const auto history = session->data().history(session->user());
	session->api().sendFiles(
		std::move(list),
		SendMediaType::File,
		nullptr,
		Api::SendAction(history));
	controller()->showToast(tr::lng_fenix_callrec_sent_saved(tr::now));
}

} // namespace

Type CallRecordingId() {
	return CallRecordingSection::Id();
}

Type CallRecordingsListId() {
	return CallRecordingsSection::Id();
}

} // namespace Settings
