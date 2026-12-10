// SPDX-License-Identifier: GPL-3.0-only
#include "ElyByAuthStep.h"

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QUuid>

#include "Application.h"

ElyByAuthStep::ElyByAuthStep(AccountData* data, bool refresh, ElyBy::Credentials credentials, QNetworkAccessManager* network)
    : AuthStep(data), m_refresh(refresh), m_credentials(std::move(credentials)), m_network(network)
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        finish(m_phase == Phase::Authentication ? AccountTaskState::STATE_OFFLINE : AccountTaskState::STATE_WORKING,
               tr("Истекло время ожидания Ely.by. Попробуйте ещё раз."));
    });
}

ElyByAuthStep::~ElyByAuthStep()
{
    abort();
}

QString ElyByAuthStep::describe()
{
    return tr("Вход в Ely.by и загрузка скина");
}

void ElyByAuthStep::perform()
{
    if (m_done)
        return;
    if (m_data->type != AccountType::ElyBy) {
        finish(AccountTaskState::STATE_FAILED_SOFT, tr("Неверный тип аккаунта для Ely.by."));
        return;
    }
    if (!m_network)
        m_network = APPLICATION->network();
    if (m_refresh && (m_data->accessToken().isEmpty() || m_data->yggdrasilToken.extra.value("clientToken").toString().isEmpty())) {
        finish(AccountTaskState::STATE_FAILED_HARD, tr("Сессия Ely.by отсутствует. Добавьте аккаунт Ely.by заново."));
        return;
    }
    if (!m_refresh) {
        if (m_credentials.username.trimmed().isEmpty() || m_credentials.password.isEmpty()) {
            finish(AccountTaskState::STATE_FAILED_SOFT, tr("Введите логин и пароль Ely.by."));
            return;
        }
        if (m_data->yggdrasilToken.extra.value("clientToken").toString().isEmpty())
            m_data->yggdrasilToken.extra["clientToken"] = QUuid::createUuid().toString(QUuid::Id128);
    }
    const auto payload = m_refresh ? ElyBy::refreshPayload(*m_data)
                                   : ElyBy::authenticationPayload(m_credentials, m_data->yggdrasilToken.extra.value("clientToken").toString());
    m_credentials.clear();
    send(ElyBy::authenticationUrl(m_refresh), QJsonDocument(payload).toJson(QJsonDocument::Compact));
}

void ElyByAuthStep::send(const QUrl& url, const QByteArray& body)
{
    stopReply();
    m_response.fill(0);
    m_response.clear();
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "FantasyLauncher/1.1");
    request.setRawHeader("Accept", m_phase == Phase::Skin ? "image/png" : "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(30000);
    if (m_phase == Phase::Authentication) {
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        m_reply = m_network->post(request, body);
    } else {
        m_reply = m_network->get(request);
    }
    m_reply->setReadBufferSize(64 * 1024);
    connect(m_reply, &QNetworkReply::readyRead, this, &ElyByAuthStep::readResponse);
    connect(m_reply, &QNetworkReply::finished, this, &ElyByAuthStep::requestFinished);
    // An overall deadline also bounds a slow trickle of data.
    m_timeout.start(35000);
}

void ElyByAuthStep::readResponse()
{
    if (!m_reply || m_done)
        return;
    const qsizetype limit = m_phase == Phase::Skin ? 4 * 1024 * 1024 : 512 * 1024;
    const auto advertised = m_reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    if (advertised > limit || m_reply->bytesAvailable() > limit - m_response.size()) {
        finish(m_phase == Phase::Authentication ? AccountTaskState::STATE_FAILED_SOFT : AccountTaskState::STATE_WORKING,
               tr("Ответ Ely.by превысил допустимый размер."));
        return;
    }
    m_response += m_reply->readAll();
}

void ElyByAuthStep::requestFinished()
{
    if (!m_reply || m_done)
        return;
    readResponse();
    if (!m_reply || m_done)
        return;
    const auto status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto networkError = m_reply->error();
    m_data->networkError = m_phase == Phase::Authentication ? networkError : QNetworkReply::NoError;
    stopReply();

    if (m_phase == Phase::Authentication) {
        const auto document = QJsonDocument::fromJson(m_response);
        if (status == 200 && networkError == QNetworkReply::NoError) {
            if (!document.isObject() || !ElyBy::applyAuthenticationResponse(*m_data, document.object())) {
                finish(AccountTaskState::STATE_FAILED_SOFT, tr("Ely.by вернул некорректную сессию. Вход не выполнен."));
                return;
            }
            m_phase = Phase::Profile;
            send(ElyBy::profileUrl(m_data->profileId()));
            return;
        }
        // Do not log or display untrusted response bodies, echoed credentials,
        // access tokens, or Qt error strings containing them. No POST retries
        // and no redirects are permitted for authentication requests.
        if (status == 401 && ElyBy::needsTwoFactor(document.object())) {
            finish(AccountTaskState::STATE_FAILED_SOFT, tr("В аккаунте Ely.by включена двухфакторная защита. Введите пароль и текущий 6-значный код 2FA."));
        } else if (status == 401 || status == 403 || status == 400) {
            finish(m_refresh ? AccountTaskState::STATE_FAILED_HARD : AccountTaskState::STATE_FAILED_SOFT,
                   m_refresh ? tr("Сессия Ely.by истекла. Войдите в аккаунт заново.") : tr("Неверный логин, пароль или код 2FA Ely.by."));
        } else if (status == 429) {
            finish(AccountTaskState::STATE_FAILED_SOFT, tr("Слишком много попыток входа в Ely.by. Подождите и повторите вручную."));
        } else {
            finish(AccountTaskState::STATE_OFFLINE, tr("Не удалось связаться с Ely.by по защищённому соединению. Проверьте сеть и повторите вход."));
        }
        return;
    }

    // A preview is optional. A CDN/profile failure must not destroy an otherwise
    // valid login; the Java agent loads the actual game textures independently.
    if (status != 200 || networkError != QNetworkReply::NoError) {
        finish(AccountTaskState::STATE_WORKING, tr("Вход Ely.by выполнен; превью скина временно недоступно."));
        return;
    }
    if (m_phase == Phase::Profile) {
        const auto url = ElyBy::skinUrl(QJsonDocument::fromJson(m_response).object(), m_data->profileId());
        if (url.isEmpty()) {
            m_data->minecraftProfile.skin = Skin{};
            finish(AccountTaskState::STATE_WORKING, tr("Вход Ely.by выполнен."));
            return;
        }
        m_data->minecraftProfile.skin.url = url.toString();
        m_phase = Phase::Skin;
        send(url);
    } else {
        const auto preview = ElyBy::skinPreview(m_response);
        if (!preview.isEmpty())
            m_data->minecraftProfile.skin.data = preview;
        finish(AccountTaskState::STATE_WORKING, tr("Вход Ely.by выполнен."));
    }
}

void ElyByAuthStep::stopReply()
{
    m_timeout.stop();
    if (m_reply) {
        disconnect(m_reply, nullptr, this, nullptr);
        if (!m_reply->isFinished())
            m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
}

void ElyByAuthStep::finish(AccountTaskState state, const QString& message)
{
    if (m_done)
        return;
    m_done = true;
    stopReply();
    m_credentials.clear();
    m_response.fill(0);
    m_response.clear();
    emit finished(state, message);
}

void ElyByAuthStep::abort()
{
    m_done = true;
    stopReply();
    m_credentials.clear();
    m_response.fill(0);
    m_response.clear();
}
