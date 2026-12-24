// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QByteArrayView>
#include <QNetworkRequest>
#include <QUrl>
#include <QVariantMap>

#include "credentialclientbase.h"

/**
 * 星图 AI（ai.csdn.net）Coding Plan 用量客户端。
 *
 * 凭据可以是浏览器 Cookie（含登录会话）或 API Key：包含 '=' 或 ';' 的值按
 * Cookie 认证，其余按 Authorization: Bearer 发送。凭据保存在 KDE 钱包。
 */
class StarmapClient : public CredentialClientBase
{
    Q_OBJECT

public:
    explicit StarmapClient(QObject *parent = nullptr);
    ~StarmapClient() override;

    Q_INVOKABLE void refresh() override;
    Q_INVOKABLE void saveCredential(const QString &value) override;

    static QUrl overviewEndpoint();
    static QNetworkRequest createRequest(const QUrl &url, QByteArrayView credential);

protected:
    QString walletEntryKey() const override;
    QVariantMap emptySnapshot(const QString &status, const QString &error = {}) const override;
    void handleCredentialReadOk(const QString &rawValue) override;
    QString credentialEmptyText() const override;
    QString credentialMissingText() const override;
    QString credentialSavedText() const override;
    QString credentialClearedText() const override;

private:
    bool m_authInvalid = false;
};
