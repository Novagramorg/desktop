/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include "media/media_video_encode.h"

class PeerData;

namespace Ui {
struct PreparedFile;
struct PreparedFileInformation;
} // namespace Ui

namespace Fenix {

struct RoundVideo {
	Media::Encode::VideoSource source;
	QImage thumbnail;
	int side = 0;
	crl::time duration = 0;
};

[[nodiscard]] bool CanSendAsRoundVideo(
	const Ui::PreparedFile &file,
	not_null<PeerData*> peer);
[[nodiscard]] bool RoundVideoTooLong(const Ui::PreparedFile &file);

[[nodiscard]] std::optional<RoundVideo> PrepareRoundVideo(
	const QString &path,
	const QByteArray &content,
	const Ui::PreparedFileInformation &information);

} // namespace Fenix
