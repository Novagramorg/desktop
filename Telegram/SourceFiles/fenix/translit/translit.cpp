/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/translit/translit.h"

#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "fenix/translit/uz_translit.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "menu/menu_send.h"
#include "settings.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace Fenix::Translit {
namespace {

using namespace UzTranslit;

enum class Action {
	Original,
	ToCyrillic,
	ToLatin,
	ToChosenLatin,
};

struct MenuItem {
	Action action = Action::Original;
	QString title;
};

constexpr Mode kModes[] = {
	Mode::Off,
	Mode::Cyrillic,
	Mode::Latin,
	Mode::NewLatin,
};

[[nodiscard]] QString FilePath() {
	return cWorkingDir() + u"tdata/fenix_translit.json"_q;
}

[[nodiscard]] QString SerializeMode(Mode mode) {
	switch (mode) {
	case Mode::Off: return u"off"_q;
	case Mode::Cyrillic: return u"cyrillic"_q;
	case Mode::Latin: return u"latin"_q;
	case Mode::NewLatin: return u"new_latin"_q;
	case Mode::Default: break;
	}
	return QString();
}

[[nodiscard]] Mode DeserializeMode(const QString &value) {
	for (const auto mode : kModes) {
		if (value == SerializeMode(mode)) {
			return mode;
		}
	}
	return Mode::Default;
}

[[nodiscard]] std::optional<Target> TargetFor(Mode mode) {
	switch (mode) {
	case Mode::Cyrillic: return Target::Cyrillic;
	case Mode::Latin: return Target::Latin;
	case Mode::NewLatin: return Target::NewLatin;
	case Mode::Off:
	case Mode::Default: break;
	}
	return std::nullopt;
}

[[nodiscard]] LatinAlphabet LatinFor(not_null<PeerData*> peer) {
	return (OutgoingScript::Instance().mode(peer->id) == Mode::NewLatin)
		? LatinAlphabet::New
		: LatinAlphabet::Current;
}

[[nodiscard]] bool IsKeptEntity(EntityType type) {
	switch (type) {
	case EntityType::Url:
	case EntityType::Email:
	case EntityType::Hashtag:
	case EntityType::Cashtag:
	case EntityType::Mention:
	case EntityType::MentionName:
	case EntityType::CustomEmoji:
	case EntityType::BotCommand:
	case EntityType::MediaTimestamp:
	case EntityType::Phone:
	case EntityType::BankCard:
	case EntityType::TonAddress:
	case EntityType::Code:
	case EntityType::Pre:
	case EntityType::FormattedDate: return true;
	default: break;
	}
	return false;
}

[[nodiscard]] bool IsKeptTag(QStringView id) {
	for (const auto tag : TextUtilities::SplitTags(id)) {
		if (tag.startsWith(Ui::InputField::kTagCode)
			|| tag == Ui::InputField::kTagIvMath
			|| tag.startsWith(Ui::InputField::kCustomDateTagStart)
			|| TextUtilities::IsMentionLink(tag)
			|| Ui::InputField::IsCustomEmojiLink(tag)) {
			return true;
		}
	}
	return false;
}

void AddRange(Ranges &ranges, int offset, int length, int textLength) {
	const auto from = std::clamp(offset, 0, textLength);
	const auto till = std::clamp(offset + length, 0, textLength);
	if (till > from) {
		ranges.push_back({ from, till });
	}
}

[[nodiscard]] Ranges KeepRanges(const TextWithEntities &text) {
	auto result = Ranges();
	const auto length = int(text.text.size());
	for (const auto &entity : text.entities) {
		if (IsKeptEntity(entity.type())) {
			AddRange(result, entity.offset(), entity.length(), length);
		}
	}
	return result;
}

[[nodiscard]] Ranges KeepRanges(const TextWithTags &text) {
	auto result = MarkdownCodeRanges(text.text);
	const auto length = int(text.text.size());
	for (const auto &tag : text.tags) {
		if (IsKeptTag(tag.id)) {
			AddRange(result, tag.offset, tag.length, length);
		}
	}
	return result;
}

[[nodiscard]] EntitiesInText RemapEntities(
		const EntitiesInText &entities,
		const Result &result) {
	auto list = EntitiesInText();
	list.reserve(entities.size());
	for (const auto &entity : entities) {
		const auto from = result.mapIndex(entity.offset());
		const auto till = result.mapIndex(entity.offset() + entity.length());
		if (till > from) {
			list.push_back(EntityInText(
				entity.type(),
				from,
				till - from,
				entity.data()));
		}
	}
	return list;
}

[[nodiscard]] TextWithTags::Tags RemapTags(
		const TextWithTags::Tags &tags,
		const Result &result) {
	auto list = TextWithTags::Tags();
	list.reserve(tags.size());
	for (const auto &tag : tags) {
		const auto from = result.mapIndex(tag.offset);
		const auto till = result.mapIndex(tag.offset + tag.length);
		if (till > from) {
			list.push_back({ from, till - from, tag.id });
		}
	}
	return list;
}

[[nodiscard]] std::optional<Result> ToTarget(
		const QString &text,
		const Ranges &keep,
		Target target) {
	if (text.isEmpty() || !IsConvertibleByChoice(text, keep)) {
		return std::nullopt;
	}
	auto result = ToScript(text, target, keep);
	if (!result.changed()) {
		return std::nullopt;
	}
	return result;
}

[[nodiscard]] std::optional<Result> Convert(
		const QString &text,
		const Ranges &keep,
		Action action,
		LatinAlphabet latin) {
	switch (action) {
	case Action::ToCyrillic: return ToCyrillic(text, keep);
	case Action::ToLatin: return ToLatin(text, latin, keep);
	case Action::ToChosenLatin: return ToLatinAlphabet(text, latin, keep);
	case Action::Original: break;
	}
	return std::nullopt;
}

[[nodiscard]] std::vector<MenuItem> ItemsFor(
		const QString &text,
		const Ranges &keep,
		LatinAlphabet chosen,
		bool byChoice) {
	const auto convertible = byChoice
		? IsConvertibleByChoice(text, keep)
		: IsConvertible(text, keep);
	if (!convertible) {
		return {};
	}
	switch (Detect(text, keep)) {
	case Script::Cyrillic:
		return { { Action::ToLatin, tr::lng_fenix_translit_to_latin(tr::now) } };
	case Script::Latin: {
		auto result = std::vector<MenuItem>{
			{ Action::ToCyrillic, tr::lng_fenix_translit_to_cyrillic(tr::now) },
		};
		if (DetectLatinAlphabet(text, keep) != chosen) {
			result.push_back({
				Action::ToChosenLatin,
				((chosen == LatinAlphabet::New)
					? tr::lng_fenix_translit_to_new_latin
					: tr::lng_fenix_translit_to_current_latin)(tr::now),
			});
		}
		return result;
	}
	case Script::None: break;
	}
	return {};
}

[[nodiscard]] bool CanConvert(not_null<HistoryItem*> item) {
	return !item->isService()
		&& !item->isSponsored()
		&& !item->originalText().empty()
		&& !item->richPage()
		&& item->computeUnavailableReason().isEmpty();
}

[[nodiscard]] std::vector<MenuItem> MessageMenuItems(
		not_null<HistoryItem*> item) {
	if (!CanConvert(item)) {
		return {};
	} else if (item->hasFenixScriptText()) {
		return {
			{ Action::Original, tr::lng_fenix_translit_original(tr::now) },
		};
	}
	const auto &text = item->originalText();
	return ItemsFor(
		text.text,
		KeepRanges(text),
		LatinFor(item->history()->peer),
		false);
}

void ApplyToMessage(not_null<HistoryItem*> item, Action action) {
	if (action == Action::Original) {
		item->setFenixScriptText({});
		return;
	} else if (!CanConvert(item)) {
		return;
	}
	const auto &original = item->originalText();
	const auto result = Convert(
		original.text,
		KeepRanges(original),
		action,
		LatinFor(item->history()->peer));
	if (result && result->changed()) {
		item->setFenixScriptText({
			result->text(),
			RemapEntities(original.entities, *result),
		});
	}
}

} // namespace

