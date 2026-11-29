/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/round_video.h"

#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "editor/video/video_editor_common.h"
#include "ffmpeg/ffmpeg_bytes_io_wrap.h"
#include "ffmpeg/ffmpeg_utility.h"
#include "ui/chat/attach/attach_prepare.h"

namespace Fenix {
namespace {

constexpr auto kSide = 400;
constexpr auto kBitrate = int64(1000 * 1024);
constexpr auto kMaxDuration = 60 * crl::time(1000);
constexpr auto kFpsLimit = 30.;

using Video = Ui::PreparedFileInformation::Video;

struct Probe {
	QSize display;
	int rotation = 0;
	AVRational aspect = FFmpeg::kNormalAspect;
};

struct Range {
	crl::time from = 0;
	crl::time till = 0;
};

[[nodiscard]] Probe ProbeVideo(
		const QString &path,
		const QByteArray &content) {
	using namespace FFmpeg;

	auto bytes = ReadBytesWrap{
		.size = int64(content.size()),
		.data = reinterpret_cast<const uchar*>(content.constData()),
	};
	auto file = ReadFileWrap();
	auto format = FormatPointer();
	if (!path.isEmpty()) {
		file.file.setFileName(path);
		if (!file.file.open(QIODevice::ReadOnly)) {
			return {};
		}
		format = MakeFormatPointer(
			&file,
			&ReadFileWrap::Read,
			nullptr,
			&ReadFileWrap::Seek);
	} else if (!content.isEmpty()) {
		format = MakeFormatPointer(
			&bytes,
			&ReadBytesWrap::Read,
			nullptr,
			&ReadBytesWrap::Seek);
	}
	if (!format
		|| AvErrorWrap(avformat_find_stream_info(format.get(), nullptr))) {
		return {};
	}
	const auto index = av_find_best_stream(
		format.get(),
		AVMEDIA_TYPE_VIDEO,
		-1,
		-1,
		nullptr,
		0);
	if (index < 0) {
		return {};
	}
	const auto stream = format->streams[index];
	const auto rotation = ReadRotationFromMetadata(stream);
	return {
		.display = TransposeSizeByRotation(
			QSize(stream->codecpar->width, stream->codecpar->height),
			rotation),
		.rotation = rotation,
		.aspect = ValidateAspectRatio(
			av_guess_sample_aspect_ratio(format.get(), stream, nullptr)),
	};
}

[[nodiscard]] QRect ScaleRect(QRect rect, QSize from, QSize to) {
	if (from == to || from.isEmpty()) {
		return rect;
	}
	const auto x = to.width() / float64(from.width());
	const auto y = to.height() / float64(from.height());
	return QRect(
		int(base::SafeRound(rect.x() * x)),
		int(base::SafeRound(rect.y() * y)),
		std::max(int(base::SafeRound(rect.width() * x)), 1),
		std::max(int(base::SafeRound(rect.height() * y)), 1));
}

// The pixel aspect stretches the coded width, the height once turned.
[[nodiscard]] QRect SquareInside(QRect area, const Probe &probe) {
	const auto aspect = av_q2d(probe.aspect);
	const auto turned = FFmpeg::RotationSwapWidthHeight(probe.rotation);
	const auto xScale = turned ? 1. : aspect;
	const auto yScale = turned ? aspect : 1.;
	const auto shown = std::min(
		area.width() * xScale,
		area.height() * yScale);
	const auto width = std::clamp(
		int(base::SafeRound(shown / xScale)),
		1,
		area.width());
	const auto height = std::clamp(
		int(base::SafeRound(shown / yScale)),
		1,
		area.height());
	return QRect(
		area.x() + (area.width() - width) / 2,
		area.y() + (area.height() - height) / 2,
		width,
		height);
}

[[nodiscard]] const Video *VideoOf(const Ui::PreparedFile &file) {
	return file.information
		? std::get_if<Video>(&file.information->media)
		: nullptr;
}

[[nodiscard]] Range SentRange(const Video &video) {
	const auto &mods = video.modifications;
	const auto from = std::clamp(mods.from, crl::time(0), video.duration);
	const auto till = (mods.till > from)
		? std::min(mods.till, video.duration)
		: video.duration;
	return { from, till };
}

} // namespace

bool CanSendAsRoundVideo(
		const Ui::PreparedFile &file,
		not_null<PeerData*> peer) {
	const auto video = VideoOf(file);
	return video
		&& file.canEditVideo()
		&& (video->duration > 0)
		&& !video->thumbnail.isNull()
		&& (file.size < Media::Encode::MaxTranscodeSourceSize())
		&& !Data::RestrictionError(peer, ChatRestriction::SendVideoMessages);
}

bool RoundVideoTooLong(const Ui::PreparedFile &file) {
	const auto video = VideoOf(file);
	if (!video || video->duration <= 0) {
		return false;
	}
	const auto range = SentRange(*video);
	return (range.till - range.from) > kMaxDuration;
}

std::optional<RoundVideo> PrepareRoundVideo(
		const QString &path,
		const QByteArray &content,
		const Ui::PreparedFileInformation &information) {
	const auto video = std::get_if<Video>(&information.media);
	if (!video
		|| video->isWebmSticker
		|| video->thumbnail.isNull()
		|| (video->duration <= 0)) {
		return std::nullopt;
	}
	const auto probe = ProbeVideo(path, content);
	if (probe.display.isEmpty()) {
		return std::nullopt;
	}
	const auto &mods = video->modifications;
	const auto frame = video->thumbnail.size();
	const auto full = QRect(QPoint(), probe.display);
	const auto chosen = mods.geometry.crop.isValid()
		? (ScaleRect(mods.geometry.crop, frame, probe.display) & full)
		: full;
	const auto square = SquareInside(
		chosen.isEmpty() ? full : chosen,
		probe);
	const auto side = std::min(
		kSide,
		std::min(square.width(), square.height())) & ~1;
	if (side < 2) {
		return std::nullopt;
	}
	const auto range = SentRange(*video);
	const auto till = std::min(range.till, range.from + kMaxDuration);
	if (till <= range.from) {
		return std::nullopt;
	}

	auto source = Editor::ComposeVideoSource(path, mods, {}, false);
	source.bytes = path.isEmpty() ? content : QByteArray();
	source.targetShorterSide = 0;
	source.exactSize = QSize(side, side);
	source.stretchToExactSize = true;
	source.crop = square;
	source.from = range.from;
	source.till = till;
	source.maxDuration = kMaxDuration;
	source.removeAudio = mods.gif;
	source.silentAudio = true;
	source.fpsLimit = kFpsLimit;
	source.bitrate = kBitrate;
	source.coverPosition = -1;

	auto geometry = mods.geometry;
	geometry.paint = nullptr;
	geometry.cropType = Editor::EditorData::CropType::Rect;
	geometry.crop = square;
	auto first = mods;
	first.geometry = geometry;
	first.cover = range.from;
	auto thumbnail = Editor::ExtractCoverImage(
		path,
		content,
		first,
		probe.display,
		side);
	if (thumbnail.isNull()) {
		geometry.crop = ScaleRect(square, probe.display, frame);
		thumbnail = Editor::ImageModified(video->thumbnail, geometry);
	}
	if (thumbnail.isNull()) {
		return std::nullopt;
	}
	return RoundVideo{
		.source = std::move(source),
		.thumbnail = thumbnail.scaled(
			side,
			side,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation),
		.side = side,
		.duration = till - range.from,
	};
}

} // namespace Fenix
