// SPDX-License-Identifier: GPL-3.0-only
#include "ui/widgets/FantasyHome.h"

#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QDialog>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTest>
#include <QTimer>

#include <cstdio>

static QFile resultFile;
static void logResult(QtMsgType, const QMessageLogContext&, const QString& text)
{
    const auto line = text.toUtf8() + '\n';
    if (resultFile.isOpen()) {
        resultFile.write(line);
        resultFile.flush();
    }
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    Q_INIT_RESOURCE(fantasy);
    FantasyHome home;
    home.setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    home.setAttribute(Qt::WA_TranslucentBackground);
    home.resize(1040, 640);
    home.setLibraryWidget(new QLabel(QStringLiteral("Настоящий менеджер сборок подключается в MainWindow.")));
    home.show();

    if (!app.arguments().contains("--smoke")) return app.exec();

    resultFile.setFileName(QDir::current().filePath("fantasy-ui-test.log"));
    resultFile.open(QIODevice::WriteOnly | QIODevice::Truncate);
    qInstallMessageHandler(logResult);

    QTimer::singleShot(200, &app, [&] {
        int failed = 0;
        auto check = [&failed](bool ok, const char* name) {
            qInfo().noquote() << (ok ? "PASS" : "FAIL") << name;
            if (!ok) ++failed;
        };
        auto button = [&home](const char* id) { return home.findChild<QPushButton*>(QString::fromLatin1(id)); };
        auto* stack = home.findChild<QStackedWidget*>("fantasyPages");
        auto* launch = button("fantasyLaunch");
        check(home.size() == QSize(1040, 640), "1040x640 window");
        check(home.findChild<QWidget*>("fantasyHero")->accessibleName() == QStringLiteral("Fantasy Launcher 1.1"), "Fantasy 1.1 hero badge");
        check(home.findChild<QWidget*>("fantasyHeader")->height() == 56, "56px header");
        check(home.findChild<QWidget*>("fantasyRightColumn")->width() == 310, "310px right column");
        check(home.findChild<QWidget*>("fantasyPromo")->height() == 235, "235px promo");
        check(launch->height() == 52, "52px launch button");
        check(home.findChild<QPushButton*>("fantasyNews0")->height() == 122, "122px news");
        check(QPixmap(":/fantasy/hero.png").size() == QSize(963, 433), "supplied hero bitmap loaded");
        check(QPixmap(":/fantasy/promo.png").size() == QSize(466, 357), "supplied promo bitmap loaded without baked marketing copy");
        for (const auto* id : {"home", "mods", "profile", "settings"})
            check(!QPixmap(QString(":/fantasy/icons/%1.png").arg(id)).isNull(), id);
        for (int i = 0; i < 5; ++i)
            check(!button(qPrintable(QString("fantasyNav%1").arg(i)))->icon().isNull(), "navigation icon present");
        check(!home.findChild<QWidget*>("fantasyBalance") && !button("fantasyBalancePlus"), "balance, zero capsule and plus removed");
        check(home.findChild<QLabel*>("fantasyReleaseTitle")->text() == QStringLiteral("Встречайте Fantasy Launcher"), "release promo copy");
        bool staleCopy = false;
        for (auto* label : home.findChildren<QLabel*>())
            staleCopy |= label->text().contains(QStringLiteral("Аниме-пак")) || label->text().contains(QStringLiteral("ограниченное время"));
        check(!staleCopy, "no obsolete cosmetic pack promises");
        const QImage homeImage = home.grab().toImage();
        check(homeImage.pixelColor(0, 0).alpha() == 0 && homeImage.pixelColor(homeImage.width() - 1, 0).alpha() == 0 &&
              homeImage.pixelColor(0, homeImage.height() - 1).alpha() == 0, "rounded corners are transparent, not grey");
        check(homeImage.pixelColor(0, homeImage.height() / 2) == QColor("#08080A"), "side background is #08080A");
        const QString screenshot = QDir::current().filePath("fantasy-home.png");
        check(home.grab().save(screenshot), "home screenshot saved");
        qInfo().noquote() << "SCREENSHOT" << screenshot;
        QSignalSpy launchSpy(&home, &FantasyHome::launchRequested);
        QTest::mouseClick(launch, Qt::LeftButton);
        check(launchSpy.count() == 1, "launch signal");
        home.setLaunchState("Minecraft Test", true, false, true);
        home.setLaunchProgress(42, 100);
        check(!launch->isEnabled() && launch->text().contains("42%"), "real progress display / duplicate launch prevention");
        home.setLaunchState("Minecraft Test", true, false, false);
        check(launch->isEnabled() && launch->text() == QStringLiteral("Запустить"), "launch reset after failure or finish");
        QTest::mouseClick(button("fantasyNav1"), Qt::LeftButton);
        check(stack->currentIndex() == 1, "Mods / library tab");
        QSignalSpy modsSpy(&home, &FantasyHome::modsRequested);
        QTest::mouseClick(button("fantasyOpenMods"), Qt::LeftButton);
        check(modsSpy.count() == 1, "real mod editor signal");
        QSignalSpy accountsSpy(&home, &FantasyHome::accountsRequested);
        QTest::mouseClick(button("fantasyNav2"), Qt::LeftButton);
        check(accountsSpy.count() == 1, "real accounts signal");
        QTest::mouseClick(button("fantasyNav3"), Qt::LeftButton);
        check(stack->currentIndex() == 2, "Profile tab");
        home.setProfile("FantasyTest", QPixmap(), false);
        check(home.findChild<QLabel*>("fantasyProfileName")->text() == "FantasyTest", "profile update");
        QSignalSpy settingsSpy(&home, &FantasyHome::settingsRequested);
        QTest::mouseClick(button("fantasyNav4"), Qt::LeftButton);
        check(settingsSpy.count() == 1, "real settings signal");
        QTest::mouseClick(button("fantasyNav0"), Qt::LeftButton);
        check(stack->currentIndex() == 0, "Home tab");
        bool modalSeen = false;
        QTimer::singleShot(60, &home, [&home, &modalSeen] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            modalSeen = dialog && dialog->objectName() == "fantasyArticleDialog" && dialog->isVisible();
            if (auto* close = home.findChild<QPushButton*>("fantasyModalClose")) close->click();
        });
        QTest::mouseClick(button("fantasyNews0"), Qt::LeftButton);
        check(modalSeen && home.findChild<QPushButton*>("fantasyModalClose") == nullptr, "news modal actually opens and closes");
        home.resize(960, 600);
        QApplication::processEvents();
        check(home.findChild<QWidget*>("fantasyRightColumn")->width() == 310, "right column fixed after resize");
        check(home.grab().save("fantasy-home-small.png"), "resized screenshot saved");
        qInfo() << "FAILURES" << failed;
        app.exit(failed ? 1 : 0);
    });
    return app.exec();
}