OutgoingScript &OutgoingScript::Instance() {
	static auto instance = OutgoingScript();
	return instance;
}

OutgoingScript::OutgoingScript() {
	load();
}

Mode OutgoingScript::allChats() const {
	return _allChats;
}

void OutgoingScript::setAllChats(Mode mode) {
	if (mode == Mode::Default) {
		mode = Mode::Off;
	}
	if (_allChats == mode) {
		return;
	}
	_allChats = mode;
	save();
	_changes.fire({});
}

Mode OutgoingScript::choice(PeerId peerId) const {
	const auto i = _chats.find(peerId);
	return (i != end(_chats)) ? i->second : Mode::Default;
}

void OutgoingScript::setChoice(PeerId peerId, Mode mode) {
	if (choice(peerId) == mode) {
		return;
	} else if (mode == Mode::Default) {
		_chats.remove(peerId);
	} else {
		_chats[peerId] = mode;
	}
	save();
	_changes.fire({});
}

Mode OutgoingScript::mode(PeerId peerId) const {
	return ResolveMode(choice(peerId), _allChats);
}

rpl::producer<> OutgoingScript::changes() const {
	return _changes.events();
}

void OutgoingScript::load() {
	auto file = QFile(FilePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(file.readAll(), &error);
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		return;
	}
	const auto root = document.object();
	const auto all = DeserializeMode(root.value(u"all"_q).toString());
	_allChats = (all == Mode::Default) ? Mode::Off : all;
	for (const auto &value : root.value(u"chats"_q).toArray()) {
		const auto entry = value.toObject();
		const auto peer = PeerId(
			entry.value(u"peer"_q).toString().toULongLong());
		const auto mode = DeserializeMode(entry.value(u"mode"_q).toString());
		if (peer && mode != Mode::Default) {
			_chats[peer] = mode;
		}
	}
}

