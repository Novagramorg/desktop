/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

namespace Calls {
class Call;
} // namespace Calls

namespace Ui {
class GenericBox;
class Show;
} // namespace Ui

namespace Fenix {

struct CallRecordingFile {
	QString path;
	QString name;
	QDateTime date;
	crl::time duration = 0;
	int64 size = 0;
	uint64 sessionId = 0;
	uint64 userId = 0;
	bool video = false;
};

void SetupCallRecording();

[[nodiscard]] bool CallRecordingAvailable(not_null<Calls::Call*> call);
[[nodiscard]] bool CallRecordingActive();
[[nodiscard]] crl::time CallRecordingStartedAt();
[[nodiscard]] rpl::producer<> CallRecordingChanges();
void ToggleCallRecording(
	not_null<Calls::Call*> call,
	std::shared_ptr<Ui::Show> show);

void CallRecordingConsentBox(
	not_null<Ui::GenericBox*> box,
	bool inCall,
	Fn<void()> accepted,
	Fn<void()> cancelled);

void LoadCallRecordings(Fn<void(std::vector<CallRecordingFile>)> done);
void DeleteCallRecordings(const std::vector<QString> &paths);
void PruneCallRecordings();
[[nodiscard]] rpl::producer<> CallRecordingFilesChanges();

} // namespace Fenix
