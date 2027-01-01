#include "Opml.h"

#include "Database.h"

#include <QUrl>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <functional>

namespace {

struct SOutline
{
    QString sName;
    QString sUrl;       // empty: group
    QString sWebsite;
    QList<SOutline> aChildren;
};

// Current element is <body> or <outline>
QList<SOutline> ReadOutlines(QXmlStreamReader& xml, int nDepth)
{
    QList<SOutline> aOutlines;
    while (xml.readNextStartElement()) {
        if (xml.name() != QLatin1String("outline") || nDepth > 20) {
            xml.skipCurrentElement();
            continue;
        }
        const QXmlStreamAttributes attributes = xml.attributes();
        SOutline outline;
        outline.sName = attributes.value(QLatin1String("text")).toString().simplified();
        if (outline.sName.isEmpty())
            outline.sName = attributes.value(QLatin1String("title")).toString().simplified();
        outline.sUrl = attributes.value(QLatin1String("xmlUrl")).toString().trimmed();
        outline.sWebsite = attributes.value(QLatin1String("htmlUrl")).toString().trimmed();
        outline.aChildren = ReadOutlines(xml, nDepth + 1);
        aOutlines.append(outline);
    }
    return aOutlines;
}

} // namespace

bool Opml::Import(QIODevice& device, CDatabase& db, QList<qint64>& aNewFeeds, QString* pError)
{
    // Read everything first: a damaged file must not be imported halfway
    QXmlStreamReader xml(&device);
    QList<SOutline> aOutlines;
    if (xml.readNextStartElement() && xml.name() == QLatin1String("opml")) {
        while (xml.readNextStartElement()) {
            if (xml.name() == QLatin1String("body"))
                aOutlines += ReadOutlines(xml, 0);
            else
                xml.skipCurrentElement();
        }
    }
    else if (!xml.hasError())
        xml.raiseError(QStringLiteral("Not an OPML file"));
    if (xml.hasError()) {
        if (pError)
            *pError = xml.errorString();
        return false;
    }

    QHash<QPair<qint64, QString>, qint64> groups;   // importing twice must not double the groups
    for (const SGroup& group : db.Groups())
        groups.insert({ group.nParent, group.sName }, group.nId);

    const std::function<void(const QList<SOutline>&, qint64)> Add = [&](const QList<SOutline>& aItems, qint64 nParent) {
        for (const SOutline& item : aItems) {
            if (!item.sUrl.isEmpty()) {
                const QUrl url(item.sUrl);
                if (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))
                    continue;
                if (const qint64 nFeed = db.AddFeed(item.sUrl, item.sName, item.sWebsite, nParent))
                    aNewFeeds.append(nFeed);
                continue;
            }
            if (item.aChildren.isEmpty())
                continue;
            const QString sName = item.sName.isEmpty() ? QStringLiteral("?") : item.sName;
            qint64& nGroup = groups[{ nParent, sName }];
            if (!nGroup)
                nGroup = db.AddGroup(sName, nParent);
            const qint64 nId = nGroup;      // the reference does not survive the recursion
            Add(item.aChildren, nId);
        }
    };
    db.Begin();
    Add(aOutlines, 0);
    return db.Commit();
}

bool Opml::Export(QIODevice& device, CDatabase& db)
{
    const QList<SGroup> aGroups = db.Groups();
    const QList<SFeed> aFeeds = db.Feeds();

    QXmlStreamWriter xml(&device);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("opml"));
    xml.writeAttribute(QStringLiteral("version"), QStringLiteral("2.0"));
    xml.writeStartElement(QStringLiteral("head"));
    xml.writeTextElement(QStringLiteral("title"), QStringLiteral("mkRssReader"));
    xml.writeEndElement();
    xml.writeStartElement(QStringLiteral("body"));

    const std::function<void(qint64)> Write = [&](qint64 nParent) {
        for (const SGroup& group : aGroups) {
            if (group.nParent != nParent)
                continue;
            xml.writeStartElement(QStringLiteral("outline"));
            xml.writeAttribute(QStringLiteral("text"), group.sName);
            Write(group.nId);
            xml.writeEndElement();
        }
        for (const SFeed& feed : aFeeds) {
            if (feed.nGroup != nParent)
                continue;
            xml.writeEmptyElement(QStringLiteral("outline"));
            xml.writeAttribute(QStringLiteral("type"), QStringLiteral("rss"));
            xml.writeAttribute(QStringLiteral("text"), feed.sName);
            xml.writeAttribute(QStringLiteral("title"), feed.sName);
            xml.writeAttribute(QStringLiteral("xmlUrl"), feed.sUrl);
            xml.writeAttribute(QStringLiteral("htmlUrl"), feed.sWebsite);
        }
    };
    Write(0);
    xml.writeEndDocument();
    return !xml.hasError();
}