void OutgoingScript::save() const {
	auto chats = QJsonArray();
	for (const auto &[peer, mode] : _chats) {
		chats.push_back(QJsonObject{
			{ u"peer"_q, QString::number(peer.value) },
			{ u"mode"_q, SerializeMode(mode) },
		});
	}
	const auto root = QJsonObject{
		{ u"all"_q, SerializeMode(_allChats) },
		{ u"chats"_q, chats },
	};
	const auto path = FilePath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto file = QFile(path);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
	}
}

Mode ResolveMode(Mode choice, Mode allChats) {
	return (choice == Mode::Default) ? allChats : choice;
}

Mode ChoiceFor(Mode picked, Mode allChats) {
	return (picked == allChats) ? Mode::Default : picked;
}

bool IsBotChat(not_null<PeerData*> peer) {
	const auto user = peer->asUser();
	return user && user->isBot();
}

Mode ActiveMode(not_null<PeerData*> peer) {
	return IsBotChat(peer)
		? Mode::Off
		: OutgoingScript::Instance().mode(peer->id);
}

QString ModeTitle(Mode mode) {
	switch (mode) {
	case Mode::Cyrillic: return tr::lng_fenix_translit_cyrillic(tr::now);
	case Mode::Latin: return tr::lng_fenix_translit_latin(tr::now);
	case Mode::NewLatin: return tr::lng_fenix_translit_new_latin(tr::now);
	case Mode::Off:
	case Mode::Default: break;
	}
	return tr::lng_fenix_translit_as_typed(tr::now);
}

rpl::producer<QString> AllChatsTitleValue() {
	return rpl::single(rpl::empty) | rpl::then(
		OutgoingScript::Instance().changes()
	) | rpl::map([] {
		switch (OutgoingScript::Instance().allChats()) {
		case Mode::Cyrillic: return tr::lng_fenix_translit_cyrillic();
		case Mode::Latin: return tr::lng_fenix_translit_latin();
		case Mode::NewLatin: return tr::lng_fenix_translit_new_latin();
		case Mode::Off:
		case Mode::Default: break;
		}
		return tr::lng_fenix_translit_as_typed();
	}) | rpl::flatten_latest();
}

rpl::producer<QString> WithHint(
		not_null<PeerData*> peer,
		rpl::producer<QString> placeholder) {
	return rpl::combine(
		std::move(placeholder),
		rpl::single(rpl::empty) | rpl::then(
			OutgoingScript::Instance().changes())
	) | rpl::map([=](const QString &text, auto) {
		const auto suffix = [&] {
			switch (ActiveMode(peer)) {
			case Mode::Cyrillic:
				return tr::lng_fenix_translit_hint_cyrillic(tr::now);
			case Mode::Latin:
			case Mode::NewLatin:
				return tr::lng_fenix_translit_hint_latin(tr::now);
			case Mode::Off:
			case Mode::Default: break;
			}
			return QString();
		}();
		return (suffix.isEmpty() || text.isEmpty())
			? text
			: (text + u" · "_q + suffix);
	});
}

