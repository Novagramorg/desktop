/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include "fenix/call_video_recorder.h"

#include <crl/crl_object_on_queue.h>

namespace Fenix {

class CallAudioSink;
class CallVideoSink;

struct CallRecorderResult {
	enum class Type {
		Saved,
		Nothing,
		Failed,
	};
	Type type = Type::Failed;
	crl::time duration = 0;
	QString path;
};

struct CallRecorderVideo {
	QString streamPath;
	QString targetPath;
	CallVideoQuality quality;
};

class CallRecorder final {
public:
	CallRecorder(
		const QString &streamPath,
		const QString &targetPath,
		Fn<void()> broken,
		Fn<void(QString path, crl::time duration)> savedOnQueue,
		std::optional<CallRecorderVideo> video = std::nullopt);
	~CallRecorder();

	[[nodiscard]] std::shared_ptr<CallAudioSink> sink() const;
	[[nodiscard]] std::shared_ptr<CallVideoSink> videoSink() const;
	void setMuted(bool muted);
	void setVideoLayout(CallVideoLayout layout);
	void stop(Fn<void(CallRecorderResult)> done);

	static constexpr auto kNoAudio = crl::time(-1);
	static constexpr auto kNoVideo = crl::time(-2);
	[[nodiscard]] static crl::time Finish(
		const QString &streamPath,
		const QString &targetPath);
	[[nodiscard]] static crl::time FinishWithVideo(
		const QString &streamPath,
		const QString &videoPath,
		const QString &targetPath);

private:
	class Mixer;
	class Encoder;

	const std::shared_ptr<Mixer> _mixer;
	const std::shared_ptr<CallVideoRecorder> _video;
	crl::object_on_queue<Encoder> _encoder;

};

} // namespace Fenix
