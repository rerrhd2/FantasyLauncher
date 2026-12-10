// SPDX-License-Identifier: GPL-3.0-only
#include "RemoteIconCache.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPixmap>
#include <QTimer>
#include <algorithm>

#include "Application.h"
#include "IconImage.h"
#include "net/HttpMetaCache.h"

Q_LOGGING_CATEGORY(remoteIconLog, "launcher.icons")

struct RemoteIconCache::Work {
    struct Watcher {
        QPointer<QObject> context;
        Callback callback;
    };
    QString key;
    QString base;
    QList<QUrl> urls;
    QString legacyName;
    MetaEntryPtr entry;
    QList<Watcher> watchers;
    qsizetype candidate = 0;
    int attempt = 0;
};

RemoteIconCache::RemoteIconCache(QNetworkAccessManager* network, HttpMetaCache* cache, QObject* parent)
    : QObject(parent), m_network(network), m_cache(cache)
{
    setObjectName("FantasyRemoteIconCache");
    qCInfo(remoteIconLog) << "Qt" << qVersion() << "image formats:" << QImageReader::supportedImageFormats()
                         << "MIME types:" << QImageReader::supportedMimeTypes() << "fallbacks: libwebp, libavif/dav1d, QSvgRenderer";
}

RemoteIconCache* RemoteIconCache::applicationInstance()
{
    auto* network = APPLICATION->network();
    auto* cache = network->findChild<RemoteIconCache*>("FantasyRemoteIconCache", Qt::FindDirectChildrenOnly);
    if (!cache)
        cache = new RemoteIconCache(network, APPLICATION->metacache(), network);
    return cache;
}

QIcon RemoteIconCache::placeholder()
{
    // Raster fallback remains visible even when theme/image plugins are missing.
    static const QIcon icon = [] {
        QImage image(IconImage::Size, IconImage::Size, QImage::Format_RGBA8888);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor("#555565"), 3));
        painter.setBrush(QColor("#24242C"));
        painter.drawRoundedRect(QRectF(4, 4, 88, 88), 16, 16);
        painter.setPen(QPen(QColor("#AAAABB"), 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawRect(QRectF(24, 25, 48, 46));
        painter.drawEllipse(QPointF(58, 38), 4, 4);
        QPainterPath mountains;
        mountains.moveTo(25, 64);
        mountains.lineTo(40, 46);
        mountains.lineTo(53, 60);
        mountains.lineTo(61, 52);
        mountains.lineTo(71, 64);
        painter.drawPath(mountains);
        painter.end();
        return QIcon(QPixmap::fromImage(image));
    }();
    return icon;
}

QList<QUrl> RemoteIconCache::urls(const QString& primary, const QStringList& fallbacks)
{
    QList<QUrl> result;
    for (const auto& text : QStringList{ primary } + fallbacks) {
        QUrl url(text.trimmed());
        if (url.isValid() && !url.host().isEmpty() && (url.scheme() == "https" || url.scheme() == "http") && !result.contains(url))
            result.append(url);
    }
    return result;
}

QString RemoteIconCache::relativePath(const QList<QUrl>& urls)
{
    if (urls.isEmpty())
        return {};
    auto hash = QCryptographicHash::hash(urls.first().toEncoded(), QCryptographicHash::Sha256).toHex();
    return QString("logos/fantasy-v2/%1.png").arg(QString::fromLatin1(hash));
}

void RemoteIconCache::request(const QString& base,
                              const QList<QUrl>& sources,
                              QObject* context,
                              Callback callback,
                              const QString& legacyName)
{
    if (!context)
        return;
    QStringList sourceStrings;
    for (const auto& source : sources)
        sourceStrings.append(source.toString());
    const auto candidates = urls({}, sourceStrings);
    if (candidates.isEmpty() || m_cache->getBasePath(base).isEmpty()) {
        QTimer::singleShot(0, context, [callback = std::move(callback)] { callback({}); });
        return;
    }
    const auto key = base + '/' + relativePath(candidates);
    if (auto existing = m_pending.value(key)) {
        existing->watchers.append({ context, std::move(callback) });
        for (const auto& candidate : candidates) {
            if (!existing->urls.contains(candidate))
                existing->urls.append(candidate);
        }
        return;
    }
    auto work = std::make_shared<Work>();
    work->key = key;
    work->base = base;
    work->urls = candidates;
    work->legacyName = legacyName;
    work->watchers.append({ context, std::move(callback) });
    work->entry = m_cache->resolveEntry(base, relativePath(candidates));
    m_pending.insert(key, work);
    QTimer::singleShot(0, this, [this, work] { prepare(work); });
}

