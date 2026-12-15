/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/outgoing_text.h"

#include "api/api_text_entities.h"
#include "data/data_peer.h"
#include "fenix/auto_text.h"
#include "fenix/auto_translate.h"
#include "fenix/fenix_settings.h"
#include "fenix/translit/translit.h"
#include "iv/iv_rich_page.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/show.h"
#include "ui/widgets/fields/input_field.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonParseError>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Fenix {
namespace {

constexpr auto kTranslateTimeout = 30 * crl::time(1000);
constexpr auto kGoogleTimeout = 12000;

[[nodiscard]] std::optional<QString> ParseGoogleTranslation(
		const QByteArray &bytes) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(bytes, &error);
	if (error.error != QJsonParseError::NoError
		|| !document.isArray()
		|| document.array().isEmpty()
		|| !document.array().at(0).isArray()) {
		return std::nullopt;
	}
	auto result = QString();
	for (const auto &segment : document.array().at(0).toArray()) {
		const auto parts = segment.toArray();
		if (!parts.isEmpty() && parts.at(0).isString()) {
			result += parts.at(0).toString();
		}
	}
	if (result.trimmed().isEmpty()) {
		return std::nullopt;
	}
	return result;
}

[[nodiscard]] QString DefaultTextStyleTag(TextStyle style) {
	switch (style) {
	case TextStyle::Bold: return Ui::InputField::kTagBold;
	case TextStyle::Italic: return Ui::InputField::kTagItalic;
	case TextStyle::Mono: return Ui::InputField::kTagCode;
	case TextStyle::Strike: return Ui::InputField::kTagStrikeOut;
	case TextStyle::Underline: return Ui::InputField::kTagUnderline;
	case TextStyle::Spoiler: return Ui::InputField::kTagSpoiler;
	case TextStyle::Quote: return Ui::InputField::kTagBlockquote;
	default: return QString();
	}
}

} // namespace

TextWithTags ApplyDefaultTextStyle(TextWithTags text) {
	const auto style = Get().textStyle();
	if (style == TextStyle::None || text.text.isEmpty()) {
		return text;
	}
	text.tags.clear();
	const auto id = DefaultTextStyleTag(style);
	if (!id.isEmpty()) {
		text.tags.push_back({ 0, int(text.text.size()), id });
	}
	return text;
}

TextWithTags WithAutoText(not_null<PeerData*> peer, TextWithTags text) {
	if (text.text.trimmed().isEmpty()) {
		return text;
	}
	const auto signature = GetAutoText().get(peer->id);
	if (signature.text.isEmpty()) {
		return text;
	}
	const auto base = int(text.text.size());
	text.text += signature.text;
	for (auto tag : signature.tags) {
		tag.offset += base;
		text.tags.push_back(std::move(tag));
	}
	return text;
}

std::shared_ptr<const Iv::RichPage> WithAutoText(
		not_null<PeerData*> peer,
		std::shared_ptr<const Iv::RichPage> page) {
	if (!page) {
		return page;
	}
	const auto signature = GetAutoText().get(peer->id);
	if (signature.text.trimmed().isEmpty()) {
		return page;
	}
	const auto session = &peer->session();
	const auto keepFormatting = session->premium()
		|| Iv::RichPageUsesPremiumFormatting(*page);
	auto blocks = keepFormatting
		? Iv::SplitTextIntoRichPage(signature).blocks
		: Iv::SplitTextIntoRichPage(
			TextWithEntities{ signature.text }).blocks;
	if (blocks.empty()) {
		return page;
	}
	auto result = std::make_shared<Iv::RichPage>(*page);
	result->blocks.insert(
		end(result->blocks),
		std::make_move_iterator(begin(blocks)),
		std::make_move_iterator(end(blocks)));
	const auto limits = Iv::ResolveRichMessageLimits(session);
	if (Iv::ValidateRichMessage(*result, limits)) {
		return page;
	}
	return result;
}

TextWithTags PrepareForSend(not_null<PeerData*> peer, TextWithTags text) {
	return WithAutoText(peer, Translit::ForSend(peer, std::move(text)));
}

OutgoingTranslator::OutgoingTranslator(not_null<Main::Session*> session)
: _session(session)
, _api(&session->mtp())
, _timeout([=] { fail(); }) {
}

OutgoingTranslator::~OutgoingTranslator() {
	_pending = std::nullopt;
	_network = nullptr;
}

