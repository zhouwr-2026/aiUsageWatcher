// SPDX-License-Identifier: GPL-2.0-or-later

#include "starmapclient.h"

#include "resilientnetworkrequest.h"
#include "starmapresponseparser.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

namespace
{
QVariantMap emptySnapshot(const QString &status, const QString &error = {})
{
    return {
        {QStringLiteral("providerId"), QStringLiteral("starmap")},
        {QStringLiteral("statusLabel"), status},
        {QStringLiteral("errorText"), error},
        {QStringLiteral("plans"), QVariantList{}},
    };
}

QVariantMap toVariantMap(const StarmapParseResult &parsed)
{
    QVariantList plans;
    bool hasValid = false;
    for (const StarmapQuota &quota : parsed.quotas) {
        plans.push_back(QVariantMap{
            {QStringLiteral("planId"), quota.planId},
            {QStringLiteral("planName"), quota.planName},
            {QStringLiteral("used"), quota.usedPercent},
            {QStringLiteral("total"), 100.0},
            {QStringLiteral("unit"), QStringLiteral("%")},
            {QStringLiteral("resetText"), quota.resetText},
            {QStringLiteral("resetAt"), 0},
            {QStringLiteral("extraText"), QString()},
            {QStringLiteral("isValid"), quota.valid},
            {QStringLiteral("invalidReason"), quota.invalidReason},
        });
        hasValid = hasValid || quota.valid;
    }
    return {
        {QStringLiteral("providerId"), QStringLiteral("starmap")},
        {QStringLiteral("statusLabel"), hasValid ? QStringLiteral("可用")
                                                 : QStringLiteral("无有效数据")},
        {QStringLiteral("errorText"), hasValid ? QString()
                                               : QStringLiteral("星图未返回可用的周期额度")},
        {QStringLiteral("plans"), plans},
    };
}

bool validCredential(const QString &credential)
{
    return !credential.isEmpty()
        && !credential.contains(QChar(u'\n'))
        && !credential.contains(QChar(u'\r'));
}
}

StarmapClient::StarmapClient(QObject *parent)
    : CredentialClientBase(parent)
{
    setSnapshot(emptySnapshot(QStringLiteral("未配置")));
}

StarmapClient::~StarmapClient() = default;

QVariantMap StarmapClient::emptySnapshot(const QString &status, const QString &error) const
{
    return ::emptySnapshot(status, error);
}

QString StarmapClient::walletEntryKey() const
{
    return QStringLiteral("starmap");
}

QString StarmapClient::credentialEmptyText() const
{
    return QStringLiteral("Cookie 或 API Key 不能为空");
}

QString StarmapClient::credentialMissingText() const
{
    return QStringLiteral("尚未保存星图 Cookie");
}

QString StarmapClient::credentialSavedText() const
{
    return QStringLiteral("星图凭据已保存到 KDE 钱包");
}

QString StarmapClient::credentialClearedText() const
{
    return QStringLiteral("星图凭据已移除");
}

void StarmapClient::saveCredential(const QString &value)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        setCredentialState(credentialEmptyText(), false, true);
        return;
    }
    if (!validCredential(trimmed)) {
        setCredentialState(QStringLiteral("星图凭据不能包含换行"), false, true);
        return;
    }
    m_authInvalid = false;
    submitCredentialSave(trimmed);
}

void StarmapClient::handleCredentialReadOk(const QString &rawValue)
{
    const QString trimmed = rawValue.trimmed();
    if (!validCredential(trimmed)) {
        setStoredSecret({});
        setCredentialState(QStringLiteral("星图凭据格式无效，请重新保存"), false, true);
        return;
    }
    setStoredSecret(trimmed.toUtf8());
    setCredentialState(QStringLiteral("已保存在 KDE 钱包"), false, false);
    refresh();
}

QUrl StarmapClient::overviewEndpoint()
{
    return QUrl(QStringLiteral("https://ai.csdn.net/api/model/v1/plan/overview"));
}

