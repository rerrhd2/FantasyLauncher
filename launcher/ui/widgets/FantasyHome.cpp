// SPDX-License-Identifier: GPL-3.0-only
#include "FantasyHome.h"

#include <QApplication>
#include <QButtonGroup>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QMap>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QSizeGrip>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>

namespace {
QFont textFont(int pixels, QFont::Weight weight = QFont::Normal)
{
    QFont font;
    font.setFamilies({ "Inter", "Segoe UI", "sans-serif" });
    font.setPixelSize(pixels);
    font.setWeight(weight);
    return font;
}

QPixmap iconPixmap(const QString& name, const QString& color, int size)
{
    // Four navigation glyphs come from the user's actual panel, not lookalikes.
    const QString maskPath = QStringLiteral(":/fantasy/icons/%1.png").arg(name);
    const QPixmap mask(maskPath);
    if (!mask.isNull()) {
        QPixmap result(size * 2, size * 2);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(result.rect(), mask);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(result.rect(), QColor(color));
        painter.end();
        result.setDevicePixelRatio(2);
        return result;
    }
    static const QMap<QString, QString> paths = {
        { "star", "<path d='M12 1v22M1 12h22M4.2 4.2l15.6 15.6M4.2 19.8 19.8 4.2'/><path d='M12 5V3m7 9h2M5 12H3m9 7v2'/>" },
        { "accounts", "<path d='M16 21v-2a4 4 0 0 0-4-4H6a4 4 0 0 0-4 4v2m20 0v-2a4 4 0 0 0-3-3.87M16 3.13a4 4 0 0 1 0 7.75'/><circle cx='9' cy='7' r='4'/>" },
        { "bell", "<path d='M18 8a6 6 0 0 0-12 0c0 7-3 7-3 9h18c0-2-3-2-3-9m-8 12a2 2 0 0 0 4 0'/>" },
        { "minus", "<path d='M4 12h16'/>" },
        { "close", "<path d='m5 5 14 14M5 19 19 5'/>" },
        { "arrow", "<path d='M7 17 17 7M7 7h10v10'/>" },
        { "java", "<path d='M6 9h12v7a4 4 0 0 1-4 4h-4a4 4 0 0 1-4-4Zm12 1h1a3 3 0 1 1 0 6h-1M8 5V2m4 3V2m4 3V2'/>" }
    };
    const QString svg = QString("<svg xmlns='http://www.w3.org/2000/svg' width='%3' height='%3' viewBox='0 0 24 24' fill='none' stroke='%1' stroke-width='1.75' stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
                            .arg(color, paths.value(name, paths.value("star"))).arg(size * 2);
    QPixmap original;
    original.loadFromData(svg.toUtf8(), "SVG");
    if (original.isNull()) return {};
    QPixmap result = original.scaled(size * 2, size * 2, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    result.setDevicePixelRatio(2);
    return result;
}

QIcon lineIcon(const QString& name, int size = 18)
{
    QIcon icon;
    icon.addPixmap(iconPixmap(name, "#8E8E98", size), QIcon::Normal, QIcon::Off);
    icon.addPixmap(iconPixmap(name, "#FFFFFF", size), QIcon::Normal, QIcon::On);
    icon.addPixmap(iconPixmap(name, "#FFFFFF", size), QIcon::Active, QIcon::Off);
    return icon;
}

QPushButton* quietButton(const QString& title, QWidget* parent)
{
    auto* button = new QPushButton(title, parent);
    button->setProperty("fantasyQuiet", true);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

class HeroCard final : public QWidget {
public:
    explicit HeroCard(QWidget* parent) : QWidget(parent), m_art(":/fantasy/hero.png")
    {
        setObjectName("fantasyHero");
        setAccessibleName(QStringLiteral("Fantasy Launcher 1.0"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMinimumHeight(220);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), 16, 16);
        p.setClipPath(clip);
        // Aspect-fill the real supplied banner: no stretched stars or characters.
        const qreal scale = std::max(qreal(width()) / m_art.width(), qreal(height()) / m_art.height());
        const QSizeF artSize(m_art.width() * scale, m_art.height() * scale);
        p.drawPixmap(QRectF(QPointF((width() - artSize.width()) / 2, height() - artSize.height()), artSize),
                     m_art, QRectF(m_art.rect()));
        auto title = textFont(46, QFont::ExtraBold);
        title.setLetterSpacing(QFont::PercentageSpacing, 98);
        p.setFont(title);
        p.setPen(Qt::white);
        p.drawText(QRectF(32, 28, width() - 64, 55), Qt::AlignLeft | Qt::AlignVCenter, "Fantasy");
        p.drawText(QRectF(32, 76, width() - 64, 55), Qt::AlignLeft | Qt::AlignVCenter, "Launcher");
        const QRectF badge(width() - 87, 20, 67, 32);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 36));
        p.drawRoundedRect(badge, 16, 16);
        p.setPen(Qt::white);
        p.setFont(textFont(16, QFont::DemiBold));
        p.drawText(badge, Qt::AlignCenter, "1.0");
    }

private:
    QPixmap m_art;
};

class PromoCard final : public QWidget {
public:
    explicit PromoCard(QWidget* parent) : QWidget(parent)
    {
        setObjectName("fantasyPromo");
        setFixedHeight(235);
        setAccessibleName(QStringLiteral("Релиз Fantasy Launcher на базе Prism 12"));
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient gradient(0, 0, width() * .6, height());
        gradient.setColorAt(0, QColor("#7E22CE"));
        gradient.setColorAt(.7, QColor("#3B0764"));
        gradient.setColorAt(1, QColor("#1E1B4B"));
        p.setPen(QPen(QColor(255, 255, 255, 21), 1));
        p.setBrush(gradient);
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 16, 16);
    }
};

class PromoArt final : public QWidget {
public:
    explicit PromoArt(QWidget* parent) : QWidget(parent), m_art(":/fantasy/promo.png")
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setObjectName("fantasyPromoArt");
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawPixmap(QRectF(0, 0, width(), width() * m_art.height() / m_art.width()), m_art, QRectF(m_art.rect()));
        QPainterPath clip;
        const qreal overhang = width() * 39.0 / 466.0;
        clip.addRoundedRect(QRectF(0, overhang, width(), height() - overhang), 16, 16);
        p.setClipPath(clip);
        QLinearGradient shadow(0, height() - 105, 0, height());
        shadow.setColorAt(0, QColor(8, 8, 10, 0));
        shadow.setColorAt(.6, QColor(8, 8, 10, 180));
        shadow.setColorAt(1, QColor(8, 8, 10, 240));
        p.fillRect(rect(), shadow);
        p.setFont(textFont(13, QFont::Medium));
        p.setPen(QColor("#E879F9"));
        p.drawText(QRectF(16, height() - 63, width() - 32, 20), Qt::AlignVCenter, QStringLiteral("Релиз"));
        p.setFont(textFont(15, QFont::DemiBold));
        p.setPen(Qt::white);
        p.drawText(QRectF(16, height() - 41, width() - 32, 25), Qt::AlignVCenter, QStringLiteral("Fantasy Launcher · Prism 12"));
    }
private:
    QPixmap m_art;
};

