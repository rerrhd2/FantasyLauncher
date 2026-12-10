// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QCryptographicHash>
#include <QPointer>
#include <QSaveFile>
#include <QTimer>
#include <memory>

#include "tasks/Task.h"

class QNetworkAccessManager;
class QNetworkReply;

class ElyByInjectorTask : public Task {
    Q_OBJECT
   public:
    explicit ElyByInjectorTask(QString librariesDirectory, QNetworkAccessManager* network = nullptr);
    ~ElyByInjectorTask() override;
    bool abort() override;
    bool canAbort() const override { return true; }

   protected:
    void executeTask() override;

   private:
    QString m_librariesDirectory;
    QNetworkAccessManager* m_network;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<QSaveFile> m_file;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    qint64 m_received = 0;
    QTimer m_timeout;

    void readResponse();
    void completeDownload();
    void cleanup();
    void fail();
};
