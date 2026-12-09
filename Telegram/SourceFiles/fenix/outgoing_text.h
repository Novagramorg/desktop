/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include "base/timer.h"
#include "base/weak_ptr.h"
#include "data/data_peer_id.h"
#include "mtproto/sender.h"

class PeerData;
class QNetworkAccessManager;

namespace Iv {
struct RichPage;
} // namespace Iv

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class Show;
} // namespace Ui

namespace Fenix {

[[nodiscard]] TextWithTags ApplyDefaultTextStyle(TextWithTags text);
[[nodiscard]] TextWithTags WithAutoText(
	not_null<PeerData*> peer,
	TextWithTags text);
[[nodiscard]] std::shared_ptr<const Iv::RichPage> WithAutoText(
	not_null<PeerData*> peer,
	std::shared_ptr<const Iv::RichPage> page);
[[nodiscard]] TextWithTags PrepareForSend(
	not_null<PeerData*> peer,
	TextWithTags text);

class OutgoingTranslator final : public base::has_weak_ptr {
public:
	explicit OutgoingTranslator(not_null<Main::Session*> session);
	~OutgoingTranslator();

	[[nodiscard]] bool translateBeforeSend(
		not_null<PeerData*> peer,
		const TextWithTags &text,
		std::shared_ptr<Ui::Show> show,
		Fn<void(TextWithTags)> send);
	[[nodiscard]] bool holdRichMessage(
		not_null<PeerData*> peer,
		std::shared_ptr<Ui::Show> show);

private:
	struct Pending {
		not_null<PeerData*> peer;
		std::shared_ptr<Ui::Show> show;
		Fn<void(TextWithTags)> send;
		uint64 id = 0;
	};

	void requestGoogle(TextWithEntities source, QString lang, uint64 id);
	void requestServer(TextWithEntities source, QString lang, uint64 id);
	[[nodiscard]] bool waiting(uint64 id) const;
	void finish(TextWithTags translated);
	void fail();

	const not_null<Main::Session*> _session;
	MTP::Sender _api;
	base::Timer _timeout;
	std::unique_ptr<QNetworkAccessManager> _network;
	std::optional<Pending> _pending;
	uint64 _lastId = 0;
	mtpRequestId _requestId = 0;
	PeerId _sendOriginalPeer = 0;
	PeerId _richWarnedPeer = 0;

};

} // namespace Fenix
