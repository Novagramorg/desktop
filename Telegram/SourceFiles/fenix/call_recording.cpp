/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/call_recording.h"

#include "base/random.h"
#include "calls/calls_call.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "data/data_user.h"
#include "fenix/call_record_tap.h"
#include "fenix/call_recorder.h"
#include "fenix/fenix_settings.h"
#include "fenix/hidden_accounts.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/layers/show.h"
#include "ui/text/format_values.h"
#include "ui/widgets/labels.h"
#include "webrtc/webrtc_video_track.h"
#include "window/window_controller.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>

#include "styles/style_calls.h"
#include "styles/style_layers.h"

namespace Fenix {
namespace {

constexpr auto kNameLimit = 60;

using CallState = Calls::Call::State;

struct Meta {
	QString name;
	QDateTime date;
	uint64 sessionId = 0;
	uint64 userId = 0;
};

struct Leftover {
	QString stream;
	QString target;
	Meta meta;
};

struct State {
	rpl::lifetime lifetime;
	Calls::Call *call = nullptr;
	rpl::lifetime callLifetime;
	bool startedOnce = false;
	bool asking = false;
	std::unique_ptr<CallRecorder> recorder;
	std::shared_ptr<CallAudioTap> tap;
	std::shared_ptr<CallVideoTap> videoTap;
	rpl::lifetime recorderLifetime;
	crl::time startedAt = 0;
	QString stream;
	QString target;
	Meta meta;
	std::shared_ptr<Ui::Show> show;
	base::flat_set<QString> busy;
	base::flat_set<QString> reserved;
	std::vector<Fn<void(std::vector<CallRecordingFile>)>> waiters;
	bool loading = false;
	rpl::event_stream<> changes;
	rpl::event_stream<> filesChanges;
};

[[nodiscard]] State &Current() {
	static const auto result = new State();
	return *result;
}

[[nodiscard]] QString Folder() {
	return cWorkingDir() + u"tdata/novagram_call_recordings/"_q;
}

[[nodiscard]] QString StreamFolder() {
	return Folder() + u".partial/"_q;
}

[[nodiscard]] QString IndexPath() {
	return Folder() + u"recordings.json"_q;
}

[[nodiscard]] QString MetaPath(const QString &stream) {
	return stream + u".json"_q;
}

[[nodiscard]] QString VideoStreamPath(const QString &stream) {
	return stream.chopped(4) + u".vid"_q;
}

[[nodiscard]] QString VideoTarget(const QString &target) {
	return target.chopped(4) + u".mp4"_q;
}

[[nodiscard]] bool IsReserved(const QString &path) {
	const auto &reserved = Current().reserved;
	return reserved.contains(path)
		|| reserved.contains(path.chopped(4) + u".m4a"_q);
}

[[nodiscard]] const QStringList &RecordingFilters() {
	static const auto result = QStringList{ u"*.m4a"_q, u"*.mp4"_q };
	return result;
}

[[nodiscard]] CallVideoQuality VideoQuality(CallRecordingQuality quality) {
	return (quality == CallRecordingQuality::High)
		? CallVideoQuality{ 1280, 720, 30, 2'500'000 }
		: CallVideoQuality{ 848, 480, 15, 1'250'000 };
}

[[nodiscard]] QJsonObject ReadJson(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const auto document = QJsonDocument::fromJson(file.readAll());
	return document.isObject() ? document.object() : QJsonObject();
}

void WriteJson(const QString &path, const QJsonObject &object) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto file = QSaveFile(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
		file.commit();
	}
}

[[nodiscard]] QJsonObject MetaToJson(const Meta &meta, crl::time duration) {
	auto result = QJsonObject();
	result.insert(u"name"_q, meta.name);
	result.insert(u"date"_q, double(meta.date.toSecsSinceEpoch()));
	result.insert(u"session"_q, QString::number(meta.sessionId));
	result.insert(u"user"_q, QString::number(meta.userId));
	result.insert(u"duration"_q, double(duration));
	return result;
}

[[nodiscard]] QJsonObject SidecarToJson(
		const Meta &meta,
		const QString &target,
		crl::time duration) {
	auto result = MetaToJson(meta, duration);
	result.insert(u"target"_q, QFileInfo(target).fileName());
	return result;
}

[[nodiscard]] Meta MetaFromJson(const QJsonObject &object) {
	return {
		.name = object.value(u"name"_q).toString(),
		.date = QDateTime::fromSecsSinceEpoch(
			qint64(object.value(u"date"_q).toDouble())),
		.sessionId = object.value(u"session"_q).toString().toULongLong(),
		.userId = object.value(u"user"_q).toString().toULongLong(),
	};
}

[[nodiscard]] QString SafeName(QString name) {
	static const auto kBad = QRegularExpression(
		u"[\\\\/:*?\"<>|\\x{0000}-\\x{001F}]"_q);
	name.remove(kBad);
	name = name.left(kNameLimit).trimmed();
	while (name.endsWith('.')) {
		name.chop(1);
	}
	return name.isEmpty() ? u"Call"_q : name;
}

[[nodiscard]] QString ReserveTarget(const QString &name, QDateTime date) {
	auto &state = Current();
	const auto base = Folder()
		+ SafeName(name)
		+ ' '
		+ date.toString(u"yyyy-MM-dd HH.mm"_q);
	for (auto index = 1;; ++index) {
		const auto path = base
			+ ((index > 1) ? (' ' + QString::number(index)) : QString())
			+ u".m4a"_q;
		if (!state.reserved.contains(path)
			&& !QFile::exists(path)
			&& !QFile::exists(VideoTarget(path))) {
			state.reserved.emplace(path);
			return path;
		}
	}
}

[[nodiscard]] QString NewStreamPath() {
	return StreamFolder()
		+ QString::number(QDateTime::currentMSecsSinceEpoch())
		+ '-'
		+ QString::number(base::RandomValue<uint32>())
		+ u".aac"_q;
}

void AddToIndex(const QString &target, const Meta &meta, crl::time duration) {
	auto index = ReadJson(IndexPath());
	index.insert(QFileInfo(target).fileName(), MetaToJson(meta, duration));
	WriteJson(IndexPath(), index);
}

[[nodiscard]] base::flat_set<uint64> ConcealedSessions() {
	auto result = base::flat_set<uint64>();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account->sessionExists() && IsConcealedAccount(account.get())) {
			result.emplace(account->session().uniqueId());
		}
	}
	return result;
}

