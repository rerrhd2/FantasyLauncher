// SPDX-License-Identifier: GPL-3.0-only
// Real model integration. Refuses to use anything but marked disposable data.
#include "Application.h"
#include "icons/IconImage.h"
#include "icons/RemoteIconCache.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "ui/pages/modplatform/ResourceModel.h"
#include "ui/pages/modplatform/flame/FlameModel.h"
#include "ui/pages/modplatform/modrinth/ModrinthModel.h"

#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QTimer>
#include <iostream>

class SetupFilter final : public QObject {
   public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::Show && QByteArray(object->metaObject()->className()) == "SetupWizard") {
            if (auto* dialog = qobject_cast<QDialog*>(object))
                QTimer::singleShot(0, dialog, &QDialog::reject);
        }
        return false;
    }
};
static void installFilter()
{
    QCoreApplication::instance()->installEventFilter(new SetupFilter(QCoreApplication::instance()));
}
Q_COREAPP_STARTUP_FUNCTION(installFilter)

class FixtureResourceModel final : public ResourceDownload::ResourceModel {
   public:
    FixtureResourceModel(const ResourceAPI* api, QString base) : ResourceModel(nullptr, api), m_base(std::move(base)) {}
    QString metaEntryBase() const override { return m_base; }
    ResourceAPI::SearchArgs createSearchArguments() override { return {}; }
    ResourceAPI::VersionSearchArgs createVersionsArguments(const QModelIndex&) override { return {}; }
    void seed(const QList<ModPlatform::IndexedPack>& packs)
    {
        beginResetModel();
        m_packs.clear();
        for (const auto& pack : packs)
            m_packs.append(std::make_shared<ModPlatform::IndexedPack>(pack));
        endResetModel();
    }

   private:
    QString m_base;
};

