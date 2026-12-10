// SPDX-License-Identifier: GPL-3.0-only
#include "ElyBy.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>

namespace {
QString normalizedUuid(QString value)
{
    static const QRegularExpression pattern(QStringLiteral("^(?:[0-9a-fA-F]{32}|[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12})$"));
    if (!pattern.match(value).hasMatch())
        return {};
    value.remove('-');
    return value == QString(32, '0') ? QString() : value.toLower();
}

bool validName(const QString& name)
{
    if (name.isEmpty() || name.size() > 64)
        return false;
    for (const auto character : name) {
        if (character.isSpace() || !character.isPrint())
            return false;
    }
    return true;
}
}  // namespace

namespace ElyBy {
void Credentials::clear()
{
    username.clear();
    password.fill(QChar(0));
    password.clear();
    otp.fill(QChar(0));
    otp.clear();
}

QUrl authenticationUrl(bool refresh)
{
    return QUrl(refresh ? QStringLiteral("https://authserver.ely.by/auth/refresh")
                        : QStringLiteral("https://authserver.ely.by/auth/authenticate"));
}

QUrl profileUrl(const QString& uuid)
{
    const auto id = normalizedUuid(uuid);
    return id.isEmpty() ? QUrl() : QUrl(QStringLiteral("https://authserver.ely.by/session/profile/") + id);
}

QUrl skinManagementUrl()
{
    return QUrl(QStringLiteral("https://ely.by/skins"));
}

QJsonObject authenticationPayload(const Credentials& credentials, const QString& clientToken)
{
    auto password = credentials.password;
    if (!credentials.otp.isEmpty())
        password += ':' + credentials.otp;
    return { { "username", credentials.username.trimmed() }, { "password", password }, { "clientToken", clientToken },
             { "requestUser", true }, { "agent", QJsonObject{ { "name", "Minecraft" }, { "version", 1 } } } };
}

QJsonObject refreshPayload(const AccountData& data)
{
    return { { "accessToken", data.accessToken() }, { "clientToken", data.yggdrasilToken.extra.value("clientToken").toString() },
             { "requestUser", true } };
}

bool applyAuthenticationResponse(AccountData& data, const QJsonObject& response)
{
    // Validate the entire response before replacing an existing session. Ely.by
    // authentication is not a Microsoft entitlement or proof of game ownership.
    if (data.type != AccountType::ElyBy)
        return false;
    const auto token = response.value("accessToken").toString();
    static const QRegularExpression tokenPattern(QStringLiteral("^[A-Za-z0-9._~+/-]+={0,2}$"));
    if (token.isEmpty() || token.size() > 16384 || token == "0" || token == "offline" || !tokenPattern.match(token).hasMatch())
        return false;
    const auto clientToken = response.value("clientToken").toString();
    if (clientToken.isEmpty() || clientToken != data.yggdrasilToken.extra.value("clientToken").toString())
        return false;
    const auto profile = response.value("selectedProfile").toObject();
    const auto uuid = normalizedUuid(profile.value("id").toString());
    const auto name = profile.value("name").toString();
    if (uuid.isEmpty() || !validName(name))
        return false;
    // A refresh must not silently switch identities.
    if (!data.minecraftProfile.id.isEmpty() && normalizedUuid(data.minecraftProfile.id) != uuid)
        return false;

    data.yggdrasilToken.token = token;
    data.yggdrasilToken.issueInstant = QDateTime::currentDateTimeUtc();
    data.yggdrasilToken.notAfter = data.yggdrasilToken.issueInstant.addSecs(24 * 3600);
    data.yggdrasilToken.validity = Validity::Certain;
    data.minecraftProfile.id = uuid;
    data.minecraftProfile.name = name;
    data.minecraftProfile.validity = Validity::Certain;
    return true;
}

bool needsTwoFactor(const QJsonObject& response)
{
    return response.value("errorMessage").toString() == QStringLiteral("Account protected with two factor auth.");
}

QUrl skinUrl(const QJsonObject& response, const QString& expectedUuid)
{
    const auto expected = normalizedUuid(expectedUuid);
    if (expected.isEmpty() || normalizedUuid(response.value("id").toString()) != expected)
        return {};
    for (const auto& value : response.value("properties").toArray()) {
        const auto property = value.toObject();
        if (property.value("name").toString() != "textures")
            continue;
        const auto encoded = property.value("value").toString().toLatin1();
        if (encoded.size() > 128 * 1024)
            return {};
        const auto decoded = QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
        const auto document = QJsonDocument::fromJson(decoded);
        if (!document.isObject())
            return {};
        const auto textures = document.object();
        if (textures.contains("profileId") && normalizedUuid(textures.value("profileId").toString()) != expected)
            return {};
        QUrl url(textures.value("textures").toObject().value("SKIN").toObject().value("url").toString());
        const auto host = url.host().toLower();
        // Only public provider texture hosts; never fetch arbitrary/local URLs
        // supplied in profile metadata. These requests carry no account token.
        if (!url.isValid() || !url.userInfo().isEmpty() || url.port(-1) != -1 ||
            !(host == "ely.by" || host.endsWith(".ely.by") || host == "textures.minecraft.net"))
            return {};
        if (url.scheme() == "http")
            url.setScheme("https");
        return url.scheme() == "https" ? url : QUrl();
    }
    return {};
}

QByteArray skinPreview(const QByteArray& png)
{
    if (png.isEmpty() || png.size() > 4 * 1024 * 1024)
        return {};
    QBuffer input;
    input.setData(png);
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input, "PNG");
    const auto size = reader.size();
    if (size.width() < 64 || size.width() > 2048 || size.width() % 64 ||
        !(size.height() == size.width() || size.height() * 2 == size.width()))
        return {};
    auto image = reader.read();
    if (image.isNull())
        return {};
    image = image.scaled(64, size.height() * 64 / size.width(), Qt::IgnoreAspectRatio, Qt::FastTransformation);
    QByteArray output;
    QBuffer buffer(&output);
    buffer.open(QIODevice::WriteOnly);
    return image.save(&buffer, "PNG") ? output : QByteArray();
}

