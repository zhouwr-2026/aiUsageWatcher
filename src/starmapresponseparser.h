// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <QByteArrayView>
#include <QList>
#include <QString>

struct StarmapQuota {
    QString planId;
    QString planName;
    double usedPercent = 0;
    QString resetText;
    bool valid = true;
    QString invalidReason;
};

struct StarmapParseResult {
    bool ok = false;
    QString errorMessage;
    bool hasPlan = false;
    QList<StarmapQuota> quotas;
};

class StarmapResponseParser
{
public:
    static StarmapParseResult parse(QByteArrayView payload, int httpStatus);
};