class NewsCard final : public QPushButton {
public:
    NewsCard(int index, const QString& date, const QString& title, QWidget* parent)
        : QPushButton(parent), m_date(date), m_title(title), m_art(QString(":/fantasy/news-%1.png").arg(index))
    {
        setObjectName(QString("fantasyNews%1").arg(index));
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(122);
        setAccessibleName(date + " — " + QString(title).replace('\n', ' '));
        setToolTip(QString(title).replace('\n', ' '));
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 14, 14);
        p.setClipPath(clip);
        p.fillRect(rect(), QColor("#121216"));
        p.drawPixmap(QRectF(width() * .25, 0, width() * .75, height()), m_art, QRectF(m_art.rect()));
        QLinearGradient dim(0, 0, width(), 0);
        dim.setColorAt(0, QColor(18, 18, 22, 255));
        dim.setColorAt(.45, QColor(18, 18, 22, 210));
        dim.setColorAt(1, QColor(18, 18, 22, 10));
        p.fillRect(rect(), dim);
        p.setPen(QColor("#71717A"));
        p.setFont(textFont(11));
        p.drawText(QRectF(16, 13, width() - 24, 18), Qt::AlignVCenter, m_date);
        p.setFont(textFont(15, QFont::Bold));
        p.setPen(Qt::white);
        p.drawText(QRectF(16, 62, width() - 44, 44), Qt::AlignLeft | Qt::AlignVCenter, m_title);
        const QRectF arrow(width() - 38, height() - 38, 26, 26);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 20));
        p.drawEllipse(arrow);
        p.setPen(QPen(QColor("#d4d4d8"), 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const auto c = arrow.center();
        p.drawLine(c + QPointF(-4, 4), c + QPointF(4, -4));
        p.drawLine(c + QPointF(-3, -4), c + QPointF(4, -4));
        p.drawLine(c + QPointF(4, -4), c + QPointF(4, 3));
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, hasFocus() || underMouse() ? 65 : 20), 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 14, 14);
    }