[[nodiscard]] std::vector<CallRecordingFile> ListRecordings() {
	const auto index = ReadJson(IndexPath());
	const auto concealed = ConcealedSessions();
	const auto infos = QDir(Folder()).entryInfoList(
		RecordingFilters(),
		QDir::Files);
	auto result = std::vector<CallRecordingFile>();
	result.reserve(infos.size());
	for (const auto &info : infos) {
		const auto path = Folder() + info.fileName();
		if (IsReserved(path)) {
			continue;
		}
		const auto entry = index.value(info.fileName()).toObject();
		auto file = CallRecordingFile{
			.path = path,
			.name = info.completeBaseName(),
			.date = info.lastModified(),
			.size = info.size(),
			.video = !info.suffix().compare(u"mp4"_q, Qt::CaseInsensitive),
		};
		if (!entry.isEmpty()) {
			const auto meta = MetaFromJson(entry);
			if (!meta.name.isEmpty()) {
				file.name = meta.name;
			}
			if (meta.date.isValid() && meta.date.toSecsSinceEpoch() > 0) {
				file.date = meta.date;
			}
			file.duration = crl::time(
				entry.value(u"duration"_q).toDouble());
			file.sessionId = meta.sessionId;
			file.userId = meta.userId;
		}
		if (file.sessionId && concealed.contains(file.sessionId)) {
			continue;
		}
		result.push_back(std::move(file));
	}
	ranges::sort(result, ranges::greater(), &CallRecordingFile::date);
	return result;
}

// The file was saved but the cleanup after it was cut short, e.g. by quitting.
[[nodiscard]] bool AdoptSaved(const QJsonObject &sidecar, QJsonObject &index) {
	const auto name = sidecar.value(u"target"_q).toString();
	const auto duration = crl::time(sidecar.value(u"duration"_q).toDouble());
	if (duration <= 0
		|| name.isEmpty()
		|| QFileInfo(name).fileName() != name
		|| !QFile::exists(Folder() + name)) {
		return false;
	}
	if (!index.contains(name)) {
		index.insert(name, MetaToJson(MetaFromJson(sidecar), duration));
	}
	return true;
}

