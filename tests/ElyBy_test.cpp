// SPDX-License-Identifier: GPL-3.0-only
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <cstring>

#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AuthFlow.h"
#include "minecraft/auth/ElyBy.h"
#include "minecraft/auth/ElyByInjectorTask.h"
#include "ui/dialogs/ElyByLoginDialog.h"

namespace {
const QString ProfileId = QStringLiteral("ffc8fdc95824509e8a57c99b940fb996");

QJsonObject authentication(const QString& clientToken = QStringLiteral("test-client"))
{
    return { { "accessToken", "synthetic-session-token" }, { "clientToken", clientToken },
             { "selectedProfile", QJsonObject{ { "id", ProfileId }, { "name", "ElyTest" } } } };
}

QJsonObject profile(const QString& url = QStringLiteral("http://ely.by/storage/skins/test.png"))
{
    const QJsonObject textures{ { "profileId", ProfileId },
                               { "textures", QJsonObject{ { "SKIN", QJsonObject{ { "url", url } } } } } };
    return { { "id", ProfileId },
             { "properties", QJsonArray{ QJsonObject{ { "name", "textures" },
                                                       { "value", QString::fromLatin1(QJsonDocument(textures).toJson().toBase64()) } } } } };
}

QByteArray png(int width = 64, int height = 64)
{
    QImage image(width, height, QImage::Format_RGBA8888);
    image.fill(Qt::green);
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return data;
}

AccountData accountData()
{
    AccountData data;
    data.type = AccountType::ElyBy;
    data.yggdrasilToken.extra["clientToken"] = "test-client";
    return data;
}

struct Response {
    QByteArray body;
    int status = 200;
    QNetworkReply::NetworkError error = QNetworkReply::NoError;
    bool hang = false;
};

class FakeReply : public QNetworkReply {
   public:
    FakeReply(const QNetworkRequest& request, Response response, QObject* parent)
        : QNetworkReply(parent), m_body(std::move(response.body))
    {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, response.status);
        setHeader(QNetworkRequest::ContentLengthHeader, m_body.size());
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        if (!response.hang) {
            QTimer::singleShot(0, this, [this, error = response.error] {
                if (error != QNetworkReply::NoError)
                    setError(error, QStringLiteral("synthetic network error"));
                emit readyRead();
                if (isFinished())
                    return;
                setFinished(true);
                emit finished();
            });
        }
    }
    void abort() override
    {
        if (isFinished())
            return;
        setError(QNetworkReply::OperationCanceledError, "aborted");
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override { return m_body.size() - m_position + QNetworkReply::bytesAvailable(); }

   protected:
    qint64 readData(char* output, qint64 maximum) override
    {
        const auto count = qMin(maximum, qint64(m_body.size()) - m_position);
        if (!count)
            return -1;
        std::memcpy(output, m_body.constData() + m_position, size_t(count));
        m_position += count;
        return count;
    }

   private:
    QByteArray m_body;
    qint64 m_position = 0;
};

class FakeNetwork : public QNetworkAccessManager {
   public:
    QList<Response> responses;
    QList<QNetworkRequest> requests;
    QList<QByteArray> bodies;
    QList<Operation> operations;

   protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request, QIODevice* outgoing = nullptr) override
    {
        requests.append(request);
        bodies.append(outgoing ? outgoing->readAll() : QByteArray());
        operations.append(operation);
        const auto response = responses.isEmpty() ? Response{ {}, 500, QNetworkReply::UnknownServerError } : responses.takeFirst();
        return new FakeReply(request, response, this);
    }
};

Response json(const QJsonObject& value, int status = 200)
{
    return { QJsonDocument(value).toJson(QJsonDocument::Compact), status };
}
}  // namespace