private:
    QString m_date;
    QString m_title;
    QPixmap m_art;
};

class LaunchButton final : public QPushButton {
public:
    explicit LaunchButton(QWidget* parent) : QPushButton(QStringLiteral("Запустить"), parent)
    {
        setObjectName("fantasyLaunch");
        setFixedHeight(52);
        setCursor(Qt::PointingHandCursor);
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 12, 12);
        p.setClipPath(clip);
        p.fillRect(rect(), QColor(underMouse() && isEnabled() ? "#E4E4E7" : "#FFFFFF"));
        const double progress = std::clamp(property("progress").toDouble(), 0.0, 1.0);
        p.fillRect(QRectF(0, 0, width() * progress, height()), QColor(168, 85, 247, 55));
        p.setPen(QColor("#08080A"));
        p.setFont(textFont(15, QFont::DemiBold));
        p.drawText(rect(), Qt::AlignCenter, text());
        if (hasFocus()) {
            p.setPen(QPen(QColor("#A855F7"), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(rect()).adjusted(3, 3, -3, -3), 9, 9);
        }
    }
};
} // namespace

FantasyHome::FantasyHome(QWidget* parent) : QWidget(parent)
{
    setObjectName("fantasyHome");
    setFont(textFont(13));
    setMinimumSize(960, 600);
    setStyleSheet(QStringLiteral(R"(
        QPushButton[fantasyNav="true"] { color:#8E8E98; background:transparent; border:1px solid transparent; border-radius:10px; padding:8px 14px; font-size:13px; }
        QPushButton[fantasyNav="true"]:hover { color:#FFFFFF; background:#121216; }
        QPushButton[fantasyNav="true"]:checked { color:#FFFFFF; background:#18181D; border:1px solid rgba(255,255,255,0.1); }
        QPushButton[fantasyIcon="true"] { background:transparent; border:0; border-radius:7px; padding:0; }
        QPushButton[fantasyIcon="true"]:hover { background:#18181D; }
        QPushButton[fantasyIcon="true"]:focus { border:1px solid #71717A; }
        QPushButton#fantasyClose:hover { background:#27272A; }
        QLabel[fantasyText="true"] { color:#FFFFFF; background:transparent; border:0; }
        QLabel[fantasyMuted="true"] { color:#A1A1AA; background:transparent; border:0; }
        QPushButton[fantasyQuiet="true"] { color:#FFFFFF; background:#18181D; border:1px solid rgba(255,255,255,0.08); border-radius:10px; padding:10px 16px; }
        QPushButton[fantasyQuiet="true"]:hover { background:#202026; border-color:rgba(255,255,255,0.2); }
        QPushButton[fantasyQuiet="true"]:disabled { color:#71717A; }
        QPushButton[fantasyQuiet="true"]:focus { border-color:#A855F7; }
        QFrame#fantasyProfileCard { background:#121216; border:1px solid rgba(255,255,255,0.08); border-radius:16px; }
    )"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    m_header = new QWidget(this);
    m_header->setObjectName("fantasyHeader");
    m_header->setFixedHeight(56);
    m_header->installEventFilter(this);
    auto* header = new QHBoxLayout(m_header);
    header->setContentsMargins(20, 0, 20, 0);
    header->setSpacing(0);
    auto* logo = new QLabel(m_header);
    logo->setPixmap(iconPixmap("star", "#FFFFFF", 20));
    logo->setFixedSize(20, 20);
    logo->installEventFilter(this);
    header->addWidget(logo);
    header->addSpacing(8);
    auto* wordmark = new QLabel("Fantasy", m_header);
    wordmark->setProperty("fantasyText", true);
    wordmark->setFont(textFont(16, QFont::Bold));
    wordmark->installEventFilter(this);
    header->addWidget(wordmark);
    header->addSpacing(28);
    auto* tabs = new QButtonGroup(this);
    tabs->setExclusive(true);
    const QStringList labels = { QStringLiteral("Главная"), QStringLiteral("Моды"), QStringLiteral("Аккаунты"), QStringLiteral("Профиль"), QStringLiteral("Настройки") };
    const QStringList icons = { "home", "mods", "accounts", "profile", "settings" };
    for (int i = 0; i < 5; ++i) {
        if (i) header->addSpacing(8);
        auto* button = new QPushButton(labels[i], m_header);
        button->setObjectName(QString("fantasyNav%1").arg(i));
        button->setProperty("fantasyNav", true);
        button->setIcon(lineIcon(icons[i], 16));
        button->setIconSize(QSize(16, 16));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedHeight(36);
        tabs->addButton(button, i);
        m_nav[i] = button;
        header->addWidget(button);
    }
    connect(tabs, &QButtonGroup::idClicked, this, &FantasyHome::selectTab);
    m_nav[0]->setChecked(true);
    header->addStretch();
    header->addSpacing(14);
    auto* utilities = new QWidget(m_header);
    auto* utilityLayout = new QHBoxLayout(utilities);
    utilityLayout->setContentsMargins(0, 0, 0, 0);
    utilityLayout->setSpacing(14);
    const QStringList utilityIcons = { "bell", "minus", "close" };
    const QStringList utilityNames = { "fantasyNotifications", "fantasyMinimize", "fantasyClose" };
    const QStringList utilityTips = { QStringLiteral("Уведомления"), QStringLiteral("Свернуть"), QStringLiteral("Закрыть") };
    for (int i = 0; i < 3; ++i) {
        auto* button = new QPushButton(utilities);
        button->setObjectName(utilityNames[i]);
        button->setProperty("fantasyIcon", true);
        button->setIcon(lineIcon(utilityIcons[i]));
        button->setIconSize(QSize(18, 18));
        button->setFixedSize(22, 30);
        button->setToolTip(utilityTips[i]);
        button->setAccessibleName(utilityTips[i]);
        button->setCursor(Qt::PointingHandCursor);
        utilityLayout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, i] {
            if (i == 1) window()->showMinimized();
            else if (i == 2) window()->close();
            else showMessage(QStringLiteral("Уведомления"), {
                QStringLiteral("Состояние загрузок, ошибки Java и ход запуска отображаются в настоящих диалогах Prism."),
                QStringLiteral("Выбор и создание сборки: вкладка «Моды». Установка Java: «Настройки → Java → Installations».")
            });
        });
    }
    header->addWidget(utilities);
    root->addWidget(m_header);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName("fantasyPages");
    root->addWidget(m_stack, 1);
    auto* home = new QWidget(m_stack);
    home->setObjectName("fantasyHomePage");
    auto* grid = new QHBoxLayout(home);
    grid->setContentsMargins(20, 8, 20, 20);
    grid->setSpacing(16);
    auto* left = new QVBoxLayout;
    left->setSpacing(12);
    left->setContentsMargins(0, 0, 0, 0);
    left->addWidget(new HeroCard(home), 1);
    auto* news = new QHBoxLayout;
    news->setSpacing(12);
    const QStringList dates = { QStringLiteral("Fantasy · Релиз"), QStringLiteral("Сборки и моды"), QStringLiteral("Настройки Java") };
    const QStringList titles = { QStringLiteral("Новый\nлаунчер"), QStringLiteral("Ваши\nсборки"), QStringLiteral("Java\n8 / 17 / 21") };
    for (int i = 0; i < 3; ++i) {
        auto* card = new NewsCard(i, dates[i], titles[i], home);
        news->addWidget(card, 1);
        connect(card, &QPushButton::clicked, this, [this, i] { showArticle(i); });
    }
    left->addLayout(news);
    grid->addLayout(left, 1);
    auto* rightWidget = new QWidget(home);
    rightWidget->setObjectName("fantasyRightColumn");
    rightWidget->setFixedWidth(310);
    auto* right = new QVBoxLayout(rightWidget);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(14);
    m_promo = new PromoCard(rightWidget);
    m_promo->installEventFilter(this);
    right->addWidget(m_promo);
    auto* description = new QWidget(rightWidget);
    auto* copy = new QVBoxLayout(description);
    copy->setContentsMargins(0, 2, 0, 2);
    copy->setSpacing(10);
    auto* descriptionTitle = new QLabel(QStringLiteral("Встречайте Fantasy Launcher"), description);
    descriptionTitle->setObjectName("fantasyReleaseTitle");
    descriptionTitle->setProperty("fantasyText", true);
    descriptionTitle->setFont(textFont(14, QFont::Bold));
    copy->addWidget(descriptionTitle);
    const QStringList paragraphs = {
        QStringLiteral("Новый интерфейс на базе Prism 12. Ваши сборки, моды и настройки — в одном окне."),
        QStringLiteral("Создайте или импортируйте сборку во вкладке «Моды», выберите аккаунт и нажмите «Запустить»."),
        QStringLiteral("Загрузку Java и параметры игры можно настроить в разделе «Настройки → Java».")
    };
    for (const auto& paragraph : paragraphs) {
        auto* label = new QLabel(paragraph, description);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        label->setStyleSheet("color:#9CA3AF; background:transparent; font-size:12.5px;");
        label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        copy->addWidget(label);
    }
    copy->addStretch();
    right->addWidget(description, 1);
    m_launch = new LaunchButton(rightWidget);
    right->addWidget(m_launch);
    connect(m_launch, &QPushButton::clicked, this, &FantasyHome::launchRequested);
    grid->addWidget(rightWidget);
    m_stack->addWidget(home);

    auto* library = new QWidget(m_stack);
    library->setObjectName("fantasyLibraryPage");
    m_libraryLayout = new QVBoxLayout(library);
    m_libraryLayout->setContentsMargins(20, 8, 20, 20);
    m_libraryLayout->setSpacing(12);
    auto* libraryHeader = new QHBoxLayout;
    auto* libraryTitle = new QLabel(QStringLiteral("Моды и сборки Minecraft"), library);
    libraryTitle->setFont(textFont(20, QFont::Bold));
    libraryTitle->setProperty("fantasyText", true);
    libraryHeader->addWidget(libraryTitle);
    libraryHeader->addStretch();
    auto* modButton = quietButton(QStringLiteral("Моды выбранной сборки"), library);
    modButton->setObjectName("fantasyOpenMods");
    modButton->setIcon(lineIcon("mods"));
    connect(modButton, &QPushButton::clicked, this, &FantasyHome::modsRequested);
    libraryHeader->addWidget(modButton);
    m_libraryLayout->addLayout(libraryHeader);
    m_stack->addWidget(library);

    auto* profile = new QWidget(m_stack);
    auto* profileLayout = new QVBoxLayout(profile);
    profileLayout->setContentsMargins(20, 8, 20, 20);
    auto* profileCard = new QFrame(profile);
    profileCard->setObjectName("fantasyProfileCard");
    auto* profileCopy = new QVBoxLayout(profileCard);
    profileCopy->setContentsMargins(28, 28, 28, 28);
    profileCopy->setSpacing(16);
    m_profileFace = new QLabel(profileCard);
    m_profileFace->setFixedSize(64, 64);
    profileCopy->addWidget(m_profileFace);
    m_profileName = new QLabel(QStringLiteral("Аккаунт не выбран"), profileCard);
    m_profileName->setObjectName("fantasyProfileName");
    m_profileName->setFont(textFont(24, QFont::Bold));
    m_profileName->setProperty("fantasyText", true);
    profileCopy->addWidget(m_profileName);
    auto* profileText = new QLabel(QStringLiteral("Профиль синхронизирован с активным аккаунтом Prism. Управляйте аккаунтами, меняйте скин и выбирайте сборку для настоящего запуска Minecraft."), profileCard);
    profileText->setProperty("fantasyMuted", true);
    profileText->setWordWrap(true);
    profileCopy->addWidget(profileText);
    auto* profileButtons = new QHBoxLayout;
    auto* manage = quietButton(QStringLiteral("Управление аккаунтами"), profileCard);
    connect(manage, &QPushButton::clicked, this, &FantasyHome::accountsRequested);
    profileButtons->addWidget(manage);
    m_skinButton = quietButton(QStringLiteral("Настроить скин"), profileCard);
    m_skinButton->setEnabled(false);
    connect(m_skinButton, &QPushButton::clicked, this, &FantasyHome::skinsRequested);
    profileButtons->addWidget(m_skinButton);
    auto* java = quietButton(QStringLiteral("Настройки Java"), profileCard);
    connect(java, &QPushButton::clicked, this, &FantasyHome::javaRequested);
    profileButtons->addWidget(java);
    profileButtons->addStretch();
    profileCopy->addLayout(profileButtons);
    profileLayout->addWidget(profileCard);
    profileLayout->addStretch();
    m_stack->addWidget(profile);
    m_promoArt = new PromoArt(this);
    m_sizeGrip = new QSizeGrip(this);
    m_sizeGrip->setObjectName("fantasyResize");
    m_sizeGrip->setFixedSize(12, 12);
    m_sizeGrip->setStyleSheet("background:transparent; image:none;");
    setProfile(QString(), QPixmap(), false);
    QTimer::singleShot(0, this, &FantasyHome::positionPromoArt);
}

void FantasyHome::setLibraryWidget(QWidget* widget)
{
    m_libraryLayout->addWidget(widget, 1);
}

void FantasyHome::showHome()
{
    m_stack->setCurrentIndex(0);
    m_nav[0]->setChecked(true);
    positionPromoArt();
}

void FantasyHome::showLibrary()
{
    m_stack->setCurrentIndex(1);
    m_nav[1]->setChecked(true);
    positionPromoArt();
}

void FantasyHome::selectTab(int index)
{
    if (index == 0) showHome();
    else if (index == 1) showLibrary();
    else if (index == 3) {
        m_stack->setCurrentIndex(2);
        positionPromoArt();
    } else {
        if (index == 2) emit accountsRequested();
        if (index == 4) emit settingsRequested();
        const int page = m_stack->currentIndex();
        m_nav[page == 2 ? 3 : page]->setChecked(true);
    }
}

void FantasyHome::setLaunchState(const QString& instanceName, bool launchable, bool running, bool preparing)
{
    m_launch->setProperty("progress", 0.0);
    m_launch->setEnabled(!preparing && (instanceName.isEmpty() || launchable || running));
    m_launch->setText(preparing ? QStringLiteral("Запуск игры...") : running ? QStringLiteral("Игра запущена") : QStringLiteral("Запустить"));
    m_launch->setToolTip(instanceName.isEmpty() ? QStringLiteral("Выбрать или создать сборку Minecraft") : instanceName);
    m_launch->update();
}

void FantasyHome::setLaunchProgress(qint64 current, qint64 total)
{
    if (total > 0) {
        const double fraction = std::clamp(static_cast<double>(current) / static_cast<double>(total), 0.0, 1.0);
        m_launch->setProperty("progress", fraction);
        m_launch->setText(fraction >= 1 ? QStringLiteral("Запуск игры...") : QStringLiteral("Загрузка файлов... %1%").arg(qRound(fraction * 100)));
        m_launch->update();
    }
}

void FantasyHome::setProfile(const QString& name, const QPixmap& face, bool canChangeSkin)
{
    m_profileName->setText(name.isEmpty() ? QStringLiteral("Аккаунт не выбран") : name);
    m_profileName->setTextFormat(Qt::PlainText);
    m_profileFace->setPixmap(face.isNull() ? iconPixmap("profile", "#8E8E98", 56) : face.scaled(64, 64, Qt::KeepAspectRatio, Qt::FastTransformation));
    m_skinButton->setEnabled(canChangeSkin);
}

void FantasyHome::positionPromoArt()
{
    if (!m_promoArt || !m_promo) return;
    m_promoArt->setVisible(m_stack->currentIndex() == 0);
    const int overhang = qRound(m_promo->width() * 39.0 / 466.0);
    m_promoArt->setGeometry(QRect(m_promo->mapTo(this, QPoint(0, -overhang)), QSize(m_promo->width(), m_promo->height() + overhang)));
    m_promoArt->raise();
    m_header->raise();
    m_sizeGrip->raise();
}

bool FantasyHome::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_promo && (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        QTimer::singleShot(0, this, &FantasyHome::positionPromoArt);
    }
    if (watched != m_promo && event->type() == QEvent::MouseButtonPress) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && window()->windowHandle()) {
            return window()->windowHandle()->startSystemMove();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FantasyHome::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#08080A"));
    p.drawRoundedRect(QRectF(rect()), 16, 16);
}

void FantasyHome::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    m_sizeGrip->move(width() - 14, height() - 14);
    QTimer::singleShot(0, this, &FantasyHome::positionPromoArt);
}

void FantasyHome::showArticle(int index)
{
    if (index == 0) showMessage(QStringLiteral("Новый лаунчер"), {
        QStringLiteral("Fantasy Launcher · Релиз"),
        QStringLiteral("Fantasy — новый домашний экран на базе Prism Launcher. Создание и импорт сборок, установка модов, аккаунты и настройки Java используют настоящее ядро Prism."),
        QStringLiteral("Откройте «Моды», создайте или выберите сборку, затем вернитесь на главную и нажмите «Запустить».")
    });
    else if (index == 1) showMessage(QStringLiteral("Ваши сборки и моды"), {
        QStringLiteral("Настоящий менеджер сборок Prism"),
        QStringLiteral("Во вкладке «Моды» доступны создание, импорт, группы и контекстное меню сборок. Для редактирования модов выберите сборку и нажмите «Моды выбранной сборки»."),
        QStringLiteral("Выделяйте несколько сборок рамкой на свободном месте. Перетаскивание самой сборки между группами сохранено. Игровые моды устанавливаются отдельно в выбранную сборку.")
    });
    else showMessage(QStringLiteral("Java 8 / 17 / 21"), {
        QStringLiteral("Настройки → Java"),
        QStringLiteral("Встроенный менеджер Prism позволяет загрузить Java и выбрать подходящую версию для сборки. После установки проверьте выбранный bin/javaw.exe кнопкой проверки Java."),
        QStringLiteral("Версия Java зависит от версии Minecraft и загрузчика модов. Проверка Java не запускает Minecraft; саму игру запускает кнопка «Запустить».")
    });
}

void FantasyHome::showMessage(const QString& title, const QStringList& paragraphs)
{
    QDialog dialog(this, Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setObjectName("fantasyArticleDialog");
    dialog.setWindowTitle(title);
    dialog.setAttribute(Qt::WA_TranslucentBackground);
    dialog.setMinimumWidth(440);
    dialog.setMaximumWidth(500);
    dialog.setStyleSheet(QStringLiteral(R"(
        QFrame#fantasyModalCard { background:#121216; border:1px solid rgba(255,255,255,0.12); border-radius:16px; }
        QLabel { color:#A1A1AA; background:transparent; border:0; font-size:13px; }
        QLabel#fantasyModalTitle { color:white; font-size:22px; font-weight:700; }
        QPushButton { color:#08080A; background:#FFFFFF; border:0; border-radius:10px; padding:11px 20px; font-size:13px; font-weight:600; }
        QPushButton:hover { background:#E4E4E7; }
        QPushButton:focus { border:2px solid #A855F7; }
    )"));
    auto* outer = new QVBoxLayout(&dialog);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* card = new QFrame(&dialog);
    card->setObjectName("fantasyModalCard");
    auto* content = new QVBoxLayout(card);
    content->setContentsMargins(28, 26, 28, 24);
    content->setSpacing(16);
    auto* heading = new QLabel(title, card);
    heading->setTextFormat(Qt::PlainText);
    heading->setWordWrap(true);
    heading->setObjectName("fantasyModalTitle");
    content->addWidget(heading);
    for (const auto& paragraph : paragraphs) {
        auto* label = new QLabel(paragraph, card);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        content->addWidget(label);
    }
    auto* closeButton = new QPushButton(QStringLiteral("Понятно"), card);
    closeButton->setObjectName("fantasyModalClose");
    closeButton->setCursor(Qt::PointingHandCursor);
    closeButton->setDefault(true);
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    content->addWidget(closeButton, 0, Qt::AlignRight);
    outer->addWidget(card);
    dialog.exec();
}
