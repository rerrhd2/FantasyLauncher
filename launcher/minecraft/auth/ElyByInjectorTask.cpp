// SPDX-License-Identifier: GPL-3.0-only
#include "ElyByInjectorTask.h"

#include "Application.h"
#include "ElyBy.h"
#include "FileSystem.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

ElyByInjectorTask::ElyByInjectorTask(QString librariesDirectory, QNetworkAccessManager* network)
    : m_librariesDirectory(std::move(librariesDirectory)), m_network(network)
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, &ElyByInjectorTask::fail);
}

ElyByInjectorTask::~ElyByInjectorTask()
{
    cleanup();
}

void ElyByInjectorTask::executeTask()
{
    // TaskStepWrapper can retry the same Task after failure/cancellation.
    cleanup();
    m_hash.reset();
    m_received = 0;
    setStatus(tr("Ely.by: проверка authlib-injector"));
    const auto path = ElyBy::injectorPath(m_librariesDirectory);
    if (ElyBy::verifyInjector(path)) {
        emitSucceeded();
        return;
    }
    if (!m_network)
        m_network = APPLICATION->network();
    setStatus(tr("Ely.by: загрузка authlib-injector %1").arg(ElyBy::injectorVersion()));
    if (!FS::ensureFilePathExists(path)) {
        fail();
        return;
    }
    m_file = std::make_unique<QSaveFile>(path);
    m_file->setDirectWriteFallback(false);
    if (!m_file->open(QIODevice::WriteOnly)) {
        fail();
        return;
    }
    QNetworkRequest request(ElyBy::injectorDownloadUrl());
    request.setRawHeader("User-Agent", "FantasyLauncher/1.1");
    request.setRawHeader("Accept", "application/java-archive, application/octet-stream");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(30000);
    m_reply = m_network->get(request);
    m_reply->setReadBufferSize(64 * 1024);
    connect(m_reply, &QNetworkReply::readyRead, this, &ElyByInjectorTask::readResponse);
    connect(m_reply, &QNetworkReply::finished, this, &ElyByInjectorTask::completeDownload);
    m_timeout.start(120000);
}

bool ElyByInjectorTask::abort()
{
    if (!isRunning())
        return false;
    cleanup();
    emitAborted();
    return true;
}

void ElyByInjectorTask::readResponse()
{
    if (!isRunning() || !m_reply || !m_file)
        return;
    const auto advertised = m_reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    if (advertised > 16 * 1024 * 1024 || m_reply->bytesAvailable() > 16 * 1024 * 1024 - m_received) {
        fail();
        return;
    }
    const auto bytes = m_reply->readAll();
    m_received += bytes.size();
    m_hash.addData(bytes);
    if (m_file->write(bytes) != bytes.size()) {
        fail();
        return;
    }
    setProgress(m_received, advertised > 0 ? advertised : -1);
}

void ElyByInjectorTask::completeDownload()
{
    readResponse();
    if (!isRunning() || !m_reply || !m_file)
        return;
    const auto path = m_file->fileName();
    if (m_reply->error() != QNetworkReply::NoError || m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 ||
        m_hash.result() != ElyBy::injectorSha256() || !m_file->commit()) {
        fail();
        return;
    }
    cleanup();
    if (ElyBy::verifyInjector(path))
        emitSucceeded();
    else
        fail();
}

void ElyByInjectorTask::cleanup()
{
    m_timeout.stop();
    if (m_reply) {
        disconnect(m_reply, nullptr, this, nullptr);
        if (!m_reply->isFinished())
            m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    if (m_file) {
        m_file->cancelWriting();
        m_file.reset();
    }
}

void ElyByInjectorTask::fail()
{
    if (!isRunning())
        return;
    cleanup();
    emitFailed(tr("Не удалось загрузить и проверить authlib-injector для Ely.by (SHA-256). Проверьте интернет, доступ к папке библиотек и повторите запуск."));
}