[[nodiscard]] std::vector<Leftover> CollectLeftovers(bool &adopted) {
	auto &state = Current();
	auto result = std::vector<Leftover>();
	auto index = ReadJson(IndexPath());
	auto drop = std::vector<QString>();
	const auto streams = QDir(StreamFolder()).entryInfoList(
		{ u"*.aac"_q },
		QDir::Files);
	for (const auto &info : streams) {
		const auto stream = StreamFolder() + info.fileName();
		if (state.busy.contains(stream)) {
			continue;
		}
		const auto sidecar = ReadJson(MetaPath(stream));
		if (AdoptSaved(sidecar, index)) {
			adopted = true;
			drop.push_back(stream);
			drop.push_back(VideoStreamPath(stream));
			drop.push_back(MetaPath(stream));
			continue;
		}
		auto meta = MetaFromJson(sidecar);
		if (meta.name.isEmpty()) {
			meta.name = u"Call"_q;
		}
		if (!meta.date.isValid() || meta.date.toSecsSinceEpoch() <= 0) {
			meta.date = info.lastModified();
		}
		const auto target = ReserveTarget(meta.name, meta.date);
		state.busy.emplace(stream);
		result.push_back({
			.stream = stream,
			.target = target,
			.meta = meta,
		});
	}
	const auto metas = QDir(StreamFolder()).entryInfoList(
		{ u"*.aac.json"_q },
		QDir::Files);
	for (const auto &info : metas) {
		const auto path = StreamFolder() + info.fileName();
		const auto stream = path.chopped(5);
		if (!state.busy.contains(stream) && !QFile::exists(stream)) {
			if (AdoptSaved(ReadJson(path), index)) {
				adopted = true;
			}
			drop.push_back(path);
		}
	}
	const auto videos = QDir(StreamFolder()).entryInfoList(
		{ u"*.vid"_q },
		QDir::Files);
	for (const auto &info : videos) {
		const auto path = StreamFolder() + info.fileName();
		if (!QFile::exists(path.chopped(4) + u".aac"_q)) {
			drop.push_back(path);
		}
	}
	if (adopted) {
		WriteJson(IndexPath(), index);
	}
	for (const auto &path : drop) {
		QFile::remove(path);
	}
	const auto parts = QDir(Folder()).entryInfoList(
		{ u"*.m4a.part"_q, u"*.mp4.part"_q },
		QDir::Files);
	for (const auto &info : parts) {
		const auto path = Folder() + info.fileName();
		if (!IsReserved(path.chopped(5))) {
			QFile::remove(path);
		}
	}
	return result;
}

void FinishLoading() {
	auto &state = Current();
	const auto waiters = base::take(state.waiters);
	if (waiters.empty()) {
		return;
	}
	const auto list = ListRecordings();
	for (const auto &waiter : waiters) {
		waiter(list);
	}
}

void ShowToast(const std::shared_ptr<Ui::Show> &show, const QString &text) {
	if (show && show->valid()) {
		show->showToast(text);
	} else if (const auto window = Core::App().activePrimaryWindow()) {
		window->showToast(text);
	}
}

void Stopped(
		const QString &stream,
		const QString &target,
		const Meta &meta,
		CallRecorderResult result,
		const std::shared_ptr<Ui::Show> &show) {
	using Type = CallRecorderResult::Type;

	auto &state = Current();
	state.busy.remove(stream);
	state.reserved.remove(target);
	if (result.type == Type::Saved) {
		AddToIndex(result.path, meta, result.duration);
	}
	if (!QFile::exists(stream)) {
		QFile::remove(MetaPath(stream));
	}
	if (result.type == Type::Saved) {
		state.filesChanges.fire({});
	}
	ShowToast(show, (result.type == Type::Saved)
		? tr::lng_fenix_callrec_saved(
			tr::now,
			lt_duration,
			Ui::FormatDurationText(result.duration / 1000))
		: (result.type == Type::Nothing)
		? tr::lng_fenix_callrec_nothing(tr::now)
		: tr::lng_fenix_callrec_failed(tr::now));
}

