#include "Config.h"

#include <QSettings>

namespace {
const QString kUpdateMinutes = QStringLiteral("Update/IntervalMinutes");
const QString kUpdateAtStart = QStringLiteral("Update/AtStart");
const QString kPageSize      = QStringLiteral("Reading/PageSize");
const QString kShowImages    = QStringLiteral("Reading/ShowImages");
} // namespace

void CConfig::Load(QSettings& settings)
{
    nUpdateMinutes = qBound(0, settings.value(kUpdateMinutes, nUpdateMinutes).toInt(), 24 * 60);
    bUpdateAtStart = settings.value(kUpdateAtStart, bUpdateAtStart).toBool();
    nPageSize = qBound(1, settings.value(kPageSize, nPageSize).toInt(), 200);
    bShowImages = settings.value(kShowImages, bShowImages).toBool();
}

void CConfig::Save(QSettings& settings) const
{
    settings.setValue(kUpdateMinutes, nUpdateMinutes);
    settings.setValue(kUpdateAtStart, bUpdateAtStart);
    settings.setValue(kPageSize, nPageSize);
    settings.setValue(kShowImages, bShowImages);
}
