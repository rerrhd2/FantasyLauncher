// SPDX-License-Identifier: GPL-3.0-only
#include "ElyByLoginDialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QVBoxLayout>

ElyByLoginDialog::ElyByLoginDialog(QWidget* parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("elyByLoginDialog"));
    setWindowTitle(tr("Вход Ely.by"));
    setMinimumWidth(460);
    auto* layout = new QVBoxLayout(this);
    auto* description = new QLabel(tr("Войдите в свой аккаунт Ely.by, чтобы использовать его скины в Minecraft. "
                                      "Пароль и код 2FA отправляются только на https://authserver.ely.by и не сохраняются. "
                                      "Сохраняется токен сессии в accounts.json — не передавайте этот файл другим."), this);
    description->setWordWrap(true);
    description->setTextFormat(Qt::PlainText);
    layout->addWidget(description);
    auto* form = new QFormLayout;
    m_username = new QLineEdit(this);
    m_username->setObjectName(QStringLiteral("elyByUsername"));
    m_username->setMaxLength(254);
    m_password = new QLineEdit(this);
    m_password->setObjectName(QStringLiteral("elyByPassword"));
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setMaxLength(1024);
    m_otp = new QLineEdit(this);
    m_otp->setObjectName(QStringLiteral("elyByOtp"));
    m_otp->setEchoMode(QLineEdit::Password);
    m_otp->setMaxLength(6);
    m_otp->setPlaceholderText(tr("Необязательно, если 2FA выключена"));
    m_otp->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{0,6}")), m_otp));
    form->addRow(tr("Логин или email Ely.by:"), m_username);
    form->addRow(tr("Пароль:"), m_password);
    form->addRow(tr("Код 2FA:"), m_otp);
    layout->addLayout(form);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("elyByLoginStatus"));
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);
    layout->addWidget(m_status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_login = buttons->button(QDialogButtonBox::Ok);
    m_login->setText(tr("Войти"));
    m_login->setObjectName(QStringLiteral("elyBySignIn"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Отмена"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &ElyByLoginDialog::signIn);
    connect(buttons, &QDialogButtonBox::rejected, this, &ElyByLoginDialog::reject);
}

ElyByLoginDialog::~ElyByLoginDialog()
{
    if (m_task) {
        disconnect(m_task.get(), nullptr, this, nullptr);
        if (m_task->isRunning())
            m_task->abort();
    }
    m_password->clear();
    m_otp->clear();
}

void ElyByLoginDialog::setWorking(bool working)
{
    m_login->setEnabled(!working);
    m_username->setEnabled(!working);
    m_password->setEnabled(!working);
    m_otp->setEnabled(!working);
}

void ElyByLoginDialog::signIn()
{
    if (m_task && m_task->isRunning())
        return;
    if (m_username->text().trimmed().isEmpty() || m_password->text().isEmpty() ||
        (!m_otp->text().isEmpty() && m_otp->text().size() != 6)) {
        m_status->setText(tr("Введите логин, пароль и, если нужно, 6-значный код 2FA."));
        return;
    }
    m_account = MinecraftAccount::createBlankElyBy();
    m_task = m_account->loginElyBy({ m_username->text().trimmed(), m_password->text(), m_otp->text() });
    m_password->clear();
    m_otp->clear();
    setWorking(true);
    m_status->setText(tr("Подключение к Ely.by…"));
    connect(m_task.get(), &Task::succeeded, this, &ElyByLoginDialog::accept);
    connect(m_task.get(), &Task::failed, this, [this](const QString& reason) {
        setWorking(false);
        m_status->setText(reason);
        m_password->setFocus();
    });
    connect(m_task.get(), &Task::aborted, this, [this] { setWorking(false); });
    m_task->start();
}

void ElyByLoginDialog::reject()
{
    if (m_task && m_task->isRunning())
        m_task->abort();
    m_password->clear();
    m_otp->clear();
    QDialog::reject();
}

MinecraftAccountPtr ElyByLoginDialog::newAccount(QWidget* parent)
{
    ElyByLoginDialog dialog(parent);
    return dialog.exec() == QDialog::Accepted ? dialog.m_account : nullptr;
}
