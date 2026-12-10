// SPDX-License-Identifier: GPL-3.0-only
#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <webp/encode.h>

#include "icons/IconImage.h"
#include "icons/RemoteIconCache.h"
#include "net/HttpMetaCache.h"
#include "modplatform/ModIndex.h"
#include "modplatform/flame/FlamePackIndex.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"

namespace {
QByteArray encoded(const char* format)
{
    QImage image(32, 32, QImage::Format_RGBA8888);
    image.fill(QColor(255, 0, 0));
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, format);
    return bytes;
}

QByteArray animatedGif()
{
    // Pillow-generated 32x32 animation: red first, blue second.
    return QByteArray::fromBase64(
        "R0lGODlhIAAgAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQACgAAACwAAAAAIAAgAAAINQABCBxIsKDBgwgTKlzIsKHDhxAjSpxIsaLFixgzatzIsaPHjyBDihxJsqTJkyhTqlzJUmRAACH5BAEKAAEALAAAAAAgACAAgQAA/wAAAAAAAAAAAAg1AAEIHEiwoMGDCBMqXMiwocOHECNKnEixosWLGDNq3Mixo8ePIEOKHEmypMmTKFOqXMlSZEAAOw==");
}

QByteArray animatedWebp()
{
    // Pillow/libwebp-generated red then blue, with full composited canvases.
    return QByteArray::fromBase64(
        "UklGRuQAAABXRUJQVlA4WAoAAAACAAAAHwAAHwAAQU5JTQYAAAAAAAAAAABBTk1GXAAAAAAAAAAAAB8AAB8AAGQAAAJWUDggRAAAALADAJ0BKiAAIAA+bTSWR6QjIiEoCACADYllAMkCgH4AAtaQY7UAAP7wm0P/yC5YXXI1//ID/kB/yA//kB/+m9mp84AAQU5NRlQAAAAAAAAAAAAfAAAfAABkAAAAVlA4IDwAAADUAgCdASogACAAPm00lkeCgIAAANiWUAdgAExQ4dowAP75Hdv//kB//kB//kB//ID//iF3shz/9P4AAAA=");
}

QByteArray staticGif()
{
    auto bytes = animatedGif();
    const auto secondFrame = bytes.indexOf(QByteArray::fromHex("21f904"), bytes.indexOf(QByteArray::fromHex("21f904")) + 1);
    return bytes.left(secondFrame) + ';';
}

QByteArray requestHeader(const QByteArray& request, const QByteArray& name)
{
    for (const auto& line : request.split('\n')) {
        const auto separator = line.indexOf(':');
        if (separator > 0 && line.left(separator).trimmed().toLower() == name.toLower())
            return line.mid(separator + 1).trimmed();
    }
    return {};
}

class CountingNetwork : public QNetworkAccessManager {
   public:
    QHash<QString, int> gets;

   protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request, QIODevice* outgoingData = nullptr) override
    {
        if (operation == GetOperation)
            ++gets[request.url().path()];
        return QNetworkAccessManager::createRequest(operation, request, outgoingData);
    }
};

QByteArray avif()
{
    // FFmpeg/libaom-generated 32x32 lossless red, 10-bit YUV444 AVIF.
    return QByteArray::fromBase64(
        "AAAAIGZ0eXBhdmlmAAAAAGF2aWZtaWYxbWlhZk1BMUEAAAD5bWV0YQAAAAAAAAAvaGRscgAAAAAAAAAAcGljdAAAAAAAAAAAAAAAAFBpY3R1cmVIYW5kbGVyAAAAAA5waXRtAAAAAAABAAAAHmlsb2MAAAAARAAAAQABAAAAAQAAASEAAAAgAAAAKGlpbmYAAAAAAAEAAAAaaW5mZQIAAAAAAQAAYXYwMUNvbG9yAAAAAGppcHJwAAAAS2lwY28AAAAUaXNwZQAAAAAAAAAgAAAAIAAAABBwaXhpAAAAAAMKCgoAAAAMYXYxQ4EgQAAAAAATY29scm5jbHgAAgACAAIAAAAAF2lwbWEAAAAAAAAAAQABBAECgwQAAAAobWRhdAoFOBE/9uEyFxAAAAAvOsLoX7wRuJUMcXfJM5FnuEJg");
}

class IconServer : public QTcpServer {
   public:
    QHash<QString, int> hits;
    QList<QByteArray> requests;
    int active = 0;
    int maximumActive = 0;

