// SPDX-License-Identifier: GPL-3.0-only
// Real Application/MainWindow integration, using a required disposable --dir.
#include "Application.h"
#include "ui/dialogs/ElyByLoginDialog.h"
#include "ui/pages/global/AccountListPage.h"
#include "ui/MainWindow.h"
#include "ui/instanceview/InstanceView.h"
#include "ui/widgets/FantasyHome.h"

#include <QAction>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QTest>
#include <QTimer>
#include <QWizard>

#include <iostream>

class DisposableSetupFilter final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        // The release checkout itself lives in %TEMP%. Dismiss only Prism's
        // expected temp-instance warning in this opt-in disposable test; never
        // suppress arbitrary application/authentication errors.
        if (event->type() == QEvent::Show) {
            if (auto* message = qobject_cast<QMessageBox*>(object);
                message && message->text().startsWith("Your instance folder is in a temporary folder:")) {
                QTimer::singleShot(0, message, &QDialog::accept);
            }
        }
        if (event->type() == QEvent::Show && QByteArray(object->metaObject()->className()) == "SetupWizard") {
            if (auto* dialog = qobject_cast<QDialog*>(object)) QTimer::singleShot(0, dialog, &QDialog::reject);
        }
        return false;
    }
};

static void installSetupFilter()
{
    QCoreApplication::instance()->installEventFilter(new DisposableSetupFilter(QCoreApplication::instance()));
}
Q_COREAPP_STARTUP_FUNCTION(installSetupFilter)