void Stop(bool inCallWindow) {
	auto &state = Current();
	if (!state.recorder) {
		return;
	}
	const auto recorder = base::take(state.recorder);
	if (const auto tap = base::take(state.tap)) {
		tap->detach(recorder->sink());
	}
	if (const auto tap = base::take(state.videoTap)) {
		tap->detach(recorder->videoSink());
	}
	state.recorderLifetime.destroy();
	state.startedAt = 0;
	state.startedOnce = true;
	const auto stream = base::take(state.stream);
	const auto target = base::take(state.target);
	const auto meta = base::take(state.meta);
	const auto show = inCallWindow ? state.show : nullptr;
	recorder->stop([=](CallRecorderResult result) {
		Stopped(stream, target, meta, result, show);
	});
	state.changes.fire({});
}

void Start(not_null<Calls::Call*> call) {
	auto &state = Current();
	if (state.recorder) {
		return;
	}
	const auto user = call->user();
	if (!QDir().mkpath(StreamFolder())) {
		ShowToast(state.show, tr::lng_fenix_callrec_failed(tr::now));
		return;
	}
	const auto now = QDateTime::currentDateTime();
	state.meta = {
		.name = user->name(),
		.date = now,
		.sessionId = user->session().uniqueId(),
		.userId = peerToUser(user->id).bare,
	};
	state.stream = NewStreamPath();
	state.target = ReserveTarget(state.meta.name, now);
	state.busy.emplace(state.stream);
	WriteJson(
		MetaPath(state.stream),
		SidecarToJson(state.meta, state.target, 0));
	LoadCallRecordings(nullptr);

	const auto stream = state.stream;
	const auto meta = state.meta;
	const auto quality = Get().callRecordingQuality();
	auto video = std::optional<CallRecorderVideo>();
	if (quality != CallRecordingQuality::Audio) {
		video = CallRecorderVideo{
			.streamPath = VideoStreamPath(stream),
			.targetPath = VideoTarget(state.target),
			.quality = VideoQuality(quality),
		};
	}
	state.recorder = std::make_unique<CallRecorder>(
		state.stream,
		state.target,
		[=] {
			if (Current().stream == stream) {
				Stop(true);
			}
		},
		[=](QString path, crl::time duration) {
			WriteJson(MetaPath(stream), SidecarToJson(meta, path, duration));
		},
		std::move(video));
	state.tap = call->recordTap();
	state.tap->attach(state.recorder->sink());
	if (const auto sink = state.recorder->videoSink()) {
		state.videoTap = call->recordVideoTap();
		state.videoTap->attach(sink);
		const auto active = [](not_null<Webrtc::VideoTrack*> track) {
			return (track->state() == Webrtc::VideoState::Active);
		};
		rpl::merge(
			call->videoOutgoing()->stateValue() | rpl::to_empty,
			call->videoIncoming()->stateValue() | rpl::to_empty
		) | rpl::on_next([=] {
			if (const auto &recorder = Current().recorder) {
				recorder->setVideoLayout({
					.outgoing = active(call->videoOutgoing()),
					.incoming = active(call->videoIncoming()),
					.mirrorOutgoing = !call->isSharingScreen(),
				});
			}
		}, state.recorderLifetime);
	}
	call->mutedValue(
	) | rpl::on_next([](bool muted) {
		if (const auto &recorder = Current().recorder) {
			recorder->setMuted(muted);
		}
	}, state.recorderLifetime);
	state.startedAt = crl::now();
	state.changes.fire({});
}

[[nodiscard]] bool StateAllowed(CallState state, bool outgoing) {
	switch (state) {
	case CallState::Requesting:
	case CallState::Waiting:
	case CallState::Ringing:
		return outgoing;
	case CallState::ExchangingKeys:
	case CallState::WaitingInit:
	case CallState::WaitingInitAck:
	case CallState::Established:
		return true;
	default:
		return false;
	}
}

[[nodiscard]] bool StateFinal(CallState state) {
	switch (state) {
	case CallState::FailedHangingUp:
	case CallState::Failed:
	case CallState::HangingUp:
	case CallState::MigrationHangingUp:
	case CallState::Ended:
	case CallState::EndedByOtherDevice:
	case CallState::Busy:
		return true;
	default:
		return false;
	}
}

