/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include <crl/crl_object_on_queue.h>

namespace Fenix {

class CallAudioSink;

struct CallRecorderResult {
	enum class Type {
		Saved,
		Nothing,
		Failed,
	};
	Type type = Type::Failed;
	crl::time duration = 0;
};

class CallRecorder final {
public:
	CallRecorder(
		const QString &streamPath,
		const QString &targetPath,
		Fn<void()> broken,
		Fn<void(crl::time duration)> savedOnQueue);
	~CallRecorder();

	[[nodiscard]] std::shared_ptr<CallAudioSink> sink() const;
	void setMuted(bool muted);
	void stop(Fn<void(CallRecorderResult)> done);

	static constexpr auto kNoAudio = crl::time(-1);
	[[nodiscard]] static crl::time Finish(
		const QString &streamPath,
		const QString &targetPath);

private:
	class Mixer;
	class Encoder;

	const std::shared_ptr<Mixer> _mixer;
	crl::object_on_queue<Encoder> _encoder;

};

} // namespace Fenix