class ElyByTest : public QObject {
    Q_OBJECT
   private slots:
    void endpointsAndPayloads()
    {
        QCOMPARE(ElyBy::authenticationUrl(false).toString(), "https://authserver.ely.by/auth/authenticate");
        QCOMPARE(ElyBy::authenticationUrl(true).toString(), "https://authserver.ely.by/auth/refresh");
        QCOMPARE(ElyBy::profileUrl(ProfileId).toString(), "https://authserver.ely.by/session/profile/" + ProfileId);
        QVERIFY(ElyBy::profileUrl("../../arbitrary").isEmpty());
        const auto payload = ElyBy::authenticationPayload({ " me@example.test ", "password-for-test", "123456" }, "client");
        QCOMPARE(payload.value("username").toString(), "me@example.test");
        QCOMPARE(payload.value("password").toString(), "password-for-test:123456");
        QCOMPARE(payload.value("clientToken").toString(), "client");
        auto data = accountData();
        data.yggdrasilToken.token = "synthetic-session-token";
        const auto refresh = ElyBy::refreshPayload(data);
        QVERIFY(!refresh.contains("password") && !refresh.contains("username"));
        QCOMPARE(refresh.value("accessToken").toString(), data.accessToken());
        ElyBy::Credentials credentials{ "user", "secret", "123456" };
        credentials.clear();
        QVERIFY(credentials.username.isEmpty() && credentials.password.isEmpty() && credentials.otp.isEmpty());
    }

    void responseValidation_data()
    {
        QTest::addColumn<QJsonObject>("response");
        QTest::addColumn<bool>("valid");
        QTest::newRow("valid") << authentication() << true;
        QTest::newRow("no-token") << QJsonObject{ { "selectedProfile", authentication().value("selectedProfile") }, { "clientToken", "test-client" } } << false;
        for (const auto& token : { QStringLiteral("0"), QStringLiteral("offline"), QStringLiteral("bad\ntoken"), QString(17000, 'x') }) {
            auto value = authentication();
            value["accessToken"] = token;
            QTest::newRow(qPrintable("bad-token-" + QString::number(token.size()))) << value << false;
        }
        auto value = authentication();
        value["clientToken"] = "other-client";
        QTest::newRow("wrong-client") << value << false;
        for (const auto& id : { QStringLiteral(""), QStringLiteral("../id"), QString(32, '0') }) {
            value = authentication();
            value["selectedProfile"] = QJsonObject{ { "id", id }, { "name", "ElyTest" } };
            QTest::newRow(qPrintable("bad-id-" + QString::number(id.size()))) << value << false;
        }
        value = authentication();
        value["selectedProfile"] = QJsonObject{ { "id", ProfileId }, { "name", "bad\nname" } };
        QTest::newRow("invalid-name") << value << false;
    }

    void responseValidation()
    {
        QFETCH(QJsonObject, response);
        QFETCH(bool, valid);
        auto data = accountData();
        data.yggdrasilToken.token = "previous-token";
        QCOMPARE(ElyBy::applyAuthenticationResponse(data, response), valid);
        if (!valid)
            QCOMPARE(data.accessToken(), "previous-token");
        else {
            QCOMPARE(data.minecraftProfile.id, ProfileId);
            QCOMPARE(data.minecraftProfile.name, "ElyTest");
            QCOMPARE(data.minecraftProfile.validity, Validity::Certain);
            QVERIFY(!data.minecraftEntitlement.ownsMinecraft);
        }
    }

    void refreshCannotSwitchIdentityOrProvider()
    {
        auto data = accountData();
        data.minecraftProfile.id = QString(32, '1');
        QVERIFY(!ElyBy::applyAuthenticationResponse(data, authentication()));
        data.type = AccountType::MSA;
        data.minecraftProfile.id.clear();
        QVERIFY(!ElyBy::applyAuthenticationResponse(data, authentication()));
    }

