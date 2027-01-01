#ifndef FEEDPARSER_H
#define FEEDPARSER_H

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QUrl>

struct SParsedItem
{
    QString   sGuid;        // never empty, unique within the feed
    QString   sTitle;       // plain text
    QString   sUrl;
    QString   sAuthor;
    QString   sHtml;        // sanitized
    QString   sEnclosure;   // podcast etc.
    QDateTime dtPublished;  // invalid if the feed gives none
};

struct SParsedFeed
{
    bool    bOk = false;
    QString sError;
    QString sTitle;
    QString sWebsite;
    QList<SParsedItem> aItems;
};

// RSS 0.9x/2.0, RSS 1.0 (RDF) and Atom
namespace FeedParser
{
    SParsedFeed Parse(const QByteArray& baData, const QUrl& urlFeed);

    // Feed address announced by a web page (<link rel="alternate">), empty if there is none
    QUrl FindFeedInHtml(const QByteArray& baData, const QUrl& urlPage);

    QDateTime ParseDate(const QString& sDate);
}

#endif // FEEDPARSER_H
