/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.

Per-chat "Heart effect": the text messages the user types in a chat where it
is on go out with Telegram's free red-heart message effect. Equivalent of the
Android org.fenixuz.utils.HeartEffect engine.

Storage: JSON file at cWorkingDir()/tdata/fenix_hearteffect.json
*/
#pragma once

#include "base/flat_set.h"
#include "data/data_peer_id.h"

class History;
class PeerData;

namespace Api {
struct SendOptions;
} // namespace Api

namespace Fenix {

class HeartEffect final {
public:
	[[nodiscard]] static HeartEffect &Instance();

	[[nodiscard]] bool isEnabled(PeerId peerId) const;
	bool toggle(PeerId peerId);

private:
	HeartEffect();

	void load();
	void save() const;

	base::flat_set<PeerId> _chats;

};

[[nodiscard]] inline HeartEffect &GetHeartEffect() {
	return HeartEffect::Instance();
}

[[nodiscard]] bool HeartEffectOffered(not_null<PeerData*> peer);
void AddHeartEffect(
	not_null<History*> history,
	const TextWithTags &text,
	Api::SendOptions &options);

} // namespace Fenix
