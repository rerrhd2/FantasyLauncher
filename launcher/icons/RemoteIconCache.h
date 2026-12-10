// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QHash>
#include <QIcon>
#include <QImage>
#include <QObject>
#include <QQueue>
#include <QUrl>
#include <functional>
#include <memory>

class HttpMetaCache;
class QNetworkAccessManager;

// Shared by resource pages and both modpack browsers; independent of account APIs.
class RemoteIconCache : public QObject {
    Q_OBJECT
   public:
    struct Result {
        QImage image;
        QString path;
    };
    using Callback = std::function<void(const Result&)>;

    RemoteIconCache(QNetworkAccessManager* network, HttpMetaCache* cache, QObject* parent = nullptr);
    static RemoteIconCache* applicationInstance();
    static QIcon placeholder();
    static QList<QUrl> urls(const QString& primary, const QStringList& fallbacks = {});
    static QString relativePath(const QList<QUrl>& urls);

    // Only validated, normalized RGBA images and PNG paths can reach a callback.
    // Requests are deduplicated and capped at eight concurrent downloads globally.
    void request(const QString& base, const QList<QUrl>& urls, QObject* context, Callback callback, const QString& legacyName = {});

   private:
    struct Work;
    void prepare(const std::shared_ptr<Work>& work);
    void pump();
    void download(const std::shared_ptr<Work>& work);
    void retryOrFallback(const std::shared_ptr<Work>& work, bool temporary, int delayMs);
    void complete(const std::shared_ptr<Work>& work, const Result& result);
    bool store(const std::shared_ptr<Work>& work, const QImage& image, QString* error);

    QNetworkAccessManager* m_network;
    HttpMetaCache* m_cache;
    QHash<QString, std::shared_ptr<Work>> m_pending;
    QQueue<std::shared_ptr<Work>> m_queue;
    int m_active = 0;
};
