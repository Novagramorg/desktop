/*
This file is part of Novagram Desktop,
a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

#include <rpl/producer.h>

namespace Fenix::AppUpdate {

enum class State {
	None,
	Checking,
	Latest,
	Failed,
	Download,
	Ready,
};

struct Status {
	State state = State::None;
	int64 ready = 0;
	int64 total = 0;
};

[[nodiscard]] bool Supported();
[[nodiscard]] bool Automatic();
void SetAutomatic(bool value);

void Start();
void Finish();
void Check();
void Install();
void LaunchInstaller();

[[nodiscard]] Status Current();
[[nodiscard]] rpl::producer<Status> Value();

} // namespace Fenix::AppUpdate
