#ifndef OPML_H
#define OPML_H

#include <QList>
#include <QString>

class CDatabase;
class QIODevice;

namespace Opml
{
    // Adds the feeds of the file; those that already exist stay as they are. False if it is not a readable OPML file.
    bool Import(QIODevice& device, CDatabase& db, QList<qint64>& aNewFeeds, QString* pError);
    bool Export(QIODevice& device, CDatabase& db);
}

#endif // OPML_H
