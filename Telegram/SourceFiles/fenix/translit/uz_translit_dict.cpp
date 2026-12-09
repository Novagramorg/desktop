/*
This file is part of Novagram Desktop, a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/translit/uz_translit_dict.h"

#include "fenix/translit/uz_translit.h"

namespace Fenix::UzTranslit::Dict {
namespace {

// WHY: the loanwords of the Novagram iOS and Android converters, copied
// unchanged so every app spells them alike; a line is
// "cyrillic stem|latin stem|ending written only for the bare stem".
constexpr auto kSharedLines = R"(
# months
январ|yanvar|ь
феврал|fevral|ь
апрел|aprel|ь
июн|iyun|ь
июл|iyul|ь
сентябр|sentabr|ь
октябр|oktabr|ь
ноябр|noyabr|ь
декабр|dekabr|ь
# final ь
автомобил|avtomobil|ь
ансамбл|ansambl|ь
бюллетен|byulleten|ь
вертикал|vertikal|ь
горизонтал|gorizontal|ь
госпитал|gospital|ь
дизел|dizel|ь
дуэл|duel|ь
кабел|kabel|ь
календар|kalendar|ь
контрол|kontrol|ь
лагер|lager|ь
магистрал|magistral|ь
медал|medal|ь
мебел|mebel|ь
модел|model|ь
модул|modul|ь
нефт|neft|ь
отел|otel|ь
парол|parol|ь
пиксел|piksel|ь
портфел|portfel|ь
профил|profil|ь
рол|rol|ь
рубл|rubl|ь
секретар|sekretar|ь
сеул|seul|ь
спектакл|spektakl|ь
спирал|spiral|ь
стил|stil|ь
фестивал|festival|ь
циркул|sirkul|ь
шампун|shampun|ь
# ь inside the word
альбом|albom|
альпинист|alpinist|
альтернатив|alternativ|
альянс|alyans|
асфальт|asfalt|
барьер|baryer|
бельгия|belgiya|
бульвар|bulvar|
бульдозер|buldozer|
вальс|vals|
вольт|volt|
вьетнам|vyetnam|
гольф|golf|
дельфин|delfin|
интервью|intervyu|
кальций|kalsiy|
карьера|karyera|
компьютер|kompyuter|
консультант|konsultant|
курьер|kuryer|
культур|kultur|
мульт|mult|
мультфильм|multfilm|
нью|nyu|
пальто|palto|
польша|polsha|
премьер|premyer|
пульт|pult|
пьедестал|pyedestal|
пьеса|pyesa|
результат|rezultat|
сальдо|saldo|
ультиматум|ultimatum|
ультра|ultra|
физкультура|fizkultura|
фильм|film|
фильтр|filtr|
фольклор|folklor|
# ьо: the y is written, the ь is not
батальон|batalyon|
бульон|bulyon|
медальон|medalyon|
павильон|pavilyon|
почтальон|pochtalyon|
шампиньон|shampinyon|
# ъ in Russian loans is not written
объект|obyekt|
подъезд|podyezd|
субъект|subyekt|
съезд|syezd|
съёмк|syomk|
# й before a vowel (the rules would read ё, ю, я)
койот|koyot|
майонез|mayonez|
майор|mayor|
йорк|york|
район|rayon|
# э inside the word
алоэ|aloe|
аэро|aero|
венесуэла|venesuela|
дуэт|duet|
коэффициент|koeffitsiyent|
маэстро|maestro|
поэзия|poeziya|
поэма|poema|
силуэт|siluet|
# ц
абзац|abzats|
абстракция|abstraksiya|
авиация|aviatsiya|
авторизация|avtorizatsiya|
автоматизация|avtomatizatsiya|
администрация|administratsiya|
аккредитация|akkreditatsiya|
акцент|aksent|
акциз|aksiz|
акционер|aksioner|
акция|aksiya|
амбиция|ambitsiya|
аннотация|annotatsiya|
ассоциация|assotsiatsiya|
аттестация|attestatsiya|
аттракцион|attraksion|
аукцион|auksion|
вакцина|vaksina|
вариация|variatsiya|
вентиляция|ventilyatsiya|
верификация|verifikatsiya|
вице|vitse|
газификация|gazifikatsiya|
генерация|generatsiya|
глобализация|globalizatsiya|
греция|gretsiya|
деградация|degradatsiya|
девальвация|devalvatsiya|
декларация|deklaratsiya|
декорация|dekoratsiya|
делегация|delegatsiya|
демонстрация|demonstratsiya|
дефицит|defitsit|
дециметр|detsimetr|
дезинфекция|dezinfeksiya|
диверсификация|diversifikatsiya|
дискриминация|diskriminatsiya|
дистанция|distansiya|
документация|dokumentatsiya|
дотация|dotatsiya|
идентификация|identifikatsiya|
иллюстрация|illyustratsiya|
иммиграция|immigratsiya|
инаугурация|inauguratsiya|
инвестиция|investitsiya|
инспекция|inspeksiya|
инстанция|instansiya|
инструкция|instruksiya|
интеграция|integratsiya|
интерпретация|interpretatsiya|
интуиция|intuitsiya|
инфекция|infeksiya|
информация|informatsiya|
инфляция|inflyatsiya|
ирригация|irrigatsiya|
квалификация|kvalifikatsiya|
кварц|kvars|
квитанция|kvitansiya|
классификация|klassifikatsiya|
коалиция|koalitsiya|
коллекция|kolleksiya|
комбинация|kombinatsiya|
коммерция|kommersiya|
коммуникация|kommunikatsiya|
компенсация|kompensatsiya|
компетенция|kompetensiya|
композиция|kompozitsiya|
конвенция|konvensiya|
кондиционер|konditsioner|
конкуренция|konkurensiya|
консультация|konsultatsiya|
конституция|konstitutsiya|
конструкция|konstruksiya|
конференция|konferensiya|
конфигурация|konfiguratsiya|
конфедерация|konfederatsiya|
концентрация|konsentratsiya|
концепция|konsepsiya|
концерн|konsern|
концерт|konsert|
кооперация|kooperatsiya|
корпорация|korporatsiya|
коррупция|korrupsiya|
легализация|legalizatsiya|
лекция|leksiya|
лицей|litsey|
лицензия|litsenziya|
локация|lokatsiya|
манипуляция|manipulyatsiya|
медицина|meditsina|
мелиорация|melioratsiya|
механизация|mexanizatsiya|
миграция|migratsiya|
милиция|militsiya|
мобилизация|mobilizatsiya|
модернизация|modernizatsiya|
модификация|modifikatsiya|
мотивация|motivatsiya|
мутация|mutatsiya|
навигация|navigatsiya|
национал|natsional|
нация|natsiya|
оккупация|okkupatsiya|
операция|operatsiya|
оппозиция|oppozitsiya|
оптимизация|optimizatsiya|
организация|organizatsiya|
ориентация|oriyentatsiya|
офицер|ofitser|
официант|ofitsiant|
пациент|patsiyent|
петиция|petitsiya|
позиция|pozitsiya|
полиция|politsiya|
популяция|populyatsiya|
потенциал|potensial|
презентация|prezentatsiya|
принц|prins|
принцип|prinsip|
приватизация|privatizatsiya|
провинция|provinsiya|
провокация|provokatsiya|
продукция|produksiya|
проекция|proyeksiya|
процедура|protsedura|
процент|protsent|
процесс|protsess|
публикация|publikatsiya|
радиация|radiatsiya|
ратификация|ratifikatsiya|
реабилитация|reabilitatsiya|
реакция|reaksiya|
реализация|realizatsiya|
регистрация|registratsiya|
редакция|redaksiya|
резиденция|rezidensiya|
резолюция|rezolyutsiya|
реконструкция|rekonstruksiya|
репетиция|repetitsiya|
реставрация|restavratsiya|
революционер|revolyutsioner|
революция|revolyutsiya|
рецензия|retsenziya|
рецепт|retsept|
ротация|rotatsiya|
санкция|sanksiya|
секция|seksiya|
селекция|seleksiya|
сертификация|sertifikatsiya|
ситуация|situatsiya|
спекуляция|spekulyatsiya|
специ|spetsi|
специализация|spetsializatsiya|
спецификация|spetsifikatsiya|
стабилизация|stabilizatsiya|
станция|stansiya|
соци|sotsi|
сцена|ssena|
сценарий|ssenariy|
тенденция|tendensiya|
традиция|traditsiya|
транзакция|tranzaksiya|
транскрипция|transkripsiya|
трансляция|translyatsiya|
трансформация|transformatsiya|
федерация|federatsiya|
фальсификация|falsifikatsiya|
фракция|fraksiya|
франция|fransiya|
функция|funksiya|
швейцария|shveysariya|
швеция|shvetsiya|
шприц|shprits|
эвакуация|evakuatsiya|
эволюция|evolyutsiya|
экспедиция|ekspeditsiya|
экспозиция|ekspozitsiya|
эксплуатация|ekspluatatsiya|
электрификация|elektrifikatsiya|
эмиграция|emigratsiya|
юрисдикция|yurisdiksiya|
юстиция|yustitsiya|
венеция|venetsiya|
изоляция|izolyatsiya|
# words starting with ц
цельсий|selsiy|
цемент|sement|
цензура|senzura|
центнер|sentner|
цивилизация|sivilizatsiya|
цикл|sikl|
цилиндр|silindr|
цирк|sirk|
циркуляция|sirkulyatsiya|
цитата|sitata|
# names: a first ц is ts in names
цой|tsoy|
цветков|tsvetkov|
цветаева|tsvetayeva|
# native words that start like a stem above
сирка|sirka|
)";

constexpr std::pair<QStringView, QStringView> kAndroidLatin[] = {
	{ u"yanvar", u"январь" },
	{ u"fevral", u"февраль" },
	{ u"aprel", u"апрель" },
	{ u"iyun", u"июнь" },
	{ u"iyul", u"июль" },
	{ u"sentabr", u"сентябрь" },
	{ u"oktabr", u"октябрь" },
	{ u"noyabr", u"ноябрь" },
	{ u"dekabr", u"декабрь" },

	{ u"kompyuter", u"компьютер" },
	{ u"intervyu", u"интервью" },
	{ u"model", u"модель" },
	{ u"medal", u"медаль" },
	{ u"mebel", u"мебель" },
	{ u"otel", u"отель" },
	{ u"portfel", u"портфель" },
	{ u"spektakl", u"спектакль" },
	{ u"avtomobil", u"автомобиль" },
	{ u"rol", u"роль" },
	{ u"parol", u"пароль" },
	{ u"kontrol", u"контроль" },
	{ u"festival", u"фестиваль" },
	{ u"alkogol", u"алкоголь" },
	{ u"shampun", u"шампунь" },
	{ u"senyor", u"сеньор" },

	{ u"sirk", u"цирк" },
	{ u"sirkul", u"циркуль" },
	{ u"konsert", u"концерт" },
	{ u"konsern", u"концерн" },
	{ u"sement", u"цемент" },
	{ u"sentr", u"центр" },
	{ u"episentr", u"эпицентр" },
	{ u"konsentratsiya", u"концентрация" },
	{ u"sitata", u"цитата" },
	{ u"senariy", u"сценарий" },
	{ u"sikl", u"цикл" },
	{ u"silindr", u"цилиндр" },
	{ u"sivilizatsiya", u"цивилизация" },
	{ u"sensura", u"цензура" },
	{ u"sentner", u"центнер" },
	{ u"selsiy", u"цельсий" },
	{ u"sink", u"цинк" },
	{ u"sex", u"цех" },
	{ u"protsent", u"процент" },
	{ u"protsess", u"процесс" },
	{ u"protsedura", u"процедура" },
	{ u"dotsent", u"доцент" },
	{ u"aksent", u"акцент" },
	{ u"konsepsiya", u"концепция" },
	{ u"litsenziya", u"лицензия" },
	{ u"litsey", u"лицей" },
	{ u"patsiyent", u"пациент" },
	{ u"spetsialist", u"специалист" },
	{ u"pitsa", u"пицца" },
	{ u"abzas", u"абзац" },
	{ u"gers", u"герц" },

	{ u"pensiya", u"пенсия" },
	{ u"ekspansiya", u"экспансия" },

	{ u"inyeksiya", u"инъекция" },

	{ u"google", u"гугл" },
	{ u"youtube", u"ютуб" },
	{ u"zoom", u"зум" },
	{ u"online", u"онлайн" },
	{ u"offline", u"офлайн" },
};

constexpr std::pair<QStringView, QStringView> kLatinShSplit[] = {
	{ u"ishoq", u"исҳоқ" },
	{ u"mushaf", u"мусҳаф" },
};

struct Entry {
	QString cyrillic;
	QString latin;
	QString ending;
};

[[nodiscard]] QString LatinKey(const QString &latin) {
	auto result = QString();
	result.reserve(latin.size());
	for (const auto ch : latin.toLower()) {
		const auto c = ch.unicode();
		if (c == u'\''
			|| ch == kTurnedComma
			|| ch == kApostrophe
			|| c == u'’'
			|| c == u'`') {
			const auto p = result.isEmpty() ? u' ' : result.back().unicode();
			result.append((p == u'o' || p == u'g')
				? kTurnedComma
				: kApostrophe);
		} else {
			result.append(ch);
		}
	}
	return result;
}

[[nodiscard]] const std::vector<Entry> &Shared() {
	static const auto result = [] {
		auto list = std::vector<Entry>();
		const auto lines = QString::fromUtf8(kSharedLines).split(QChar('\n'));
		for (const auto &raw : lines) {
			const auto line = raw.trimmed();
			if (line.isEmpty() || line.startsWith(QChar('#'))) {
				continue;
			}
			const auto fields = line.split(QChar('|'));
			if (fields.size() != 3
				|| fields[0].size() < 3
				|| fields[1].size() < 3) {
				continue;
			}
			list.push_back({ fields[0], LatinKey(fields[1]), fields[2] });
		}
		return list;
	}();
	return result;
}

[[nodiscard]] const QHash<QString, QString> &LatinMap() {
	static const auto result = [] {
		auto map = QHash<QString, QString>();
		for (const auto &entry : Shared()) {
			map.insert(entry.latin, entry.cyrillic + entry.ending);
		}
		for (const auto &[latin, cyrillic] : kAndroidLatin) {
			map.insert(latin.toString(), cyrillic.toString());
		}
		return map;
	}();
	return result;
}

[[nodiscard]] const QHash<QString, QString> &LatinShSplitMap() {
	static const auto result = [] {
		auto map = QHash<QString, QString>();
		for (const auto &[latin, cyrillic] : kLatinShSplit) {
			map.insert(latin.toString(), cyrillic.toString());
		}
		return map;
	}();
	return result;
}

[[nodiscard]] const QHash<QChar, Stems> &StemsMap() {
	static const auto result = [] {
		auto all = Stems();
		for (const auto &entry : Shared()) {
			all.emplace_back(entry.cyrillic, entry.latin);
		}
		all.emplace_back(u"сентябр"_q, u"sentabr"_q);
		all.emplace_back(u"октябр"_q, u"oktabr"_q);

		auto seen = QSet<QString>();
		auto map = QHash<QChar, Stems>();
		for (const auto &[cyrillic, latin] : all) {
			if (cyrillic.isEmpty() || seen.contains(cyrillic)) {
				continue;
			}
			seen.insert(cyrillic);
			map[cyrillic[0]].emplace_back(cyrillic, latin);
		}
		for (auto &list : map) {
			std::stable_sort(begin(list), end(list), [](
					const auto &a,
					const auto &b) {
				return a.first.size() > b.first.size();
			});
		}
		return map;
	}();
	return result;
}

} // namespace

const QString *Latin(const QString &key) {
	const auto &map = LatinMap();
	const auto i = map.constFind(key);
	return (i != map.cend()) ? &i.value() : nullptr;
}

const QString *LatinShSplit(const QString &key) {
	const auto &map = LatinShSplitMap();
	const auto i = map.constFind(key);
	return (i != map.cend()) ? &i.value() : nullptr;
}

const std::vector<QString> &LatinShSplitKeys() {
	static const auto result = [] {
		auto list = std::vector<QString>();
		for (const auto &[latin, cyrillic] : kLatinShSplit) {
			list.push_back(latin.toString());
		}
		return list;
	}();
	return result;
}

const Stems &CyrillicStems(QChar first) {
	static const auto kEmpty = Stems();
	const auto &map = StemsMap();
	const auto i = map.constFind(first);
	return (i != map.cend()) ? i.value() : kEmpty;
}

} // namespace Fenix::UzTranslit::Dict