    IconServer()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (hasPendingConnections()) {
                auto* socket = nextPendingConnection();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    auto bytes = socket->property("request").toByteArray() + socket->readAll();
                    socket->setProperty("request", bytes);
                    if (!bytes.contains("\r\n\r\n") || socket->property("handled").toBool())
                        return;
                    socket->setProperty("handled", true);
                    auto path = QString::fromLatin1(bytes.split(' ').value(1));
                    requests.append(bytes);
                    auto count = ++hits[path];
                    ++active;
                    maximumActive = qMax(active, maximumActive);
                    QTimer::singleShot(25, socket, [this, socket, path, count] {
                        --active;
                        // Exhaust Qt's one automatic resend too, so the shared
                        // cache's own network-error retry is actually exercised.
                        if ((path == "/closed" && count <= 2) || path == "/network-fail") {
                            socket->disconnectFromHost();
                            return;
                        }
                        QByteArray status = "200 OK";
                        QByteArray headers = "Content-Type: image/png\r\n";
                        QByteArray body = encoded("PNG");
                        if (path == "/404") {
                            status = "404 Not Found";
                            body = "missing";
                        } else if (path == "/503" || (path == "/retry500" && count == 1)) {
                            status = "503 Service Unavailable";
                            body = "temporary";
                        } else if (path == "/retry429" && count == 1) {
                            status = "429 Too Many Requests";
                            headers += "Retry-After: 1\r\n";
                            body = "temporary";
                        } else if (path == "/redirect") {
                            status = "302 Found";
                            headers += "Location: /png\r\n";
                            body.clear();
                        } else if (path == "/wrong-mime") {
                            body = animatedWebp();
                        } else if (path == "/html") {
                            body = "<html>Not an image</html>";
                        }
                        socket->write("HTTP/1.1 " + status + "\r\n" + headers + "Content-Length: " + QByteArray::number(body.size()) +
                                      "\r\nConnection: close\r\n\r\n" + body);
                        socket->disconnectFromHost();
                    });
                });
            }
        });
    }

    QUrl url(const QString& path) const { return QUrl(QString("http://127.0.0.1:%1%2").arg(serverPort()).arg(path)); }
};
}  // namespace