QString injectorVersion()
{
    return QStringLiteral("1.2.8");
}

QUrl injectorDownloadUrl()
{
    return QUrl(QStringLiteral("https://authlib-injector.yushi.moe/artifact/56/authlib-injector-1.2.8.jar"));
}

QByteArray injectorSha256()
{
    return QByteArray::fromHex("9c7f4343e6c82034958ffb48c14a2cb0c85928be7283103ce17da00c6d5a7b10");
}

QString injectorPath(const QString& librariesDirectory)
{
    return QDir(librariesDirectory).absoluteFilePath(QStringLiteral("org/fantasylauncher/authlib-injector/1.2.8/authlib-injector-1.2.8.jar"));
}

bool verifyInjector(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > 16 * 1024 * 1024)
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) && hash.result() == injectorSha256();
}

bool supportsVersion(const QString& minecraftVersion)
{
    // Stable release names only. Unknown snapshots/modded version strings must
    // not be advertised as verified or silently started without skin support.
    static const QRegularExpression stable(QStringLiteral("^(\\d+)\\.(\\d+)(?:\\.(\\d+))?$"));
    const auto match = stable.match(minecraftVersion);
    if (!match.hasMatch())
        return false;
    const auto major = match.captured(1).toInt();
    const auto minor = match.captured(2).toInt();
    const auto patch = match.captured(3).toInt();
    return major > 1 || (major == 1 && (minor > 7 || (minor == 7 && patch >= 10)));
}

bool appendInjectorArguments(QStringList& arguments, const QString& path, QString& error)
{
    for (const auto& argument : arguments) {
        if (argument.startsWith("-javaagent:") && argument.contains("authlib-injector", Qt::CaseInsensitive)) {
            error = QObject::tr("Уберите вручную добавленный authlib-injector из аргументов Java: Fantasy подключает его для Ely.by автоматически.");
            return false;
        }
    }
    if (path.contains('=') || path.contains('\n') || path.contains('\r') || path.contains(QChar(0)) || !verifyInjector(path)) {
        error = QObject::tr("Не удалось проверить authlib-injector (SHA-256). Повторите запуск с подключением к интернету; путь не должен содержать знак =.");
        return false;
    }
    arguments.prepend(QStringLiteral("-javaagent:") + QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()) +
                      QStringLiteral("=https://account.ely.by/api/authlib-injector"));
    return true;
}
}  // namespace ElyBy
