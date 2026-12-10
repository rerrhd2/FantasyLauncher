#include "ClaimAccount.h"
#include <launch/LaunchTask.h>

#include "Application.h"
#include "minecraft/auth/AccountList.h"

ClaimAccount::ClaimAccount(LaunchTask* parent, AuthSessionPtr session) : LaunchStep(parent)
{
    if (session->launchMode == LaunchMode::Normal) {
        auto accounts = APPLICATION->accounts();
        if (session->account_id.isEmpty()) {
            m_account = accounts->getAccountByProfileName(session->player_name);
        } else {
            for (int i = 0; i < accounts->count(); ++i) {
                if (accounts->at(i)->internalId() == session->account_id) {
                    m_account = accounts->at(i);
                    break;
                }
            }
        }
    }
}

void ClaimAccount::executeTask()
{
    if (m_account) {
        lock.reset(new UseLock(m_account.get()));
    }
    emitSucceeded();
}

void ClaimAccount::finalize()
{
    lock.reset();
}