[[nodiscard]] bool Outgoing(not_null<Calls::Call*> call) {
	return (call->type() == Calls::Call::Type::Outgoing);
}

void AutoStartIfNeeded(not_null<Calls::Call*> call) {
	auto &state = Current();
	const auto &settings = Get();
	if (!settings.callRecording()
		|| !settings.callRecordingAuto()
		|| !settings.callRecordingWarned()
		|| state.startedOnce
		|| state.recorder
		|| call->conferenceInvite()) {
		return;
	}
	const auto now = call->state();
	const auto start = Outgoing(call)
		? (StateAllowed(now, true)
			&& now != CallState::Requesting
			&& now != CallState::Waiting)
		: StateAllowed(now, false);
	if (start) {
		state.startedOnce = true;
		Start(call);
	}
}

void Watch(Calls::Call *call) {
	auto &state = Current();
	if (state.call == call) {
		return;
	}
	state.callLifetime.destroy();
	Stop(false);
	state.call = call;
	state.startedOnce = false;
	state.asking = false;
	if (call) {
		call->stateValue(
		) | rpl::on_next([=](CallState value) {
			if (StateFinal(value)) {
				Stop(false);
			} else {
				AutoStartIfNeeded(call);
			}
			Current().changes.fire({});
		}, state.callLifetime);
	}
	state.changes.fire({});
}

} // namespace

void SetupCallRecording() {
	auto &state = Current();
	Core::App().calls().currentCallValue(
	) | rpl::on_next([](Calls::Call *call) {
		Watch(call);
	}, state.lifetime);

	Get().callRecordingValue(
	) | rpl::skip(1) | rpl::on_next([] {
		Current().changes.fire({});
	}, state.lifetime);

	Get().callRecordingKeepDaysValue(
	) | rpl::skip(1) | rpl::on_next([] {
		PruneCallRecordings();
	}, state.lifetime);

	HiddenAccountsChanges(
	) | rpl::on_next([] {
		Current().filesChanges.fire({});
	}, state.lifetime);
}

bool CallRecordingAvailable(not_null<Calls::Call*> call) {
	if (CallRecordingActive()) {
		return true;
	} else if (!Get().callRecording() || call->conferenceInvite()) {
		return false;
	}
	return StateAllowed(call->state(), Outgoing(call));
}

bool CallRecordingActive() {
	return (Current().recorder != nullptr);
}

crl::time CallRecordingStartedAt() {
	return Current().startedAt;
}

rpl::producer<> CallRecordingChanges() {
	return Current().changes.events();
}

void ToggleCallRecording(
		not_null<Calls::Call*> call,
		std::shared_ptr<Ui::Show> show) {
	auto &state = Current();
	state.show = show;
	if (state.recorder) {
		Stop(true);
		return;
	} else if (state.asking
		|| state.call != call.get()
		|| !CallRecordingAvailable(call)) {
		return;
	} else if (Get().callRecordingWarned()) {
		state.startedOnce = true;
		Start(call);
		return;
	}
	state.asking = true;
	const auto weak = base::make_weak(call.get());
	const auto done = [] {
		Current().asking = false;
	};
	show->showBox(Box(CallRecordingConsentBox, true, [=] {
		done();
		Get().setCallRecordingWarned(true);
		const auto strong = weak.get();
		auto &state = Current();
		if (strong
			&& state.call == strong
			&& !state.recorder
			&& CallRecordingAvailable(strong)) {
			state.startedOnce = true;
			Start(strong);
		}
	}, done));
}

void CallRecordingConsentBox(
		not_null<Ui::GenericBox*> box,
		bool inCall,
		Fn<void()> accepted,
		Fn<void()> cancelled) {
	if (inCall) {
		box->setStyle(st::groupCallBox);
	}
	box->setTitle(tr::lng_fenix_callrec_confirm_title());
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::lng_fenix_callrec_confirm_text(),
		inCall ? st::groupCallBoxLabel : st::boxLabel));
	const auto chosen = std::make_shared<bool>(false);
	box->boxClosing() | rpl::on_next([=] {
		if (!*chosen && cancelled) {
			cancelled();
		}
	}, box->lifetime());
	box->addButton(tr::lng_continue(), [=] {
		*chosen = true;
		const auto callback = accepted;
		box->closeBox();
		if (callback) {
			callback();
		}
	});
	box->addButton(tr::lng_cancel(), [=] {
		box->closeBox();
	});
}