int main(int argc, char** argv)
{
    const auto root = qEnvironmentVariable("FANTASY_ICON_SMOKE_DATA");
    const auto reportPath = qEnvironmentVariable("FANTASY_ICON_SMOKE_REPORT");
    const auto samplesPath = qEnvironmentVariable("FANTASY_ICON_SMOKE_SAMPLES");
    if (root.isEmpty() || reportPath.isEmpty() || samplesPath.isEmpty() ||
        !QFile::exists(QDir(root).filePath("fantasy-test-disposable.txt")))
        return 64;
    bool suppliedDir = false;
    for (int i = 1; i + 1 < argc; ++i) {
        if (QByteArray(argv[i]) == "--dir" && QDir(QString::fromLocal8Bit(argv[i + 1])).absolutePath() == QDir(root).absolutePath())
            suppliedDir = true;
    }
    if (!suppliedDir)
        return 64;
    Q_INIT_RESOURCE(multimc);
    Q_INIT_RESOURCE(backgrounds);
    Q_INIT_RESOURCE(fantasy);
    Q_INIT_RESOURCE(documents);
    Q_INIT_RESOURCE(prismlauncher);
    Q_INIT_RESOURCE(pe_dark);
    Q_INIT_RESOURCE(pe_light);
    Q_INIT_RESOURCE(pe_blue);
    Q_INIT_RESOURCE(pe_colored);
    Q_INIT_RESOURCE(breeze_dark);
    Q_INIT_RESOURCE(breeze_light);
    Q_INIT_RESOURCE(flat);
    Q_INIT_RESOURCE(flat_white);
    Q_INIT_RESOURCE(shaders);

    Application app(argc, argv);
    if (app.status() != Application::Initialized || QDir(app.dataRoot()).absolutePath() != QDir(root).absolutePath())
        return 65;
    app.setQuitOnLastWindowClosed(false);
    QFile samplesFile(samplesPath);
    if (!samplesFile.open(QIODevice::ReadOnly))
        return 66;
    const auto samples = QJsonDocument::fromJson(samplesFile.readAll()).array();
    QList<ModPlatform::IndexedPack> mods;
    QList<ModPlatform::IndexedPack> modpacks;
    QList<ModPlatform::IndexedPack> curse;
    for (const auto& value : samples) {
        const auto sample = value.toObject();
        if (sample.contains("error"))
            continue;
        ModPlatform::IndexedPack pack;
        pack.addonId = sample["id"].toString();
        pack.name = sample["name"].toString();
        pack.logoUrl = sample["url"].toString();
        // Deliberately collide legacy titles; new in-memory and disk keys must use URLs.
        pack.logoName = "identical-title.png";
        if (sample["provider"] == "CurseForge") {
            pack.provider = ModPlatform::ResourceProvider::FLAME;
            curse.append(pack);
        } else {
            pack.provider = ModPlatform::ResourceProvider::MODRINTH;
            if (sample["kind"] == "modpack")
                modpacks.append(pack);
            else
                mods.append(pack);
        }
    }
    if (mods.size() < 10 || modpacks.size() < 10 || curse.size() < 10)
        return 67;

    FixtureResourceModel resources(&ModrinthAPI::get(), "ModrinthPacks");
    resources.seed(mods);
    FixtureResourceModel curseResources(&FlameAPI::get(), "FlameMods");
    curseResources.seed(curse);
    Modrinth::ModpackListModel packs(nullptr);
    packs.searchRequestFinished(modpacks);
    Flame::ListModel flame(nullptr);
    if (!QMetaObject::invokeMethod(&flame, "searchRequestFinished", Qt::DirectConnection,
                                   Q_ARG(QList<ModPlatform::IndexedPack>, curse)))
        return 68;
    QJsonArray checks;
    int failures = 0;
    auto check = [&](bool passed, const QString& name, const QString& detail = {}) {
        checks.append(QJsonObject{ { "name", name }, { "passed", passed }, { "detail", detail } });
        std::cout << (passed ? "PASS " : "FAIL ") << name.toStdString() << " " << detail.toStdString() << std::endl;
        failures += !passed;
    };
    struct Browser {
        QString name;
        QString base;
        QAbstractListModel* model;
        QList<ModPlatform::IndexedPack> entries;
    };
    QList<Browser> browsers{ { "Modrinth resource mods", "ModrinthPacks", &resources, mods },
                             { "Modrinth modpacks", "ModrinthModpacks", &packs, modpacks },
                             { "CurseForge resource mods", "FlameMods", &curseResources, curse },
                             { "CurseForge modpacks model regression", "FlamePacks", &flame, curse } };
    for (const auto& browser : browsers) {
        for (int row = 0; row < browser.entries.size(); ++row) {
            const auto icon = browser.model->data(browser.model->index(row, 0), Qt::DecorationRole).value<QIcon>();
            check(!icon.pixmap(64, 64).isNull(), browser.name + " visible placeholder", browser.entries.at(row).name);
        }
    }
    // The actual models enqueue together, exercising the global download cap.
    // CurseForge public samples exercise both shared consumers, not its API search.
    QElapsedTimer deadline;
    deadline.start();
    bool allReady = false;
    while (deadline.elapsed() < 90000) {
        allReady = true;
        for (const auto& browser : browsers) {
            for (const auto& pack : browser.entries) {
                const auto path = app.metacache()->resolveEntry(browser.base, RemoteIconCache::relativePath({ QUrl(pack.logoUrl) }))->getFullPath();
                if (IconImage::readPng(path).isNull())
                    allReady = false;
            }
        }
        if (allReady)
            break;
        QTest::qWait(50);
    }
    check(allReady, "all 40 model records normalized across four models before deadline");
    for (const auto& browser : browsers) {
        int valid = 0;
        for (int row = 0; row < browser.entries.size(); ++row) {
            const auto& pack = browser.entries.at(row);
            const auto path = app.metacache()->resolveEntry(browser.base, RemoteIconCache::relativePath({ QUrl(pack.logoUrl) }))->getFullPath();
            auto png = IconImage::readPng(path);
            auto icon = browser.model->data(browser.model->index(row, 0), Qt::DecorationRole).value<QIcon>();
            // Compare in the premultiplied format used by QPixmap. Converting
            // back to straight-alpha RGBA can round low-alpha RGB channels.
            auto shown = icon.pixmap(96, 96).toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            auto expected = png.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            const bool same = !png.isNull() && shown == expected;
            valid += same;
            check(same, browser.name + " decoded icon reaches UI", pack.name + " | " + pack.logoUrl + " | " + path);
        }
        check(valid == browser.entries.size(), browser.name + " total", QString("%1/%2").arg(valid).arg(browser.entries.size()));
    }
    // Callback to the instance-import dialog must receive an existing normalized
    // PNG even when it subscribes while/after the list icon has already loaded.
    int logoCallbacks = 0;
    packs.getLogo(modpacks.first().logoName, modpacks.first().logoUrl, [&](const QString& path) {
        check(!IconImage::readPng(path).isNull(), "Modrinth suggested instance icon uses valid PNG");
        ++logoCallbacks;
    });
    flame.getLogo(curse.first().logoName, curse.first().logoUrl, [&](const QString& path) {
        check(!IconImage::readPng(path).isNull(), "CurseForge suggested instance icon uses valid PNG");
        ++logoCallbacks;
    });
    QElapsedTimer callbackDeadline;
    callbackDeadline.start();
    while (logoCallbacks < 2 && callbackDeadline.elapsed() < 5000)
        QTest::qWait(10);
    check(logoCallbacks == 2, "both suggested-icon callbacks completed");

    QJsonArray formats;
    for (const auto& format : QImageReader::supportedImageFormats())
        formats.append(QString::fromLatin1(format));
    QJsonObject report{ { "passed", failures == 0 }, { "checks", checks }, { "qt_formats", formats },
                        { "native_fallbacks", "libwebp 1.6.0; libavif 1.3.0/dav1d 1.5.1; QSvgRenderer" },
                        { "minecraft_launched", false }, { "user_accounts_accessed", false } };
    QFile reportFile(reportPath);
    if (!reportFile.open(QIODevice::WriteOnly))
        return 69;
    reportFile.write(QJsonDocument(report).toJson());
    reportFile.close();
    std::cout << "Icon checks: " << checks.size() << ", failures: " << failures << std::endl;
    return failures ? 1 : 0;
}
