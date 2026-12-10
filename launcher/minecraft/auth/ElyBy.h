// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QUrl>

#include "AccountData.h"

namespace ElyBy {

struct Credentials {
    QString username;
    QString password;
    QString otp;
    void clear();
};

QUrl authenticationUrl(bool refresh);
QUrl profileUrl(const QString& uuid);
QUrl skinManagementUrl();
QJsonObject authenticationPayload(const Credentials& credentials, const QString& clientToken);
QJsonObject refreshPayload(const AccountData& data);
bool applyAuthenticationResponse(AccountData& data, const QJsonObject& response);
bool needsTwoFactor(const QJsonObject& response);
QUrl skinUrl(const QJsonObject& response, const QString& expectedUuid);
QByteArray skinPreview(const QByteArray& png);

QString injectorVersion();
QUrl injectorDownloadUrl();
QByteArray injectorSha256();
QString injectorPath(const QString& librariesDirectory);
bool verifyInjector(const QString& path);
bool supportsVersion(const QString& minecraftVersion);
bool appendInjectorArguments(QStringList& arguments, const QString& path, QString& error);

}  // namespace ElyBy