TextWithTags ForSend(not_null<PeerData*> peer, TextWithTags text) {
	const auto target = TargetFor(ActiveMode(peer));
	if (!target) {
		return text;
	}
	const auto result = ToTarget(text.text, KeepRanges(text), *target);
	if (!result) {
		return text;
	}
	return { result->text(), RemapTags(text.tags, *result) };
}

TextWithEntities ForEdit(
		not_null<PeerData*> peer,
		TextWithEntities text,
		int spareLength) {
	const auto target = TargetFor(ActiveMode(peer));
	if (!target) {
		return text;
	}
	const auto result = ToTarget(text.text, KeepRanges(text), *target);
	if (!result
		|| (result->text().size() - text.text.size() > spareLength)) {
		return text;
	}
	return { result->text(), RemapEntities(text.entities, *result) };
}

void ForSendCaptions(
		not_null<PeerData*> peer,
		Ui::PreparedBundle &bundle,
		int maxLength) {
	if (!TargetFor(ActiveMode(peer))) {
		return;
	}
	for (auto &group : bundle.groups) {
		for (auto &file : group.list.files) {
			if (file.caption.empty()) {
				continue;
			}
			auto converted = ForSend(peer, file.caption);
			const auto limit = std::max(
				maxLength,
				int(file.caption.text.size()));
			if (converted.text.size() <= limit) {
				file.caption = std::move(converted);
			}
		}
	}
}

void AddInputActions(
		SendMenu::Details &details,
		not_null<PeerData*> peer,
		not_null<Ui::InputField*> field) {
	if (ActiveMode(peer) != Mode::Off) {
		return;
	}
	const auto text = field->getTextWithTags();
	if (text.text.isEmpty()) {
		return;
	}
	const auto weak = QPointer<Ui::InputField>(field.get());
	const auto items = ItemsFor(
		text.text,
		KeepRanges(text),
		LatinFor(peer),
		true);
	for (const auto &item : items) {
		const auto action = item.action;
		details.extraActions.push_back({
			.text = item.title,
			.icon = &st::menuIconFont,
			.callback = [=] {
				const auto strong = weak.data();
				if (!strong) {
					return;
				}
				const auto now = strong->getTextWithTags();
				const auto result = Convert(
					now.text,
					KeepRanges(now),
					action,
					LatinFor(peer));
				if (result && result->changed()) {
					strong->setTextWithTags(
						{ result->text(), RemapTags(now.tags, *result) },
						Ui::InputField::HistoryAction::NewEntry);
				}
			},
		});
	}
}

void AddMessageActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryView::Element*> view) {
	const auto owner = [&]() -> not_null<HistoryItem*> {
		if (const auto item = view->textItem()) {
			return item;
		}
		return view->data();
	}();
	const auto items = MessageMenuItems(owner);
	if (items.empty()) {
		return;
	}
	const auto session = &owner->history()->session();
	const auto id = owner->fullId();
	for (const auto &item : items) {
		const auto action = item.action;
		menu->addAction(item.title, [=] {
			if (const auto strong = session->data().message(id)) {
				ApplyToMessage(strong, action);
			}
		}, &st::menuIconFont);
	}
}

void ChooseModeBox(not_null<Ui::GenericBox*> box, PeerData *peer) {
	box->setTitle(tr::lng_fenix_translit_outgoing());

	const auto peerId = peer ? peer->id : PeerId();
	const auto &storage = OutgoingScript::Instance();
	const auto current = peerId ? storage.mode(peerId) : storage.allChats();

	box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			(peerId
				? tr::lng_fenix_translit_chat_about()
				: tr::lng_fenix_translit_all_chats()),
			st::boxLabel),
		st::boxRowPadding + style::margins(0, 0, 0, st::boxLittleSkip));

	const auto group = std::make_shared<Ui::RadiobuttonGroup>(int(current));
	for (const auto mode : kModes) {
		box->addRow(object_ptr<Ui::Radiobutton>(
			box,
			group,
			int(mode),
			ModeTitle(mode)));
	}
	group->setChangedCallback([=](int value) {
		auto &script = OutgoingScript::Instance();
		const auto picked = Mode(value);
		if (peerId) {
			script.setChoice(peerId, ChoiceFor(picked, script.allChats()));
		} else {
			script.setAllChats(picked);
		}
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

} // namespace Fenix::Translit
