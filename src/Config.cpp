#include "Config.h"

#include <QSettings>

namespace {
const QString kPageSize      = QStringLiteral("Reading/PageSize");
const QString kShowImages    = QStringLiteral("Reading/ShowImages");
} // namespace

void CConfig::Load(QSettings& settings)
{
    nPageSize = qBound(1, settings.value(kPageSize, nPageSize).toInt(), 200);
    bShowImages = settings.value(kShowImages, bShowImages).toBool();
}

void CConfig::Save(QSettings& settings) const
{
    settings.setValue(kPageSize, nPageSize);
    settings.setValue(kShowImages, bShowImages);
}