void RemoteIconCache::prepare(const std::shared_ptr<Work>& work)
{
    const auto path = work->entry->getFullPath();
    if (QFileInfo::exists(path)) {
        QString error;
        auto image = IconImage::readPng(path, &error);
        if (!image.isNull()) {
            if (work->entry->isStale())
                store(work, image, &error);
            qCInfo(remoteIconLog) << "cache=hit source=" << work->urls.first() << "path=" << path << "PNG 96x96 RGBA";
            complete(work, { image, path });
            return;
        }
        qCWarning(remoteIconLog) << "cache=invalid source=" << work->urls.first() << "path=" << path << "Qt error=" << error;
        work->entry->setStale(true);
        work->entry->setETag({});
        work->entry->setRemoteChangedTimestamp({});
        QFile::remove(path);
    }
    // Migrate the two historical caches. Raw bytes are decoded, never passed to QIcon.
    auto legacy = work->legacyName.isEmpty()
                      ? QString::fromLatin1(QCryptographicHash::hash(work->urls.first().toEncoded(), QCryptographicHash::Sha1).toHex())
                      : QFileInfo(work->legacyName).fileName();
    if (!legacy.isEmpty() && legacy != "." && legacy != "..") {
        auto entry = m_cache->resolveEntry(work->base, "logos/" + legacy);
        QFile file(entry->getFullPath());
        if (file.exists()) {
            QByteArray data;
            if (file.open(QIODevice::ReadOnly) && file.size() <= IconImage::MaxBytes)
                data = file.readAll();
            file.close();
            auto decoded = IconImage::decode(data);
            qCInfo(remoteIconLog) << "cache=legacy source=" << work->urls.first() << "signature=" << IconImage::signature(data)
                                 << "head32=" << data.left(32).toHex() << "Qt error=" << decoded.qtError << "error=" << decoded.error;
            if (!decoded.image.isNull()) {
                QString error;
                if (store(work, decoded.image, &error)) {
                    complete(work, { decoded.image, path });
                    return;
                }
                qCWarning(remoteIconLog) << "PNG cache write failed:" << path << error;
            } else {
                entry->setStale(true);
                entry->setETag({});
                entry->setRemoteChangedTimestamp({});
                QFile::remove(file.fileName());
            }
        }
    }
    qCInfo(remoteIconLog) << "cache=miss source=" << work->urls.first() << "path=" << path;
    m_queue.enqueue(work);
    pump();
}

void RemoteIconCache::pump()
{
    while (m_active < 8 && !m_queue.isEmpty()) {
        auto work = m_queue.dequeue();
        if (std::none_of(work->watchers.cbegin(), work->watchers.cend(), [](const auto& watcher) { return !watcher.context.isNull(); })) {
            m_pending.remove(work->key);
            continue;
        }
        download(work);
    }
}

