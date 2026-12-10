// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <QDialog>

#include "minecraft/auth/MinecraftAccount.h"

class QLabel;
class QLineEdit;
class QPushButton;

class ElyByLoginDialog : public QDialog {
    Q_OBJECT
   public:
    explicit ElyByLoginDialog(QWidget* parent = nullptr);
    ~ElyByLoginDialog() override;
    static MinecraftAccountPtr newAccount(QWidget* parent);

   protected:
    void reject() override;

   private:
    void signIn();
    void setWorking(bool working);

    QLineEdit* m_username;
    QLineEdit* m_password;
    QLineEdit* m_otp;
    QLabel* m_status;
    QPushButton* m_login;
    MinecraftAccountPtr m_account;
    shared_qobject_ptr<AuthFlow> m_task;
};
