// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QPointer>
#include <QTimer>

#include "minecraft/auth/AuthStep.h"
#include "minecraft/auth/ElyBy.h"

class QNetworkAccessManager;

// The manager is injectable for offline tests. Production endpoints are fixed;
// credentials can never be directed at a user-provided authentication server.
class ElyByAuthStep : public AuthStep {
    Q_OBJECT
   public:
    ElyByAuthStep(AccountData* data, bool refresh, ElyBy::Credentials credentials = {}, QNetworkAccessManager* network = nullptr);
    ~ElyByAuthStep() override;
    QString describe() override;
    void perform() override;
    void abort() override;

   private:
    enum class Phase { Authentication, Profile, Skin };
    void send(const QUrl& url, const QByteArray& body = {});
    void readResponse();
    void requestFinished();
    void stopReply();
    void finish(AccountTaskState state, const QString& message);

    bool m_refresh;
    bool m_done = false;
    Phase m_phase = Phase::Authentication;
    ElyBy::Credentials m_credentials;
    QNetworkAccessManager* m_network;
    QPointer<QNetworkReply> m_reply;
    QByteArray m_response;
    QTimer m_timeout;
};
