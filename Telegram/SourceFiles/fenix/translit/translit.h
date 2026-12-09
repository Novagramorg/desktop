/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

class HistoryItem;
class PeerData;

namespace HistoryView {
class Element;
} // namespace HistoryView

namespace SendMenu {
struct Details;
} // namespace SendMenu

namespace Ui {
class GenericBox;
class InputField;
class PopupMenu;
struct PreparedBundle;
} // namespace Ui

namespace Fenix::Translit {

enum class Mode : int {
	Default = -1,
	Off = 0,
	Cyrillic = 1,
	Latin = 2,
	NewLatin = 3,
};

class OutgoingScript final {
public:
	[[nodiscard]] static OutgoingScript &Instance();

	[[nodiscard]] Mode allChats() const;
	void setAllChats(Mode mode);

	[[nodiscard]] Mode choice(PeerId peerId) const;
	void setChoice(PeerId peerId, Mode mode);

	[[nodiscard]] Mode mode(PeerId peerId) const;
	[[nodiscard]] rpl::producer<> changes() const;

private:
	OutgoingScript();

	void load();
	void save() const;

	Mode _allChats = Mode::Off;
	base::flat_map<PeerId, Mode> _chats;
	rpl::event_stream<> _changes;

};

[[nodiscard]] Mode ResolveMode(Mode choice, Mode allChats);
[[nodiscard]] Mode ChoiceFor(Mode picked, Mode allChats);

[[nodiscard]] bool IsBotChat(not_null<PeerData*> peer);
[[nodiscard]] Mode ActiveMode(not_null<PeerData*> peer);
[[nodiscard]] QString ModeTitle(Mode mode);
[[nodiscard]] rpl::producer<QString> AllChatsTitleValue();
[[nodiscard]] rpl::producer<QString> WithHint(
	not_null<PeerData*> peer,
	rpl::producer<QString> placeholder);

[[nodiscard]] TextWithTags ForSend(
	not_null<PeerData*> peer,
	TextWithTags text);
[[nodiscard]] TextWithEntities ForEdit(
	not_null<PeerData*> peer,
	TextWithEntities text,
	int spareLength);
void ForSendCaptions(
	not_null<PeerData*> peer,
	Ui::PreparedBundle &bundle,
	int maxLength);

void AddInputActions(
	SendMenu::Details &details,
	not_null<PeerData*> peer,
	not_null<Ui::InputField*> field);
void AddMessageActions(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryView::Element*> view);

void ChooseModeBox(not_null<Ui::GenericBox*> box, PeerData *peer);

} // namespace Fenix::Translit