    void textureUrls_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<QString>("expected");
        QTest::newRow("ely-http-upgraded") << "http://ely.by/storage/skin.png" << "https://ely.by/storage/skin.png";
        QTest::newRow("ely-subdomain") << "https://textures.ely.by/skin.png" << "https://textures.ely.by/skin.png";
        QTest::newRow("mojang-public-texture") << "https://textures.minecraft.net/texture/hash" << "https://textures.minecraft.net/texture/hash";
        for (const auto& url : { "http://localhost/skin", "http://127.0.0.1/skin", "file:///C:/skin.png", "https://ely.by.evil.test/skin",
                                 "https://evil.test/skin", "https://user:pass@ely.by/skin", "https://ely.by:8080/skin", "ftp://ely.by/skin" })
            QTest::newRow(url) << QString::fromLatin1(url) << QString();
    }

    void textureUrls()
    {
        QFETCH(QString, url);
        QFETCH(QString, expected);
        QCOMPARE(ElyBy::skinUrl(profile(url), ProfileId).toString(), expected);
        QVERIFY(ElyBy::skinUrl(profile(url), QString(32, '1')).isEmpty());
    }

    void previewBounds()
    {
        QVERIFY(!ElyBy::skinPreview(png()).isEmpty());
        QVERIFY(!ElyBy::skinPreview(png(64, 32)).isEmpty());
        const auto preview = ElyBy::skinPreview(png(128, 128));
        QCOMPARE(QImage::fromData(preview).size(), QSize(64, 64));
        QVERIFY(ElyBy::skinPreview(png(63, 64)).isEmpty());
        QVERIFY(ElyBy::skinPreview(png(64, 16)).isEmpty());
        QVERIFY(ElyBy::skinPreview(QByteArray(4 * 1024 * 1024 + 1, 'x')).isEmpty());
        QVERIFY(ElyBy::skinPreview("not-png").isEmpty());
    }

    void loginTransportAndPreview()
    {
        auto data = accountData();
        FakeNetwork network;
        network.responses = { json(authentication()), json(profile()), { png() } };
        AuthFlow flow(&data, AuthFlow::Action::Login, { "test@example.test", "not-a-real-password", "123456" }, &network);
        QSignalSpy success(&flow, &Task::succeeded);
        QSignalSpy failure(&flow, &Task::failed);
        flow.start();
        QTRY_COMPARE(success.count(), 1);
        QCOMPARE(failure.count(), 0);
        QCOMPARE(data.accountState, AccountState::Online);
        QVERIFY(!data.minecraftProfile.skin.data.isEmpty());
        QCOMPARE(network.requests.size(), 3);
        QCOMPARE(network.operations.first(), QNetworkAccessManager::PostOperation);
        QCOMPARE(network.operations.at(1), QNetworkAccessManager::GetOperation);
        const auto payload = QJsonDocument::fromJson(network.bodies.first()).object();
        QCOMPARE(payload.value("password").toString(), "not-a-real-password:123456");
        for (int i = 0; i < network.requests.size(); ++i) {
            const auto& request = network.requests.at(i);
            QCOMPARE(request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(), int(QNetworkRequest::ManualRedirectPolicy));
            QVERIFY(request.rawHeader("Authorization").isEmpty());
            if (i > 0)
                QVERIFY(network.bodies.at(i).isEmpty());
        }
        const auto saved = QJsonDocument(data.saveState()).toJson();
        QVERIFY(!saved.contains("not-a-real-password") && !saved.contains("123456") && !saved.contains("test@example.test"));
    }

    void authenticationErrors_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<bool>("refresh");
        QTest::newRow("password-error") << 401 << QByteArray("{\"errorMessage\":\"echoed-secret-password\"}") << false;
        QTest::newRow("two-factor") << 401 << QByteArray("{\"errorMessage\":\"Account protected with two factor auth.\"}") << false;
        QTest::newRow("expired-refresh") << 401 << QByteArray("{}") << true;
        QTest::newRow("rate-limit") << 429 << QByteArray("{}") << false;
        QTest::newRow("server-error") << 500 << QByteArray("<html>error</html>") << false;
        QTest::newRow("redirect-not-followed") << 302 << QByteArray() << false;
        QTest::newRow("invalid-json") << 200 << QByteArray("not-json") << false;
        QTest::newRow("invalid-profile") << 200 << QByteArray("{}") << false;
        QTest::newRow("bounded-json") << 200 << QByteArray(512 * 1024 + 1, 'x') << false;
    }

    void authenticationErrors()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(bool, refresh);
        auto data = accountData();
        data.yggdrasilToken.token = "existing-session";
        FakeNetwork network;
        network.responses = { { body, status } };
        AuthFlow flow(&data, refresh ? AuthFlow::Action::Refresh : AuthFlow::Action::Login,
                      { "user", "echoed-secret-password", {} }, &network);
        QSignalSpy failed(&flow, &Task::failed);
        flow.start();
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(!flow.wasSuccessful());
        QCOMPARE(network.requests.size(), 1);  // No authentication retries.
        QVERIFY(!flow.failReason().contains("echoed-secret-password"));
        if (refresh && status == 401)
            QCOMPARE(flow.taskState(), AccountTaskState::STATE_FAILED_HARD);
        flow.start();
        QCOMPARE(failed.count(), 2);
        QVERIFY(!flow.wasSuccessful());
        QCOMPARE(network.requests.size(), 1);
    }

    void networkAndTlsErrors_data()
    {
        QTest::addColumn<int>("error");
        QTest::newRow("ssl") << int(QNetworkReply::SslHandshakeFailedError);
        QTest::newRow("connection") << int(QNetworkReply::ConnectionRefusedError);
        QTest::newRow("timeout") << int(QNetworkReply::TimeoutError);
    }

    void networkAndTlsErrors()
    {
        QFETCH(int, error);
        auto data = accountData();
        FakeNetwork network;
        network.responses = { { {}, 0, QNetworkReply::NetworkError(error) } };
        AuthFlow flow(&data, AuthFlow::Action::Login, { "user", "secret", {} }, &network);
        QSignalSpy failed(&flow, &Task::failed);
        flow.start();
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(network.requests.size(), 1);
        QCOMPARE(data.networkError, QNetworkReply::NetworkError(error));
        QVERIFY(data.accessToken().isEmpty());
    }

    void refreshAndOptionalPreviewFailure()
    {
        auto data = accountData();
        data.yggdrasilToken.token = "previous-token";
        FakeNetwork network;
        network.responses = { json(authentication()), { {}, 503 } };
        AuthFlow flow(&data, AuthFlow::Action::Refresh, {}, &network);
        QSignalSpy success(&flow, &Task::succeeded);
        flow.start();
        QTRY_COMPARE(success.count(), 1);
        QCOMPARE(network.requests.first().url(), ElyBy::authenticationUrl(true));
        const auto payload = QJsonDocument::fromJson(network.bodies.first()).object();
        QCOMPARE(payload.value("accessToken").toString(), "previous-token");
        QVERIFY(!payload.contains("password"));
        QCOMPARE(data.accessToken(), "synthetic-session-token");
    }

    void abortDoesNotMutateOrCompleteTwice()
    {
        auto data = accountData();
        FakeNetwork network;
        network.responses = { { {}, 200, QNetworkReply::NoError, true } };
        AuthFlow flow(&data, AuthFlow::Action::Login, { "user", "secret", {} }, &network);
        QSignalSpy done(&flow, &Task::finished);
        QSignalSpy success(&flow, &Task::succeeded);
        flow.start();
        QVERIFY(flow.abort());
        QTRY_COMPARE(done.count(), 1);
        QCOMPARE(success.count(), 0);
        QCOMPARE(flow.getState(), Task::State::AbortedByUser);
        QVERIFY(data.accessToken().isEmpty());
    }

    void serializationAndProviderIsolation()
    {
        QVERIFY(MinecraftAccount::createBlankElyBy()->profileIdentifier().isEmpty());
        auto data = accountData();
        QVERIFY(ElyBy::applyAuthenticationResponse(data, authentication()));
        auto ely = MinecraftAccount::loadFromJsonV3(data.saveState());
        QVERIFY(ely);
        QCOMPARE(ely->accountType(), AccountType::ElyBy);
        QCOMPARE(ely->typeString(), "mojang");
        QCOMPARE(ely->profileIdentifier(), "elyby:" + ProfileId);
        QVERIFY(!ely->accountData()->minecraftEntitlement.ownsMinecraft);

        auto microsoft = MinecraftAccount::createBlankMSA();
        microsoft->accountData()->minecraftProfile.id = ProfileId;
        microsoft->accountData()->minecraftProfile.name = "ElyTest";
        AccountList list;
        list.addAccount(microsoft);
        list.addAccount(ely);
        QCOMPARE(list.count(), 2);
        QCOMPARE(list.findAccountByProfileId(ProfileId), 0);
        QCOMPARE(list.findAccountByProfileId("elyby:" + ProfileId), 1);
        list.setDefaultAccount(ely);
        auto replacement = MinecraftAccount::loadFromJsonV3(data.saveState());
        list.addAccount(replacement);
        QCOMPARE(list.count(), 2);
        QCOMPARE(list.defaultAccount(), replacement);
        QCOMPARE(list.at(0), microsoft);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        list.setListFilePath(directory.filePath("accounts.json"), false);
        QVERIFY(list.saveList());
        AccountList restored;
        restored.setListFilePath(directory.filePath("accounts.json"), false);
        QVERIFY(restored.loadList());
        QCOMPARE(restored.count(), 2);
        QCOMPARE(restored.defaultAccount()->accountType(), AccountType::ElyBy);
    }

    void sessionAndOriginalAccountRegression()
    {
        auto data = accountData();
        QVERIFY(ElyBy::applyAuthenticationResponse(data, authentication()));
        auto ely = MinecraftAccount::loadFromJsonV3(data.saveState());
        auto session = std::make_shared<AuthSession>();
        session->launchMode = LaunchMode::Normal;
        ely->fillSession(session);
        QVERIFY(session->ely_by);
        QCOMPARE(session->user_type, "mojang");
        QCOMPARE(session->uuid, ProfileId);
        QCOMPARE(session->account_id, ely->internalId());
        QCOMPARE(session->access_token, "synthetic-session-token");
        session->MakeOffline("Player");
        QVERIFY(!session->ely_by && session->account_id.isEmpty());

        auto offline = MinecraftAccount::createOffline("ExistingOffline");
        offline->fillSession(session);
        QVERIFY(!session->ely_by);
        QCOMPARE(session->user_type, "offline");
        QCOMPARE(session->access_token, "0");
        auto offlineFlow = offline->login();
        offlineFlow->start();
        QVERIFY(offlineFlow->wasSuccessful());
        const auto saved = offline->saveToJson();
        QCOMPARE(saved.value("type").toString(), "Offline");
        QVERIFY(MinecraftAccount::loadFromJsonV3(saved));
        auto microsoft = MinecraftAccount::createBlankMSA();
        microsoft->fillSession(session);
        QCOMPARE(session->user_type, "msa");
        QVERIFY(!session->ely_by);
    }

    void supportedVersions_data()
    {
        QTest::addColumn<QString>("version");
        QTest::addColumn<bool>("supported");
        for (const auto& version : { "1.7.10", "1.8.9", "1.12.2", "1.16.5", "1.20.1", "1.21.1", "26.1" })
            QTest::newRow(version) << QString::fromLatin1(version) << true;
        for (const auto& version : { "1.6.4", "1.7.2", "1.7.9", "1.7", "b1.7.3", "24w12a", "", "custom" })
            QTest::newRow(version) << QString::fromLatin1(version) << false;
    }

    void supportedVersions()
    {
        QFETCH(QString, version);
        QFETCH(bool, supported);
        QCOMPARE(ElyBy::supportsVersion(version), supported);
    }

    void injectorRejectsBadFilesAndConflicts()
    {
        QTemporaryDir directory;
        const auto path = ElyBy::injectorPath(directory.path());
        QVERIFY(!ElyBy::verifyInjector(path));
        QString error;
        QStringList arguments{ "-Xmx2G" };
        QVERIFY(!ElyBy::appendInjectorArguments(arguments, path, error));
        QCOMPARE(arguments.size(), 1);
        QVERIFY(!error.isEmpty());
        arguments << "-javaagent:/custom/authlib-injector.jar=other.example";
        QVERIFY(!ElyBy::appendInjectorArguments(arguments, path, error));
        QVERIFY(error.contains("вручную"));
        QFile file(directory.filePath("invalid.jar"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("PK invalid archive");
        file.close();
        QVERIFY(!ElyBy::verifyInjector(file.fileName()));
    }

    void injectorDownloadFailurePreservesCache()
    {
        QTemporaryDir directory;
        const auto path = ElyBy::injectorPath(directory.path());
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("previous-invalid-cache");
        file.close();
        FakeNetwork network;
        network.responses = { { "malicious-or-incomplete-jar" } };
        ElyByInjectorTask task(directory.path(), &network);
        QSignalSpy failed(&task, &Task::failed);
        task.start();
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(network.requests.size(), 1);
        QCOMPARE(network.requests.first().url(), ElyBy::injectorDownloadUrl());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), "previous-invalid-cache");
        QVERIFY(!ElyBy::verifyInjector(path));
    }

    void pinnedInjectorInstallReuseAndRecovery()
    {
        // Optional real upstream fixture, never a private runtime or user file.
        // The exact upstream SHA-256 is mandatory even in this test.
        const auto fixture = qEnvironmentVariable("FANTASY_ELYBY_TEST_AGENT");
        if (fixture.isEmpty())
            QSKIP("Set FANTASY_ELYBY_TEST_AGENT to the pinned official 1.2.8 JAR for positive install/reuse/recovery checks.");
        QVERIFY(ElyBy::verifyInjector(fixture));
        QFile source(fixture);
        QVERIFY(source.open(QIODevice::ReadOnly));
        const auto jar = source.readAll();
        QTemporaryDir directory;
        const auto libraries = directory.filePath("libraries with spaces");
        const auto path = ElyBy::injectorPath(libraries);
        {
            FakeNetwork network;
            network.responses = { { jar } };
            ElyByInjectorTask task(libraries, &network);
            QSignalSpy success(&task, &Task::succeeded);
            task.start();
            QTRY_COMPARE(success.count(), 1);
            QVERIFY(ElyBy::verifyInjector(path));
            QCOMPARE(network.requests.size(), 1);
        }
        {
            FakeNetwork network;
            ElyByInjectorTask task(libraries, &network);
            task.start();
            QVERIFY(task.wasSuccessful());
            QVERIFY(network.requests.isEmpty());
        }
        QStringList arguments{ "-Xmx2G", "-javaagent:other-custom-agent.jar" };
        QString error;
        QVERIFY(ElyBy::appendInjectorArguments(arguments, path, error));
        QVERIFY(arguments.first().startsWith("-javaagent:"));
        QVERIFY(arguments.first().endsWith("=https://account.ely.by/api/authlib-injector"));
        QCOMPARE(arguments.size(), 3);
        QFile corrupt(path);
        QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        corrupt.write("corrupted-cache");
        corrupt.close();
        QVERIFY(!ElyBy::verifyInjector(path));
        FakeNetwork network;
        network.responses = { { jar } };
        ElyByInjectorTask recovery(libraries, &network);
        QSignalSpy success(&recovery, &Task::succeeded);
        recovery.start();
        QTRY_COMPARE(success.count(), 1);
        QVERIFY(ElyBy::verifyInjector(path));
        QCOMPARE(network.requests.size(), 1);

        QFile::remove(path);
        FakeNetwork retryNetwork;
        retryNetwork.responses = { { "incomplete-jar" }, { jar } };
        ElyByInjectorTask retried(libraries, &retryNetwork);
        QSignalSpy failed(&retried, &Task::failed);
        QSignalSpy retriedSuccess(&retried, &Task::succeeded);
        retried.start();
        QTRY_COMPARE(failed.count(), 1);
        retried.start();
        QTRY_COMPARE(retriedSuccess.count(), 1);
        QVERIFY(ElyBy::verifyInjector(path));
        QCOMPARE(retryNetwork.requests.size(), 2);
    }

    void injectorAbortLeavesNoFinalFile()
    {
        QTemporaryDir directory;
        FakeNetwork network;
        network.responses = { { {}, 200, QNetworkReply::NoError, true } };
        ElyByInjectorTask task(directory.path(), &network);
        QSignalSpy done(&task, &Task::finished);
        task.start();
        QVERIFY(task.abort());
        QCOMPARE(done.count(), 1);
        QVERIFY(!QFileInfo::exists(ElyBy::injectorPath(directory.path())));
    }

    void loginDialogDoesNotAttemptNetworkBeforeSubmit()
    {
        ElyByLoginDialog dialog;
        auto* password = dialog.findChild<QLineEdit*>("elyByPassword");
        auto* otp = dialog.findChild<QLineEdit*>("elyByOtp");
        QVERIFY(password && otp);
        QCOMPARE(password->echoMode(), QLineEdit::Password);
        QCOMPARE(otp->echoMode(), QLineEdit::Password);
        auto* button = dialog.findChild<QPushButton*>("elyBySignIn");
        QVERIFY(button && button->isEnabled());
        button->click();  // Empty credentials are rejected locally.
        QVERIFY(button->isEnabled());
    }
};

QTEST_MAIN(ElyByTest)
#include "ElyBy_test.moc"