void RemoteIconCache::download(const std::shared_ptr<Work>& work)
{
    ++m_active;
    ++work->attempt;
    const auto source = work->urls.at(work->candidate);
    QNetworkRequest request(source);
    request.setRawHeader("User-Agent", "FantasyLauncher/1.0");
    request.setRawHeader("Accept", "image/*");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setMaximumRedirectsAllowed(10);
    request.setTransferTimeout(30000);
    auto* reply = m_network->get(request);
    auto bytes = std::make_shared<QByteArray>();
    auto tooLarge = std::make_shared<bool>(false);
    connect(reply, &QNetworkReply::readyRead, this, [reply, bytes, tooLarge] {
        bytes->append(reply->readAll());
        if (bytes->size() > IconImage::MaxBytes) {
            *tooLarge = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, work, reply, source, bytes, tooLarge] {
        --m_active;
        bytes->append(reply->readAll());
        auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto networkError = reply->error();
        IconImage::Decoded decoded;
        decoded.qtError = "not attempted (HTTP/network failure)";
        if (networkError == QNetworkReply::NoError && status >= 200 && status < 300 && !*tooLarge)
            decoded = IconImage::decode(*bytes);
        qCInfo(remoteIconLog) << "source=" << work->urls.first() << "candidate=" << source << "final=" << reply->url()
                             << "HTTP=" << status << "Content-Type=" << reply->header(QNetworkRequest::ContentTypeHeader).toString()
                             << "attempt=" << work->attempt << "User-Agent=FantasyLauncher/1.0 Accept=image/*"
                             << "signature=" << IconImage::signature(*bytes) << "head32=" << bytes->left(32).toHex()
                             << "Qt network error=" << static_cast<int>(networkError) << reply->errorString()
                             << "Qt image error=" << decoded.qtError << "decoder=" << decoded.format << "decode error=" << decoded.error
                             << "size=" << decoded.image.size() << "oversize=" << *tooLarge;
        int delay = work->attempt * 500;
        if (status == 429) {
            bool ok = false;
            auto seconds = reply->rawHeader("Retry-After").toInt(&ok);
            if (!ok) {
                auto date = QDateTime::fromString(QString::fromLatin1(reply->rawHeader("Retry-After")), Qt::RFC2822Date);
                if (date.isValid())
                    seconds = static_cast<int>(QDateTime::currentDateTimeUtc().secsTo(date));
            }
            delay = static_cast<int>(std::clamp(static_cast<qint64>(seconds) * 1000, qint64(1000), qint64(60000)));
        }
        reply->deleteLater();
        if (!decoded.image.isNull()) {
            QString error;
            if (store(work, decoded.image, &error))
                complete(work, { decoded.image, work->entry->getFullPath() });
            else {
                qCWarning(remoteIconLog) << "PNG cache write failed:" << work->entry->getFullPath() << error;
                complete(work, {});
            }
        } else {
            const bool temporary = !*tooLarge &&
                                   (status == 429 || status == 408 || status >= 500 ||
                                    ((status == 0 || status < 400) && networkError != QNetworkReply::NoError &&
                                     networkError != QNetworkReply::SslHandshakeFailedError) ||
                                    (networkError == QNetworkReply::NoError && status >= 200 && status < 300));
            retryOrFallback(work, temporary, delay);
        }
        pump();
    });
}

void RemoteIconCache::retryOrFallback(const std::shared_ptr<Work>& work, bool temporary, int delayMs)
{
    if (temporary && work->attempt < 3) {
        qCInfo(remoteIconLog) << "retry source=" << work->urls.at(work->candidate) << "delay_ms=" << delayMs;
        QTimer::singleShot(delayMs, this, [this, work] {
            m_queue.enqueue(work);
            pump();
        });
        return;
    }
    if (++work->candidate < work->urls.size()) {
        work->attempt = 0;
        qCInfo(remoteIconLog) << "fallback source=" << work->urls.at(work->candidate);
        m_queue.enqueue(work);
        return;
    }
    qCWarning(remoteIconLog) << "Icon unavailable; using placeholder:" << work->urls.first();
    complete(work, {});
}

bool RemoteIconCache::store(const std::shared_ptr<Work>& work, const QImage& image, QString* error)
{
    const auto path = work->entry->getFullPath();
    if (!IconImage::savePng(path, image, error))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    work->entry->setMD5Sum(QString::fromLatin1(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Md5).toHex()));
    work->entry->setLocalChangedTimestamp(QFileInfo(path).lastModified().toMSecsSinceEpoch());
    work->entry->setMaximumAge(7 * 24 * 60 * 60);
    work->entry->setCurrentAge(0);
    work->entry->setLastRefresh(QDateTime::currentSecsSinceEpoch());
    work->entry->setETag({});  // Validators for raw HTTP bytes cannot validate a converted PNG.
    work->entry->setRemoteChangedTimestamp({});
    work->entry->setStale(false);
    return m_cache->updateEntry(work->entry);
}

void RemoteIconCache::complete(const std::shared_ptr<Work>& work, const Result& result)
{
    m_pending.remove(work->key);
    for (const auto& watcher : work->watchers) {
        if (watcher.context)
            watcher.callback(result);
    }
}
