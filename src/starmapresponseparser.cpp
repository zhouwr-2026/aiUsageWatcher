// SPDX-License-Identifier: GPL-2.0-or-later

#include "starmapresponseparser.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

#include <algorithm>
#include <cmath>

namespace
{
StarmapParseResult failure(const QString &message)
{
    StarmapParseResult result;
    result.ok = false;
    result.errorMessage = message;
    return result;
}

bool readNumber(const QJsonValue &value, double &result)
{
    if (value.isDouble()) {
        const double number = value.toDouble();
        if (!std::isfinite(number)) {
            return false;
        }
        result = number;
        return true;
    }
    if (value.isString()) {
        bool ok = false;
        const double number = value.toString().trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(number)) {
            return false;
        }
        result = number;
        return true;
    }
    return false;
}

QString resetTextFor(const QJsonObject &bucket)
{
    QJsonValue value = bucket.value(QStringLiteral("endTime"));
    if (!value.isString() || value.toString().trimmed().isEmpty()) {
        value = bucket.value(QStringLiteral("currentEndTime"));
    }
    if (value.isString()) {
        const QString text = value.toString().trimmed();
        QString normalized = text;
        if (normalized.size() >= 19 && normalized.at(10) == QLatin1Char(' ')) {
            normalized[10] = QLatin1Char('T');
        }
        const QDateTime parsed = QDateTime::fromString(normalized, Qt::ISODate);
        return parsed.isValid()
            ? parsed.toLocalTime().toString(QStringLiteral("MM-dd HH:mm"))
            : text;
    }
    if (value.isDouble()) {
        const double raw = value.toDouble();
        if (!std::isfinite(raw) || raw <= 0) {
            return {};
        }
        const qint64 numeric = qint64(raw);
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (numeric < 1000000000LL) {
            return QDateTime::fromMSecsSinceEpoch(nowMs + numeric * 1000)
                .toLocalTime().toString(QStringLiteral("MM-dd HH:mm"));
        }
        return (numeric > 100000000000LL
                    ? QDateTime::fromMSecsSinceEpoch(numeric)
                    : QDateTime::fromSecsSinceEpoch(numeric))
            .toLocalTime().toString(QStringLiteral("MM-dd HH:mm"));
    }
    return {};
}

struct QuotaMeta {
    const char *quotaCode;
    const char *planId;
    const char *planName;
    int order;
};

const QuotaMeta quotaMeta[] = {
    {"5_hour", "five-hour", "5 小时", 0},
    {"1_week", "weekly", "本周", 1},
    {"1_month", "monthly", "本月", 2},
};

const QuotaMeta *metaFor(const QString &quotaCode)
{
    for (const QuotaMeta &meta : quotaMeta) {
        if (quotaCode == QLatin1String(meta.quotaCode)) {
            return &meta;
        }
    }
    return nullptr;
}

StarmapQuota quotaFromBucket(const QJsonObject &bucket, const QuotaMeta &meta)
{
    StarmapQuota quota;
    quota.planId = QString::fromLatin1(meta.planId);
    quota.planName = QString::fromUtf8(meta.planName);
    quota.resetText = resetTextFor(bucket);

    double used = 0;
    double limit = 0;
    double usagePercent = 0;
    const bool hasUsed = readNumber(bucket.value(QStringLiteral("used")), used);
    const bool hasLimit = readNumber(bucket.value(QStringLiteral("quotaLimit")), limit);
    const bool hasPercent = readNumber(bucket.value(QStringLiteral("usagePercent")), usagePercent);

    double percent = -1;
    if (hasUsed && hasLimit && limit > 0) {
        percent = used / limit * 100;
    } else if (hasPercent) {
        percent = usagePercent;
    }
    if (!std::isfinite(percent) || percent < 0) {
        quota.valid = false;
        quota.invalidReason = QStringLiteral("额度字段无效");
        return quota;
    }
    quota.usedPercent = std::clamp(percent, 0.0, 100.0);
    return quota;
}
}

StarmapParseResult StarmapResponseParser::parse(QByteArrayView payload, int httpStatus)
{
    if (httpStatus == 401 || httpStatus == 403) {
        return failure(QStringLiteral("鉴权失败 (HTTP %1)").arg(httpStatus));
    }
    if (httpStatus < 200 || httpStatus >= 300) {
        return failure(QStringLiteral("接口错误 (HTTP %1)").arg(httpStatus));
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray(payload), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        return failure(QStringLiteral("星图返回了无法识别的数据"));
    }
    const QJsonObject body = document.object();

    const QJsonValue codeValue = body.value(QStringLiteral("code"));
    double numericCode = 0;
    const bool hasNumericCode = readNumber(codeValue, numericCode);
    const bool hasStringCode = codeValue.isString() && !codeValue.toString().trimmed().isEmpty();
    if ((hasNumericCode && numericCode != 200)
        || (!hasNumericCode && hasStringCode && codeValue.toString().trimmed() != QLatin1String("200"))) {
        const QString message = body.value(QStringLiteral("msg")).toString().trimmed();
        return failure(message.isEmpty()
                           ? QStringLiteral("星图接口返回错误")
                           : QStringLiteral("星图：%1").arg(message));
    }

    const QJsonObject data = body.value(QStringLiteral("data")).toObject();
    if (data.isEmpty() && !body.value(QStringLiteral("data")).isObject()) {
        return failure(QStringLiteral("星图返回了无法识别的数据"));
    }

    QJsonObject codingPlan;
    const bool nested = data.value(QStringLiteral("codingPlan")).isObject();
    if (nested) {
        codingPlan = data.value(QStringLiteral("codingPlan")).toObject();
    } else if (data.value(QStringLiteral("purchased")).isBool()
               || data.value(QStringLiteral("subscriptions")).isArray()
               || !data.value(QStringLiteral("goodsId")).toString().trimmed().isEmpty()
               || !data.value(QStringLiteral("planId")).toString().trimmed().isEmpty()
               || !data.value(QStringLiteral("planTier")).toString().trimmed().isEmpty()) {
        codingPlan = data;
    }

    StarmapParseResult result;
    result.ok = true;
    result.hasPlan = !codingPlan.isEmpty()
        || data.value(QStringLiteral("purchased")).toBool(false);

    QJsonArray buckets = codingPlan.value(QStringLiteral("buckets")).toArray();
    if (buckets.isEmpty() && !nested) {
        buckets = data.value(QStringLiteral("buckets")).toArray();
    }

    QList<QPair<int, StarmapQuota>> ordered;
    QList<int> seenOrders;
    for (const QJsonValue &value : buckets) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject bucket = value.toObject();
        const QString quotaCode = bucket.value(QStringLiteral("quotaCode")).toString().trimmed();
        const QuotaMeta *meta = metaFor(quotaCode);
        if (!meta || seenOrders.contains(meta->order)) {
            continue;
        }
        seenOrders.append(meta->order);
        ordered.append({meta->order, quotaFromBucket(bucket, *meta)});
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const auto &left, const auto &right) { return left.first < right.first; });
    for (const auto &entry : ordered) {
        result.quotas.append(entry.second);
    }
    return result;
}
