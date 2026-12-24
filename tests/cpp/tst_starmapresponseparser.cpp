// SPDX-License-Identifier: GPL-2.0-or-later

#include <QtTest>

#include "starmapresponseparser.h"

class TestStarmapResponseParser : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesCodingPlanBuckets();
    void parsesFlatDataShape();
    void rejectsInvalidStatusAndCode();
    void keepsInvalidBucketVisible();
};

void TestStarmapResponseParser::parsesCodingPlanBuckets()
{
    const QByteArray payload = R"({
        "code": 200,
        "msg": "success",
        "data": {
            "codingPlan": {
                "planTier": "max",
                "purchased": true,
                "buckets": [
                    {"quotaCode": "1_month", "used": 10000, "quotaLimit": 40000, "endTime": "2027-01-01T00:00:00+08:00"},
                    {"quotaCode": "5_hour", "used": 100, "quotaLimit": 600, "endTime": "2026-12-24T15:00:00+08:00"},
                    {"quotaCode": "1_week", "usagePercent": 28.57, "endTime": "2026-12-29T00:00:00+08:00"},
                    {"quotaCode": "ignored", "used": 1, "quotaLimit": 2}
                ]
            }
        }
    })";

    const StarmapParseResult result = StarmapResponseParser::parse(payload, 200);

    QVERIFY(result.ok);
    QVERIFY(result.hasPlan);
    QCOMPARE(result.quotas.size(), 3);
    QCOMPARE(result.quotas[0].planId, QStringLiteral("five-hour"));
    QCOMPARE(result.quotas[0].planName, QStringLiteral("5 小时"));
    QVERIFY(qAbs(result.quotas[0].usedPercent - 16.6667) < 0.01);
    QVERIFY(!result.quotas[0].resetText.isEmpty());
    QCOMPARE(result.quotas[1].planId, QStringLiteral("weekly"));
    QVERIFY(qAbs(result.quotas[1].usedPercent - 28.57) < 0.01);
    QCOMPARE(result.quotas[2].planId, QStringLiteral("monthly"));
    QVERIFY(qAbs(result.quotas[2].usedPercent - 25.0) < 0.01);
}

void TestStarmapResponseParser::parsesFlatDataShape()
{
    const QByteArray payload = R"({
        "code": 200,
        "data": {
            "purchased": true,
            "planTier": "pro",
            "buckets": [
                {"quotaCode": "5_hour", "usagePercent": 42}
            ]
        }
    })";

    const StarmapParseResult result = StarmapResponseParser::parse(payload, 200);

    QVERIFY(result.ok);
    QVERIFY(result.hasPlan);
    QCOMPARE(result.quotas.size(), 1);
    QCOMPARE(result.quotas[0].planId, QStringLiteral("five-hour"));
    QVERIFY(qAbs(result.quotas[0].usedPercent - 42.0) < 0.01);
}

void TestStarmapResponseParser::rejectsInvalidStatusAndCode()
{
    const StarmapParseResult unauthorized = StarmapResponseParser::parse("{}", 401);
    QVERIFY(!unauthorized.ok);
    QVERIFY(unauthorized.errorMessage.contains(QStringLiteral("401")));

    const QByteArray payload = R"({"code": 401, "msg": "登录已过期"})";
    const StarmapParseResult expired = StarmapResponseParser::parse(payload, 200);
    QVERIFY(!expired.ok);
    QVERIFY(expired.errorMessage.contains(QStringLiteral("登录已过期")));

    const StarmapParseResult malformed = StarmapResponseParser::parse("not json", 200);
    QVERIFY(!malformed.ok);
}

void TestStarmapResponseParser::keepsInvalidBucketVisible()
{
    const QByteArray payload = R"({
        "code": 200,
        "data": {
            "purchased": true,
            "buckets": [
                {"quotaCode": "1_week"},
                {"quotaCode": "5_hour", "used": 10, "quotaLimit": 100}
            ]
        }
    })";

    const StarmapParseResult result = StarmapResponseParser::parse(payload, 200);

    QVERIFY(result.ok);
    QCOMPARE(result.quotas.size(), 2);
    QCOMPARE(result.quotas[0].planId, QStringLiteral("five-hour"));
    QVERIFY(result.quotas[0].valid);
    QCOMPARE(result.quotas[1].planId, QStringLiteral("weekly"));
    QVERIFY(!result.quotas[1].valid);
    QVERIFY(!result.quotas[1].invalidReason.isEmpty());
}

QTEST_MAIN(TestStarmapResponseParser)
#include "tst_starmapresponseparser.moc"