class IconImageTest : public QObject {
    Q_OBJECT
   private slots:
    void decode_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("PNG") << encoded("PNG");
        QTest::newRow("JPEG") << encoded("JPG");
        QTest::newRow("BMP") << encoded("BMP");
        QTest::newRow("static GIF") << staticGif();
        QTest::newRow("animated GIF first frame") << animatedGif();
        QTest::newRow("animated WebP first frame") << animatedWebp();
        QTest::newRow("10-bit AVIF") << avif();
        QTest::newRow("SVG") << QByteArray("<svg xmlns='http://www.w3.org/2000/svg' width='32' height='32'><rect width='32' height='32' "
                                          "fill='red'/></svg>");
        QImage image(32, 32, QImage::Format_RGBA8888);
        image.fill(Qt::red);
        uint8_t* output = nullptr;
        auto length = WebPEncodeLosslessRGBA(image.constBits(), 32, 32, static_cast<int>(image.bytesPerLine()), &output);
        QTest::newRow("static WebP") << QByteArray(reinterpret_cast<const char*>(output), static_cast<qsizetype>(length));
        WebPFree(output);
    }

    void decode()
    {
        QFETCH(QByteArray, bytes);
        auto decoded = IconImage::decode(bytes);
        QVERIFY2(!decoded.image.isNull(), qPrintable(decoded.error));
        QCOMPARE(decoded.image.size(), QSize(96, 96));
        QCOMPARE(decoded.image.format(), QImage::Format_RGBA8888);
        auto center = decoded.image.pixelColor(48, 48);
        QVERIFY(center.red() > 240 && center.green() < 15 && center.blue() < 15 && center.alpha() == 255);
    }

    void rejectInvalidAndLarge()
    {
        QVERIFY(IconImage::decode({}).image.isNull());
        QVERIFY(IconImage::decode("<html>error</html>").image.isNull());
        QVERIFY(IconImage::decode(QByteArray(IconImage::MaxBytes + 1, 'x')).image.isNull());
        auto svg = QByteArray("<svg xmlns='http://www.w3.org/2000/svg' width='99999' height='99999'></svg>");
        QVERIFY(IconImage::decode(svg).image.isNull());
        QImage large(IconImage::MaxDimension + 1, 1, QImage::Format_RGBA8888);
        large.fill(Qt::red);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        QVERIFY(large.save(&buffer, "PNG"));
        QVERIFY(IconImage::decode(png).image.isNull());
    }

    void aspectRatioAndAlpha()
    {
        QImage wide(80, 40, QImage::Format_RGBA8888);
        wide.fill(QColor(255, 0, 0, 128));
        auto image = IconImage::normalize(wide);
        QCOMPARE(image.size(), QSize(96, 96));
        QCOMPARE(image.format(), QImage::Format_RGBA8888);
        QCOMPARE(image.pixelColor(48, 0).alpha(), 0);
        QCOMPARE(image.pixelColor(48, 23).alpha(), 0);
        QCOMPARE(image.pixelColor(48, 24).alpha(), 128);
        QCOMPARE(image.pixelColor(48, 71).alpha(), 128);
        QCOMPARE(image.pixelColor(48, 72).alpha(), 0);
        QVERIFY(image.pixelColor(48, 48).red() > 240);
    }

    void providerUrlFallbacks()
    {
        ModPlatform::IndexedPack pack;
        QJsonObject flame{ { "id", 42 }, { "name", "Fixture" }, { "slug", "fixture" },
                           { "logo", QJsonObject{ { "thumbnailUrl", "https://example.org/thumbnail.webp" },
                                                  { "url", "https://example.org/original.png" } } } };
        QVERIFY(Flame::Parse::loadIndexedPack(pack, flame).has_value());
        QCOMPARE(pack.logoUrl, QString("https://example.org/thumbnail.webp"));
        QCOMPARE(pack.logoUrlFallbacks, QStringList{ "https://example.org/original.png" });
        flame["logo"] = QJsonObject{ { "url", "https://example.org/original.png" } };
        QVERIFY(Flame::Parse::loadIndexedPack(pack, flame).has_value());
        QCOMPARE(pack.logoUrl, QString("https://example.org/original.png"));
        QJsonObject modrinth{ { "id", "fixture" }, { "title", "Fixture" }, { "project_type", "mod" },
                              { "icon_url", "https://cdn.modrinth.com/icon.webp" },
                              { "url", "https://modrinth.com/mod/fixture" } };
        QVERIFY(Modrinth::Parse::loadIndexedPack(pack, modrinth).has_value());
        QCOMPARE(pack.logoUrl, QString("https://cdn.modrinth.com/icon.webp"));
        QVERIFY(pack.logoUrlFallbacks.isEmpty());
        modrinth["thumbnailUrl"] = "https://cdn.modrinth.com/thumbnail.png";
        modrinth["icon"] = QJsonObject{ { "thumbnailUrl", "https://cdn.modrinth.com/thumbnail.png" },
                                       { "url", "https://cdn.modrinth.com/original.png" } };
        QVERIFY(Modrinth::Parse::loadIndexedPack(pack, modrinth).has_value());
        QCOMPARE(pack.logoUrlFallbacks, (QStringList{ "https://cdn.modrinth.com/thumbnail.png", "https://cdn.modrinth.com/original.png" }));
        modrinth.remove("icon_url");
        QVERIFY(Modrinth::Parse::loadIndexedPack(pack, modrinth).has_value());
        QCOMPARE(pack.logoUrl, QString("https://cdn.modrinth.com/thumbnail.png"));
        QCOMPARE(pack.logoUrlFallbacks, QStringList{ "https://cdn.modrinth.com/original.png" });
        modrinth.remove("thumbnailUrl");
        modrinth.remove("icon");
        QVERIFY(Modrinth::Parse::loadIndexedPack(pack, modrinth).has_value());
        QVERIFY(pack.logoUrl.isEmpty());  // The top-level project webpage is not an icon fallback.
        QVERIFY(pack.logoUrlFallbacks.isEmpty());
        flame.remove("logo");
        QVERIFY(Flame::Parse::loadIndexedPack(pack, flame).has_value());
        QVERIFY(pack.logoUrl.isEmpty());
        QVERIFY(pack.logoUrlFallbacks.isEmpty());
        QVERIFY(RemoteIconCache::urls("", { "https://example.org/original.png" }).size() == 1);
        QVERIFY(RemoteIconCache::urls("file:///private.png").isEmpty());
    }

    void pngAtomicValidation()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        auto path = temp.filePath("nested/normalized.png");
        QString error;
        QVERIFY2(IconImage::savePng(path, IconImage::decode(animatedWebp()).image, &error), qPrintable(error));
        QVERIFY(!IconImage::readPng(path).isNull());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("<html>stale error page</html>");
        file.close();
        QVERIFY(IconImage::readPng(path, &error).isNull());
        QVERIFY(!error.isEmpty());
        QVERIFY(IconImage::savePng(path, IconImage::decode(avif()).image));
        QVERIFY(!IconImage::readPng(path).isNull());
        QVERIFY(!IconImage::savePng(path, {}));
        QVERIFY(!IconImage::readPng(path).isNull());  // A failed write cannot damage a good cache entry.
    }

    void cacheDownloadRecoveryAndMigration()
    {
        IconServer server;
        QTemporaryDir temp;
        HttpMetaCache meta;
        meta.addBase("test", temp.path());
        QNetworkAccessManager network;
        RemoteIconCache cache(&network, &meta);
        int finished = 0;
        RemoteIconCache::Result result;
        auto receive = [&](const auto& value) { result = value; ++finished; };
        const QList<QUrl> sources{ server.url("/wrong-mime") };
        cache.request("test", sources, this, receive);
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QVERIFY(!result.image.isNull());
        QVERIFY(!IconImage::readPng(result.path).isNull());
        QCOMPARE(server.hits["/wrong-mime"], 1);
        cache.request("test", sources, this, receive);
        QTRY_COMPARE_WITH_TIMEOUT(finished, 2, 5000);
        QCOMPARE(server.hits["/wrong-mime"], 1);
        QFile file(result.path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("broken PNG cache");
        file.close();
        cache.request("test", sources, this, receive);
        QTRY_COMPARE_WITH_TIMEOUT(finished, 3, 5000);
        QCOMPARE(server.hits["/wrong-mime"], 2);
        QVERIFY(!IconImage::readPng(result.path).isNull());
        auto legacy = temp.filePath("logos/old-icon.webp");
        QFile old(legacy);
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write(animatedWebp());
        old.close();
        cache.request("test", { server.url("/legacy") }, this, receive, "old-icon.webp");
        QTRY_COMPARE_WITH_TIMEOUT(finished, 4, 5000);
        QCOMPARE(server.hits["/legacy"], 0);
        QVERIFY(result.path.endsWith(".png"));
        QVERIFY(!IconImage::readPng(result.path).isNull());
    }

    void retriesRedirectFallbackAndPlaceholder()
    {
        IconServer server;
        QTemporaryDir temp;
        HttpMetaCache meta;
        meta.addBase("test", temp.path());
        CountingNetwork network;
        RemoteIconCache cache(&network, &meta);
        int finished = 0;
        int valid = 0;
        auto receive = [&](const auto& result) { ++finished; valid += !result.image.isNull(); };
        for (const auto& path : { "/retry429", "/retry500", "/closed", "/redirect" })
            cache.request("test", { server.url(path) }, this, receive);
        cache.request("test", { server.url("/404"), server.url("/png") }, this, receive);
        cache.request("test", {}, this, receive);
        cache.request("test", { server.url("/503") }, this, receive);
        cache.request("test", { server.url("/network-fail") }, this, receive);
        cache.request("test", { server.url("/html"), server.url("/png") }, this, receive);
        QTRY_COMPARE_WITH_TIMEOUT(finished, 9, 10000);
        QCOMPARE(valid, 6);
        QCOMPARE(server.hits["/retry429"], 2);
        QCOMPARE(server.hits["/retry500"], 2);
        QVERIFY(server.hits["/closed"] >= 3);
        QCOMPARE(network.gets["/closed"], 2);
        QCOMPARE(network.gets["/network-fail"], 3);
        QCOMPARE(server.hits["/html"], 3);
        QCOMPARE(server.hits["/404"], 1);
        QCOMPARE(server.hits["/503"], 3);
        QVERIFY(!RemoteIconCache::placeholder().pixmap(64, 64).isNull());
        for (const auto& request : server.requests) {
            QCOMPARE(requestHeader(request, "User-Agent"), QByteArray("FantasyLauncher/1.0"));
            QCOMPARE(requestHeader(request, "Accept"), QByteArray("image/*"));
        }
        QVERIFY(!QFileInfo::exists(temp.filePath(RemoteIconCache::relativePath({ server.url("/503") }))));
        QVERIFY(!QFileInfo::exists(temp.filePath(RemoteIconCache::relativePath({ server.url("/network-fail") }))));
    }

    void staleInvalidCache_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("HTML") << QByteArray("<html>old CDN error</html>");
        QTest::newRow("truncated PNG") << encoded("PNG").left(40);
        QTest::newRow("raw WebP with PNG extension") << animatedWebp();
        QTest::newRow("non-normalized PNG") << encoded("PNG");
    }

    void staleInvalidCache()
    {
        QFETCH(QByteArray, bytes);
        IconServer server;
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        HttpMetaCache meta;
        meta.addBase("test", temp.path());
        CountingNetwork network;
        RemoteIconCache cache(&network, &meta);
        const QList<QUrl> sources{ server.url("/stale") };
        auto relative = RemoteIconCache::relativePath(sources);
        auto entry = meta.resolveEntry("test", relative);
        QVERIFY(QDir().mkpath(QFileInfo(entry->getFullPath()).absolutePath()));
        QFile file(entry->getFullPath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        entry->setMD5Sum(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex()));
        entry->setLocalChangedTimestamp(QFileInfo(file).lastModified().toMSecsSinceEpoch());
        entry->makeEternal(true);
        entry->setETag("raw-source-etag");
        entry->setRemoteChangedTimestamp("Wed, 09 Dec 2026 12:00:00 GMT");
        entry->setStale(false);
        QVERIFY(meta.updateEntry(entry));
        entry->setStale(true);
        int finished = 0;
        RemoteIconCache::Result result;
        cache.request("test", sources, this, [&](const auto& value) { result = value; ++finished; });
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QVERIFY(!result.image.isNull());
        QVERIFY(!IconImage::readPng(result.path).isNull());
        QCOMPARE(network.gets["/stale"], 1);
        auto repaired = meta.resolveEntry("test", relative);
        QVERIFY(!repaired->isStale());
        QVERIFY(repaired->getETag().isEmpty());
        QVERIFY(repaired->getRemoteChangedTimestamp().isEmpty());
        for (const auto& request : server.requests) {
            QVERIFY(requestHeader(request, "If-None-Match").isEmpty());
            QVERIFY(requestHeader(request, "If-Modified-Since").isEmpty());
        }
    }

    void staleValidCacheReuseAndLegacyRecovery()
    {
        IconServer server;
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        HttpMetaCache meta;
        meta.addBase("test", temp.path());
        CountingNetwork network;
        RemoteIconCache cache(&network, &meta);
        const QList<QUrl> sources{ server.url("/already-png") };
        const auto path = temp.filePath(RemoteIconCache::relativePath(sources));
        QVERIFY(IconImage::savePng(path, IconImage::decode(encoded("PNG")).image));
        // A valid PNG with missing/stale metadata is re-registered, not fetched.
        int finished = 0;
        cache.request("test", sources, this, [&](const auto& result) { finished += !result.image.isNull(); });
        QTRY_COMPARE_WITH_TIMEOUT(finished, 1, 5000);
        QCOMPARE(network.gets["/already-png"], 0);
        QVERIFY(!meta.resolveEntry("test", RemoteIconCache::relativePath(sources))->isStale());

        const QList<QUrl> legacySources{ server.url("/bad-legacy") };
        QFile legacy(temp.filePath("logos/broken.png"));
        QVERIFY(legacy.open(QIODevice::WriteOnly));
        legacy.write("stale HTML instead of an icon");
        legacy.close();
        cache.request("test", legacySources, this, [&](const auto& result) { finished += !result.image.isNull(); }, "broken.png");
        QTRY_COMPARE_WITH_TIMEOUT(finished, 2, 5000);
        QCOMPARE(network.gets["/bad-legacy"], 1);
        QVERIFY(!legacy.exists());
        QVERIFY(!IconImage::readPng(temp.filePath(RemoteIconCache::relativePath(legacySources))).isNull());
    }

    void concurrencyAndLifetime()
    {
        IconServer server;
        QTemporaryDir temp;
        HttpMetaCache meta;
        meta.addBase("test", temp.path());
        QNetworkAccessManager network;
        RemoteIconCache cache(&network, &meta);
        int finished = 0;
        for (int i = 0; i < 20; ++i)
            cache.request("test", { server.url(QString("/concurrent-%1").arg(i)) }, this, [&](const auto&) { ++finished; });
        QTRY_COMPARE_WITH_TIMEOUT(finished, 20, 5000);
        QVERIFY(server.maximumActive >= 6 && server.maximumActive <= 8);
        const QList<QUrl> sources{ server.url("/deduplicated") };
        for (int i = 0; i < 3; ++i)
            cache.request("test", sources, this, [&](const auto&) { ++finished; });
        QTRY_COMPARE_WITH_TIMEOUT(finished, 23, 5000);
        QCOMPARE(server.hits["/deduplicated"], 1);
        auto* context = new QObject;
        cache.request("test", { server.url("/destroyed-context") }, context, [&](const auto&) { ++finished; });
        delete context;
        QTest::qWait(100);
        QCOMPARE(finished, 23);
        QCOMPARE(server.hits["/destroyed-context"], 0);
    }
};

QTEST_MAIN(IconImageTest)
#include "IconImage_test.moc"