bool OutgoingTranslator::translateBeforeSend(
		not_null<PeerData*> peer,
		const TextWithTags &text,
		std::shared_ptr<Ui::Show> show,
		Fn<void(TextWithTags)> send) {
	if (_pending) {
		return true;
	} else if (_sendOriginalPeer == peer->id) {
		_sendOriginalPeer = 0;
		return false;
	}
	const auto lang = GetAutoTranslate().getLang(peer->id);
	if (lang.isEmpty() || text.text.trimmed().isEmpty()) {
		return false;
	}
	const auto id = ++_lastId;
	_pending = Pending{
		.peer = peer,
		.show = std::move(show),
		.send = std::move(send),
		.id = id,
	};
	_pending->show->showToast(tr::lng_fenix_auto_translate_progress(tr::now));
	_timeout.callOnce(kTranslateTimeout);
	requestGoogle({
		text.text,
		TextUtilities::ConvertTextTagsToEntities(text.tags),
	}, lang, id);
	return true;
}

bool OutgoingTranslator::holdRichMessage(
		not_null<PeerData*> peer,
		std::shared_ptr<Ui::Show> show) {
	if (GetAutoTranslate().getLang(peer->id).isEmpty()) {
		return false;
	} else if (base::take(_richWarnedPeer) == peer->id) {
		return false;
	}
	_richWarnedPeer = peer->id;
	show->showToast(tr::lng_fenix_auto_translate_rich(tr::now));
	return true;
}

void OutgoingTranslator::requestGoogle(
		TextWithEntities source,
		QString lang,
		uint64 id) {
	if (!_network) {
		_network = std::make_unique<QNetworkAccessManager>();
	}
	// WHY: Google answers fast but drops formatting; when it fails the
	// Telegram server translates, which keeps it and works where Google is not.
	const auto url = QUrl(u"https://translate.googleapis.com/translate_a/single"
		"?client=gtx&sl=auto&dt=t&ie=UTF-8&oe=UTF-8&tl=%1&q=%2"_q
		.arg(QString::fromLatin1(QUrl::toPercentEncoding(lang)))
		.arg(QString::fromLatin1(QUrl::toPercentEncoding(source.text))));
	if (!url.isValid()) {
		requestServer(std::move(source), std::move(lang), id);
		return;
	}
	auto request = QNetworkRequest(url);
	request.setTransferTimeout(kGoogleTimeout);
	request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
	const auto reply = _network->get(request);
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		reply->deleteLater();
		if (!waiting(id)) {
			return;
		}
		const auto translated = (reply->error() == QNetworkReply::NoError)
			? ParseGoogleTranslation(reply->readAll())
			: std::nullopt;
		if (translated) {
			finish({ *translated, {} });
		} else {
			requestServer(source, lang, id);
		}
	});
}

void OutgoingTranslator::requestServer(
		TextWithEntities source,
		QString lang,
		uint64 id) {
	auto text = QVector<MTPTextWithEntities>(1, MTP_textWithEntities(
		MTP_string(source.text),
		Api::EntitiesToMTP(
			_session,
			source.entities,
			Api::ConvertOption::SkipLocal)));
	_requestId = _api.request(MTPmessages_TranslateText(
		MTP_flags(MTPmessages_TranslateText::Flag::f_text),
		MTP_inputPeerEmpty(),
		MTPVector<MTPint>(),
		MTP_vector<MTPTextWithEntities>(std::move(text)),
		MTP_string(lang),
		MTPstring() // tone
	)).done([=](const MTPmessages_TranslatedText &result) {
		_requestId = 0;
		if (!waiting(id)) {
			return;
		}
		const auto &list = result.data().vresult().v;
		if (list.isEmpty()) {
			fail();
			return;
		}
		const auto &first = list.front().data();
		finish({
			qs(first.vtext()),
			TextUtilities::ConvertEntitiesToTextTags(
				Api::EntitiesFromMTP(_session, first.ventities().v)),
		});
	}).fail([=] {
		_requestId = 0;
		if (waiting(id)) {
			fail();
		}
	}).send();
}

bool OutgoingTranslator::waiting(uint64 id) const {
	return _pending && (_pending->id == id);
}

void OutgoingTranslator::finish(TextWithTags translated) {
	_timeout.cancel();
	const auto pending = base::take(_pending);
	if (!pending) {
		return;
	}
	pending->send(PrepareForSend(pending->peer, std::move(translated)));
}

void OutgoingTranslator::fail() {
	_timeout.cancel();
	if (_requestId) {
		_api.request(base::take(_requestId)).cancel();
	}
	const auto pending = base::take(_pending);
	if (!pending) {
		return;
	}
	// The next Send in this chat sends the typed text as is.
	_sendOriginalPeer = pending->peer->id;
	pending->show->showToast(tr::lng_fenix_auto_translate_failed(tr::now));
}

} // namespace Fenix
