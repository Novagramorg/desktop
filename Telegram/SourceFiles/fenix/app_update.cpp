/*
This file is part of Novagram Desktop,
a fork of Telegram Desktop by Vipads LLC.
*/
#include "fenix/app_update.h"

#include "base/timer.h"
#include "core/application.h"
#include "core/update_verify.h"
#include "core/version.h"
#include "fenix/fenix_settings.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSettings>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif // Q_OS_WIN

namespace Fenix::AppUpdate {
namespace {

constexpr auto kFeedUrl = "https://novagram.org/updates/win64.json";
constexpr auto kPlatform = "win64";
constexpr auto kPublicKey = "NBHPGMv5iDjLNZ0PBdrQhZDIvw3uhlNVBf0xPdPDWLI=";
constexpr auto kUninstallKey = "HKEY_CURRENT_USER\\Software\\Microsoft"
	"\\Windows\\CurrentVersion\\Uninstall"
	"\\{B8E72CF1-5A47-4D9C-92E1-1F87C3E1D5A0}_is1";
constexpr auto kFirstCheckDelay = 30 * crl::time(1000);
constexpr auto kCheckInterval = 6 * 60 * 60 * crl::time(1000);
constexpr auto kRetryInterval = 30 * 60 * crl::time(1000);
constexpr auto kTransferTimeout = 30 * 1000;
constexpr auto kMaxInstallerSize = int64(512) * 1024 * 1024;

struct Release {
	quint32 code = 0;
	QString url;
	int64 size = 0;
	QByteArray sha256;
};

struct Updater {
	base::Timer timer;
	QNetworkAccessManager network;
	Status status;
	rpl::event_stream<Status> changes;
	QString installer;
};

std::unique_ptr<Updater> Instance;
QString PendingInstaller;

[[nodiscard]] QString Folder() {
	return cWorkingDir() + u"tupdates/novagram/"_q;
}

[[nodiscard]] QString InstallerName(quint32 code) {
	return u"Novagram-Setup-%1.exe"_q.arg(code);
}

[[nodiscard]] QByteArray SignedText(const Release &release) {
	return u"novagram-update\n%1\n%2\n%3\n%4\n"_q
		.arg(QString::fromLatin1(kPlatform))
		.arg(release.code)
		.arg(release.size)
		.arg(QString::fromLatin1(release.sha256))
		.toUtf8();
}

[[nodiscard]] std::optional<Release> ParseRelease(const QByteArray &bytes) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(bytes, &error);
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		return std::nullopt;
	}
	const auto root = document.object();
	const auto code = root.value(u"code"_q).toInteger();
	const auto result = Release{
		.code = quint32(std::clamp(code, qint64(0), qint64(999999999))),
		.url = root.value(u"url"_q).toString(),
		.size = root.value(u"size"_q).toInteger(),
		.sha256 = root.value(u"sha256"_q).toString().toLatin1().toLower(),
	};
	const auto signature = QByteArray::fromBase64(
		root.value(u"signature"_q).toString().toLatin1());
	const auto key = Core::Updates::ManifestKey{
		.ed25519 = true,
		.x = QByteArray::fromBase64(kPublicKey),
	};
	if (result.code != code
		|| !result.code
		|| result.size <= 0
		|| result.size > kMaxInstallerSize
		|| result.sha256.size() != 64
		|| !QUrl(result.url).isValid()
		|| !Core::Updates::VerifySignature(
			key,
			SignedText(result),
			signature)) {
		return std::nullopt;
	}
	return result;
}

[[nodiscard]] bool FileMatches(const QString &path, const Release &release) {
	auto file = QFile(path);
	if (file.size() != release.size || !file.open(QIODevice::ReadOnly)) {
		return false;
	}
	auto hash = QCryptographicHash(QCryptographicHash::Sha256);
	return hash.addData(&file) && (hash.result().toHex() == release.sha256);
}

[[nodiscard]] QNetworkRequest MakeRequest(const QString &url) {
	auto result = QNetworkRequest(QUrl(url));
	result.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
	result.setTransferTimeout(kTransferTimeout);
	return result;
}

void SetStatus(Status status) {
	Instance->status = status;
	Instance->changes.fire_copy(status);
}

void Schedule(crl::time delay) {
	if (Automatic()) {
		Instance->timer.callOnce(delay);
	}
}

void Fail(const QString &reason) {
	LOG(("Novagram Update Error: %1").arg(reason));
	SetStatus({ .state = State::Failed });
	Schedule(kRetryInterval);
}

void SetReady(const QString &path) {
	LOG(("Novagram Update: %1 is ready.").arg(path));
	Instance->installer = path;
	SetStatus({ .state = State::Ready });
}

