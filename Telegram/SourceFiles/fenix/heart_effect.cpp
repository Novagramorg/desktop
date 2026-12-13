/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/heart_effect.h"

#include "api/api_common.h"
#include "data/data_message_reactions.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "main/main_session.h"
#include "settings.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>

namespace Fenix {
namespace {

[[nodiscard]] QString FilePath() {
	return cWorkingDir() + u"tdata/fenix_hearteffect.json"_q;
}

[[nodiscard]] EffectId FreeHeartEffect(not_null<Main::Session*> session) {
	auto &reactions = session->data().reactions();
	const auto &list = reactions.list(Data::Reactions::Type::Effects);
	if (list.empty()) {
		reactions.refreshEffects();
		return EffectId();
	}
	const auto heart = QString(QChar(0x2764));
	auto fallback = EffectId();
	for (const auto &effect : list) {
		if (effect.premium) {
			continue;
		}
		const auto emoji = QString(effect.title).remove(QChar(0xFE0F));
		if (emoji == heart) {
			return effect.id.custom();
		} else if (!fallback && emoji.startsWith(heart)) {
			fallback = effect.id.custom();
		}
	}
	return fallback;
}

} // namespace

HeartEffect &HeartEffect::Instance() {
	static HeartEffect instance;
	return instance;
}

HeartEffect::HeartEffect() {
	load();
}

bool HeartEffect::isEnabled(PeerId peerId) const {
	return _chats.contains(peerId);
}

bool HeartEffect::toggle(PeerId peerId) {
	const auto enabled = !_chats.remove(peerId);
	if (enabled) {
		_chats.emplace(peerId);
	}
	save();
	return enabled;
}

void HeartEffect::load() {
	auto file = QFile(FilePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	auto error = QJsonParseError();
	const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
	if (error.error != QJsonParseError::NoError || !doc.isArray()) {
		return;
	}
	for (const auto &value : doc.array()) {
		if (const auto peer = PeerId(value.toString().toULongLong())) {
			_chats.emplace(peer);
		}
	}
}

void HeartEffect::save() const {
	auto array = QJsonArray();
	for (const auto &peer : _chats) {
		array.push_back(QString::number(peer.value));
	}
	const auto path = FilePath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto file = QFile(path);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		file.write(QJsonDocument(array).toJson(QJsonDocument::Compact));
	}
}

bool HeartEffectOffered(not_null<PeerData*> peer) {
	// WHY: the server takes a message effect only in a one-to-one chat and
	// refuses the whole message anywhere else; Saved Messages and bots have
	// nobody to see it.
	return peer->isUser() && !peer->isSelf() && !peer->isBot();
}

void AddHeartEffect(
		not_null<History*> history,
		const TextWithTags &text,
		Api::SendOptions &options) {
	const auto peer = history->peer;
	if (options.effectId
		|| options.scheduled
		|| options.shortcutId
		|| text.text.trimmed().isEmpty()
		|| !HeartEffectOffered(peer)
		|| !GetHeartEffect().isEnabled(peer->id)
		|| !history->forwardDraft(MsgId(), PeerId()).ids.empty()) {
		return;
	}
	options.effectId = FreeHeartEffect(&peer->session());
}

} // namespace Fenix
