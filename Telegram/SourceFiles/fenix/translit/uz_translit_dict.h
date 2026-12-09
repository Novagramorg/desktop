/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#pragma once

namespace Fenix::UzTranslit::Dict {

using Stems = std::vector<std::pair<QString, QString>>;

[[nodiscard]] const QString *Latin(const QString &key);
[[nodiscard]] const QString *LatinShSplit(const QString &key);
[[nodiscard]] const std::vector<QString> &LatinShSplitKeys();
[[nodiscard]] const Stems &CyrillicStems(QChar first);

} // namespace Fenix::UzTranslit::Dict