void Download(const Release &release) {
	const auto path = Folder() + InstallerName(release.code);
	QDir(Folder()).removeRecursively();
	QDir().mkpath(Folder());

	const auto file = std::make_shared<QFile>(path + u".part"_q);
	if (!file->open(QIODevice::WriteOnly)) {
		Fail(u"Could not write %1."_q.arg(file->fileName()));
		return;
	}
	const auto hash = std::make_shared<QCryptographicHash>(
		QCryptographicHash::Sha256);
	const auto received = std::make_shared<int64>(0);
	const auto network = &Instance->network;
	const auto reply = network->get(MakeRequest(release.url));
	SetStatus({ .state = State::Download, .total = release.size });

	const auto consume = [=] {
		const auto bytes = reply->readAll();
		if (bytes.isEmpty()) {
			return true;
		}
		const auto was = *received;
		*received += bytes.size();
		if (*received > release.size || file->write(bytes) != bytes.size()) {
			return false;
		}
		hash->addData(bytes);
		if ((was * 100 / release.size) != (*received * 100 / release.size)) {
			SetStatus({
				.state = State::Download,
				.ready = *received,
				.total = release.size,
			});
		}
		return true;
	};
	QObject::connect(
		reply,
		&QNetworkReply::readyRead,
		network,
		[=] {
			if (!consume()) {
				reply->abort();
			}
		});
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		network,
		[=] {
			reply->deleteLater();
			const auto ok = consume()
				&& (reply->error() == QNetworkReply::NoError)
				&& (*received == release.size)
				&& (hash->result().toHex() == release.sha256);
			file->close();
			if (!ok) {
				file->remove();
				Fail(u"Bad download, %1 of %2 bytes, %3."_q
					.arg(*received)
					.arg(release.size)
					.arg(reply->errorString()));
				return;
			} else if (!file->rename(path)) {
				file->remove();
				Fail(u"Could not rename to %1."_q.arg(path));
				return;
			}
			SetReady(path);
		});
}

void Process(const Release &release) {
	if (release.code <= quint32(AppVersion)) {
		QDir(Folder()).removeRecursively();
		SetStatus({ .state = State::Latest });
		Schedule(kCheckInterval);
		return;
	}
	const auto path = Folder() + InstallerName(release.code);
	crl::async([=] {
		const auto ready = FileMatches(path, release);
		crl::on_main([=] {
			if (!Instance) {
				return;
			} else if (ready) {
				SetReady(path);
			} else {
				Download(release);
			}
		});
	});
}

} // namespace

bool Supported() {
#ifdef Q_OS_WIN
	static const auto result = [] {
		const auto registry = QSettings(
			QString::fromLatin1(kUninstallKey),
			QSettings::NativeFormat);
		const auto path = registry.value(u"InstallLocation"_q).toString();
		const auto normalize = [](const QString &path) {
			return QDir::cleanPath(path).toLower();
		};
		return !path.isEmpty() && (normalize(path) == normalize(cExeDir()));
	}();
	return result;
#else // Q_OS_WIN
	return false;
#endif // Q_OS_WIN
}

bool Automatic() {
	return Get().autoUpdate();
}

void SetAutomatic(bool value) {
	Get().setAutoUpdate(value);
	if (!Instance) {
		return;
	} else if (value) {
		Check();
	} else {
		Instance->timer.cancel();
	}
}

void Start() {
	if (Instance || !Supported()) {
		return;
	}
	Instance = std::make_unique<Updater>();
	Instance->timer.setCallback([] { Check(); });
	QFile::remove(Folder() + InstallerName(AppVersion));
	Schedule(kFirstCheckDelay);
}

void Finish() {
	Instance = nullptr;
}

void Check() {
	if (!Instance) {
		return;
	}
	const auto state = Instance->status.state;
	if (state == State::Checking
		|| state == State::Download
		|| state == State::Ready) {
		return;
	}
	Instance->timer.cancel();
	SetStatus({ .state = State::Checking });

	const auto network = &Instance->network;
	const auto reply = network->get(
		MakeRequest(QString::fromLatin1(kFeedUrl)));
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		network,
		[=] {
			reply->deleteLater();
			if (reply->error() != QNetworkReply::NoError) {
				Fail(u"Feed request failed, %1."_q.arg(reply->errorString()));
			} else if (const auto release = ParseRelease(reply->readAll())) {
				Process(*release);
			} else {
				Fail(u"Bad feed."_q);
			}
		});
}

void Install() {
	if (!Instance || Instance->status.state != State::Ready) {
		return;
	}
	PendingInstaller = Instance->installer;
	Core::Quit();
}

void LaunchInstaller() {
#ifdef Q_OS_WIN
	if (PendingInstaller.isEmpty()) {
		return;
	}
	const auto path = QDir::toNativeSeparators(
		PendingInstaller).toStdWString();
	const auto result = ShellExecuteW(
		nullptr,
		nullptr,
		path.c_str(),
		L"/SILENT /SUPPRESSMSGBOXES /NORESTART /NOCANCEL /relaunch=1",
		nullptr,
		SW_SHOWNORMAL);
	if (int64(result) <= 32) {
		LOG(("Novagram Update Error: Could not launch %1, result %2.")
			.arg(PendingInstaller)
			.arg(int64(result)));
	}
#endif // Q_OS_WIN
}

Status Current() {
	return Instance ? Instance->status : Status();
}

rpl::producer<Status> Value() {
	if (!Instance) {
		return rpl::single(Status());
	}
	return rpl::single(
		Instance->status
	) | rpl::then(Instance->changes.events());
}

} // namespace Fenix::AppUpdate