void LoadCallRecordings(Fn<void(std::vector<CallRecordingFile>)> done) {
	auto &state = Current();
	if (done) {
		state.waiters.push_back(std::move(done));
	}
	if (state.loading) {
		return;
	}
	PruneCallRecordings();
	auto adopted = false;
	auto leftovers = CollectLeftovers(adopted);
	if (leftovers.empty()) {
		FinishLoading();
		if (adopted) {
			state.filesChanges.fire({});
		}
		return;
	}
	state.loading = true;
	crl::async([adopted, leftovers = std::move(leftovers)]() mutable {
		auto paths = std::vector<QString>();
		auto durations = std::vector<crl::time>();
		paths.reserve(leftovers.size());
		durations.reserve(leftovers.size());
		for (const auto &leftover : leftovers) {
			const auto videoStream = VideoStreamPath(leftover.stream);
			auto path = VideoTarget(leftover.target);
			auto duration = QFile::exists(videoStream)
				? CallRecorder::FinishWithVideo(
					leftover.stream,
					videoStream,
					path)
				: CallRecorder::kNoVideo;
			if (duration <= 0 && duration != CallRecorder::kNoAudio) {
				path = leftover.target;
				duration = CallRecorder::Finish(leftover.stream, path);
			}
			if (duration > 0) {
				WriteJson(
					MetaPath(leftover.stream),
					SidecarToJson(leftover.meta, path, duration));
			}
			paths.push_back(path);
			durations.push_back(duration);
		}
		crl::on_main([
			adopted,
			leftovers = std::move(leftovers),
			paths = std::move(paths),
			durations = std::move(durations)
		] {
			auto &state = Current();
			auto recovered = adopted;
			for (auto i = 0, count = int(leftovers.size()); i != count; ++i) {
				const auto &leftover = leftovers[i];
				state.busy.remove(leftover.stream);
				state.reserved.remove(leftover.target);
				if (durations[i] > 0) {
					AddToIndex(paths[i], leftover.meta, durations[i]);
					recovered = true;
				}
				if (durations[i] > 0
					|| durations[i] == CallRecorder::kNoAudio) {
					QFile::remove(leftover.stream);
					QFile::remove(VideoStreamPath(leftover.stream));
					QFile::remove(MetaPath(leftover.stream));
				}
			}
			state.loading = false;
			if (recovered) {
				state.filesChanges.fire({});
			}
			FinishLoading();
		});
	});
}

void DeleteCallRecordings(const std::vector<QString> &paths) {
	if (paths.empty()) {
		return;
	}
	auto index = ReadJson(IndexPath());
	for (const auto &path : paths) {
		if (QFile::remove(path) || !QFile::exists(path)) {
			index.remove(QFileInfo(path).fileName());
		}
	}
	WriteJson(IndexPath(), index);
	Current().filesChanges.fire({});
}

void PruneCallRecordings() {
	const auto days = Get().callRecordingKeepDays();
	if (days <= 0) {
		return;
	}
	auto &state = Current();
	const auto cutoff = QDateTime::currentDateTime().addDays(-days);
	auto index = ReadJson(IndexPath());
	auto removed = false;
	const auto infos = QDir(Folder()).entryInfoList(
		RecordingFilters(),
		QDir::Files);
	for (const auto &info : infos) {
		const auto path = Folder() + info.fileName();
		if (IsReserved(path)) {
			continue;
		}
		const auto entry = index.value(info.fileName()).toObject();
		const auto meta = MetaFromJson(entry);
		const auto date = (meta.date.isValid()
			&& meta.date.toSecsSinceEpoch() > 0)
			? meta.date
			: info.lastModified();
		if (date < cutoff && QFile::remove(path)) {
			index.remove(info.fileName());
			removed = true;
		}
	}
	if (removed) {
		WriteJson(IndexPath(), index);
		state.filesChanges.fire({});
	}
}

rpl::producer<> CallRecordingFilesChanges() {
	return Current().filesChanges.events();
}

} // namespace Fenix