int main(int argc, char** argv)
{
    const QString reportPath = qEnvironmentVariable("FANTASY_APP_SMOKE_REPORT");
    const QString dataPath = qEnvironmentVariable("FANTASY_APP_SMOKE_DATA");
    // The caller must explicitly create a disposable data directory and marker.
    if (reportPath.isEmpty() || dataPath.isEmpty() || !QFile::exists(QDir(dataPath).filePath("fantasy-test-disposable.txt")))
        return 64;
    bool suppliedDir = false;
    for (int i = 1; i + 1 < argc; ++i)
        if (QByteArray(argv[i]) == "--dir" && QDir(QString::fromLocal8Bit(argv[i + 1])).absolutePath() == QDir(dataPath).absolutePath())
            suppliedDir = true;
    if (!suppliedDir) return 64;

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
    QJsonArray checks;
    int failures = 0;
    auto check = [&](bool passed, const QString& name) {
        checks.append(QJsonObject{{"name", name}, {"passed", passed}});
        std::cout << (passed ? "PASS " : "FAIL ") << name.toStdString() << std::endl;
        if (!passed) ++failures;
    };
    check(app.status() == Application::Initialized, "real Application initialized");
    check(QDir(app.dataRoot()).absolutePath() == QDir(dataPath).absolutePath(), "uses only disposable data");
    if (!failures) {
        app.setQuitOnLastWindowClosed(false);
        auto* main = app.showMainWindow();
        QTest::qWait(150);
        auto* home = main->findChild<FantasyHome*>("fantasyHome");
        auto* scroll = main->findChild<QScrollArea*>("fantasyViewport");
        check(home && scroll, "real FantasyHome inside MainWindow scroll area");
        if (home && scroll) {
            check(!home->autoFillBackground() && !scroll->autoFillBackground() && !scroll->viewport()->autoFillBackground(),
                  "scroll area cannot paint system-grey corners");
            // The offscreen plugin intentionally reports an 800x600 screen. The
            // launcher clamps its top-level window to that screen, so checking
            // grab()'s outermost pixels can hit its scrollbars. Check the actual
            // Fantasy surface's own rounded corners and the parent side paint.
            const QImage homeImage = home->grab().toImage();
            // Configuration checks do not replace the rendered-alpha check.
            // Keep the latter visible even when normal desktop compositing
            // looks correct; its earlier failure has not been resolved.
            check(homeImage.pixelColor(0, 0).alpha() == 0 && homeImage.pixelColor(homeImage.width() - 1, 0).alpha() == 0 &&
                      homeImage.pixelColor(0, homeImage.height() - 1).alpha() == 0 &&
                      homeImage.pixelColor(homeImage.width() - 1, homeImage.height() - 1).alpha() == 0,
                  "real Fantasy surface corners transparent, not system grey");
            check(main->testAttribute(Qt::WA_TranslucentBackground) && !main->autoFillBackground() &&
                      !home->autoFillBackground() && !scroll->autoFillBackground() && !scroll->viewport()->autoFillBackground(),
                  "real window and Fantasy surface configured for transparent rounded corners");
            auto* hero = home->findChild<QWidget*>("fantasyHero");
            check(hero && hero->accessibleName() == QStringLiteral("Fantasy Launcher 1.1"), "Fantasy 1.1 release badge and accessible name");
            check(homeImage.pixelColor(0, homeImage.height() / 2) == QColor("#08080A"), "real Fantasy side background");
            check(main->grab().save(QDir(dataPath).filePath("qt-real-home.png")), "save real Qt home screenshot");
            check(home->grab().save(QDir(dataPath).filePath("qt-real-home-surface.png")), "save rounded Fantasy surface");
            check(main->windowTitle() == "Fantasy Launcher" && !main->windowIcon().isNull(), "name changed, application icon preserved");
            check(!home->findChild<QWidget*>("fantasyBalance") && !home->findChild<QWidget*>("fantasyBalancePlus"), "no balance controls");

            auto* view = main->findChild<InstanceView*>();
            home->showLibrary();
            QTest::qWait(30);
            check(view && view->isVisible() && view->model() && view->selectionMode() == QAbstractItemView::ExtendedSelection,
                  "original Prism instance view with extended selection");
            if (view && view->model()) {
                auto* const prismModel = view->model();
                {
                    QStandardItemModel testModel;
                    for (int i = 0; i < 3; ++i) {
                        auto* item = new QStandardItem(QStringLiteral("Selection test %1").arg(i + 1));
                        item->setData(QStringLiteral("Disposable selection group"), InstanceViewRoles::GroupRole);
                        item->setEditable(false);
                        testModel.appendRow(item);
                    }
                    view->setModel(&testModel);
                    view->show();
                    QCoreApplication::processEvents();
                    const QRect first = view->visualRect(testModel.index(0, 0));
                    const QRect last = view->visualRect(testModel.index(1, 0));
                    const bool visibleItems = first.isValid() && last.isValid() && first.top() == last.top() &&
                                              first.right() < view->viewport()->width() && last.right() < view->viewport()->width();
                    check(visibleItems, "selection fixture items laid out in the same visible row");
                    if (visibleItems) {
                        auto* band = view->viewport()->findChild<QWidget*>("instanceSelectionRubberBand");
                        const QPoint start(first.left() - 2, first.top() - 2);
                        const QPoint finish(last.right() + 2, last.bottom() + 2);
                        QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, start);
                        QTest::mouseMove(view->viewport(), finish, 30);
                        QCoreApplication::processEvents();
                        const bool bandVisible = band && band->isVisible() && band->geometry().contains(start) &&
                                                 band->geometry().contains(finish);
                        const int dragSelected = view->selectionModel()->selectedIndexes().size();
                        check(bandVisible, "left-button drag paints a visible rectangular selection");
                        check(dragSelected == 2, "rubber-band selects every intersected instance");
                        QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, finish);
                        QCoreApplication::processEvents();
                        check(band && !band->isVisible() && view->selectionModel()->selectedIndexes().size() == 2,
                              "rubber-band hides on release and retains selection");

                        view->selectionModel()->clearSelection();
                        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier, view->visualRect(testModel.index(0, 0)).center());
                        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier, view->visualRect(testModel.index(1, 0)).center());
                        check(view->selectionModel()->selectedIndexes().size() == 2, "Ctrl-click extends selection");
                        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ShiftModifier,
                                          view->visualRect(testModel.index(2, 0)).center());
                        check(view->selectionModel()->selectedIndexes().size() == 2 &&
                                  view->selectionModel()->isSelected(testModel.index(1, 0)) &&
                                  view->selectionModel()->isSelected(testModel.index(2, 0)),
                              "Shift-click selects a visible range");
                    }
                    view->setModel(prismModel);
                }
                QCoreApplication::processEvents();
                check(view->model() == prismModel, "restore original Prism instance manager model");
            }
            check(main->grab().save(QDir(dataPath).filePath("qt-real-library.png")), "save embedded Prism manager screenshot");

            auto modalCheck = [&](const char* buttonName, const QString& expectedClass, const QString& name) {
                bool seen = false;
                QString actualClass;
                QTimer::singleShot(100, main, [&] {
                    auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if (modal) {
                        actualClass = QString::fromLatin1(modal->metaObject()->className());
                        seen = modal->isVisible() && (expectedClass.isEmpty() || actualClass == expectedClass);
                        modal->grab().save(QDir(dataPath).filePath(name + ".png"));
                        modal->reject();
                    }
                });
                if (auto* button = home->findChild<QPushButton*>(QString::fromLatin1(buttonName))) QTest::mouseClick(button, Qt::LeftButton);
                QTest::qWait(120);
                check(seen && !QApplication::activeModalWidget(), name + " opens and closes (" + actualClass + ")");
            };
            home->showHome();
            modalCheck("fantasyNews0", "QDialog", "news-release");
            modalCheck("fantasyNews1", "QDialog", "news-instances");
            modalCheck("fantasyNews2", "QDialog", "news-java");
            modalCheck("fantasyNav4", "", "real-Prism-settings");
            modalCheck("fantasyNav2", "", "real-Prism-accounts");
            {
                AccountListPage accountsPage;
                auto* elyAction = accountsPage.findChild<QAction*>("actionAddElyBy");
                auto* microsoftAction = accountsPage.findChild<QAction*>("actionAddMicrosoft");
                check(elyAction && elyAction->isEnabled() && microsoftAction && !microsoftAction->isEnabled(),
                      "Ely.by add-account action enabled; original Microsoft setting unchanged");
                bool seen = false;
                QTimer::singleShot(100, &accountsPage, [&] {
                    if (auto* dialog = qobject_cast<ElyByLoginDialog*>(QApplication::activeModalWidget())) {
                        seen = dialog->isVisible();
                        dialog->grab().save(QDir(dataPath).filePath("elyby-login.png"));
                        QMetaObject::invokeMethod(dialog, "reject");
                    }
                });
                if (elyAction)
                    elyAction->trigger();
                check(seen && !QApplication::activeModalWidget(), "real account page opens/cancels Ely.by login without credentials");
            }
            check(main->isVisible(), "main window remains usable after dialogs");
        }
        main->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    QJsonObject report{{"scope", "Real Application/MainWindow and dialogs; disposable data only, no live login or Minecraft launch."},
                       {"data", app.dataRoot()}, {"checks", checks}, {"failures", failures}, {"passed", failures == 0}};
    QFile output(reportPath);
    if (!output.open(QIODevice::WriteOnly)) return 65;
    output.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
    return failures ? 1 : 0;
}