QNetworkRequest StarmapClient::createRequest(const QUrl &url, QByteArrayView credential)
{
    QNetworkRequest request(url);
    const QByteArray value = credential.toByteArray();
    if (value.contains('=') || value.contains(';')) {
        request.setRawHeader("Cookie", value);
    } else {
        request.setRawHeader("Authorization", QByteArrayLiteral("Bearer ") + value);
    }
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("User-Agent", "AIQuotaPilot/0.2");
    request.setTransferTimeout(15000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::SameOriginRedirectPolicy);
    return request;
}

void StarmapClient::refresh()
{
    if (m_authInvalid) {
        return;
    }
    if (m_loading) {
        m_refreshPending = true;
        return;
    }
    if (m_storedSecret.isEmpty()) {
        setSnapshot(emptySnapshot(QStringLiteral("未配置")));
        return;
    }

    m_activeSecret.fill('\0');
    m_activeSecret = m_storedSecret;
    setLoading(true);
    m_lastRequestError.clear();

    auto *req = new ResilientNetworkRequest(m_network, this);
    m_request = req;
    QPointer<StarmapClient> self = this;

    auto finalize = [self, req](const QString &errorMessage) {
        if (req->parent() == self.data()) {
            req->deleteLater();
        }
        if (!self) {
            return;
        }
        if (self->m_request == req) {
            self->m_request = nullptr;
        }
        if (self->m_refreshInterrupted) {
            self->m_refreshInterrupted = false;
            self->m_refreshPending = false;
            self->finishRefresh();
            QTimer::singleShot(0, self.data(), &StarmapClient::refresh);
            return;
        }
        if (!errorMessage.isEmpty()) {
            self->setError(errorMessage);
        }
        self->finishRefresh();
        if (self->m_refreshPending) {
            self->m_refreshPending = false;
            QTimer::singleShot(0, self.data(), &StarmapClient::refresh);
        }
    };

    req->get(createRequest(overviewEndpoint(), m_activeSecret),
             [self, req, finalize](ResilientNetworkRequest::Result result) {
        if (!self) {
            req->deleteLater();
            return;
        }
        switch (result.outcome) {
        case ResilientNetworkRequest::Outcome::Success: {
            const StarmapParseResult parsed = StarmapResponseParser::parse(
                result.payload, result.httpStatus);
            if (!parsed.ok) {
                finalize(QStringLiteral("星图 %1").arg(parsed.errorMessage));
            } else if (!parsed.hasPlan) {
                self->setSnapshot(self->emptySnapshot(QStringLiteral("未开通套餐")));
                finalize({});
            } else if (parsed.quotas.isEmpty()) {
                self->setSnapshot(self->emptySnapshot(QStringLiteral("暂无用量")));
                finalize({});
            } else {
                self->setSnapshot(toVariantMap(parsed));
                finalize({});
            }
            return;
        }
        case ResilientNetworkRequest::Outcome::Aborted:
            self->m_refreshInterrupted = true;
            finalize({});
            return;
        case ResilientNetworkRequest::Outcome::NonRetryableFailure:
        case ResilientNetworkRequest::Outcome::RetryableFailure: {
            QString message;
            if (result.responseTooLarge) {
                message = QStringLiteral("星图响应过大，已拒绝处理");
            } else if (result.httpStatus == 401 || result.httpStatus == 403) {
                self->m_authInvalid = true;
                self->setCredentialState(
                    QStringLiteral("星图凭据无效或已过期，请更新 Cookie"), false, true);
                message = QStringLiteral("星图凭据无效或已过期，请在配置页更新 Cookie 或 API Key");
            } else if (result.httpStatus == 429) {
                message = QStringLiteral("星图请求过于频繁，请稍后重试");
            } else if (result.httpStatus >= 500) {
                message = QStringLiteral("星图服务暂时不可用");
            } else if (!result.errorMessage.isEmpty()) {
                message = result.errorMessage;
                if (!message.startsWith(QStringLiteral("星图"))) {
                    message = QStringLiteral("星图 %1").arg(message);
                }
            } else {
                message = QStringLiteral("星图无法连接服务");
            }
            finalize(message);
            return;
        }
        }
    });
}
