// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QPixmap>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
class QSizeGrip;

// Presentation only: all account, instance, Java and launch operations stay in MainWindow.
class FantasyHome : public QWidget {
    Q_OBJECT

public:
    explicit FantasyHome(QWidget* parent = nullptr);
    void setLibraryWidget(QWidget* widget);
    void showHome();
    void showLibrary();
    void setLaunchState(const QString& instanceName, bool launchable, bool running, bool preparing);
    void setLaunchProgress(qint64 current, qint64 total);
    void setProfile(const QString& name, const QPixmap& face, bool canChangeSkin);

signals:
    void launchRequested();
    void modsRequested();
    void accountsRequested();
    void settingsRequested();
    void skinsRequested();
    void javaRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void selectTab(int index);
    void positionPromoArt();
    void showArticle(int index);
    void showMessage(const QString& title, const QStringList& paragraphs);

    QWidget* m_header = nullptr;
    QStackedWidget* m_stack = nullptr;
    QWidget* m_promo = nullptr;
    QWidget* m_promoArt = nullptr;
    QVBoxLayout* m_libraryLayout = nullptr;
    QPushButton* m_nav[5] = {};
    QPushButton* m_launch = nullptr;
    QLabel* m_profileName = nullptr;
    QLabel* m_profileFace = nullptr;
    QPushButton* m_skinButton = nullptr;
    QSizeGrip* m_sizeGrip = nullptr;
};
