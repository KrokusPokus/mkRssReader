#include "FeedParser.h"

#include "HtmlSanitizer.h"

#include <QCryptographicHash>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <QXmlStreamReader>

namespace {

const QLatin1String kNsAtom("http://www.w3.org/2005/Atom");
const QLatin1String kNsAtom03("http://purl.org/atom/ns#");
const QLatin1String kNsContent("http://purl.org/rss/1.0/modules/content/");
const QLatin1String kNsDc("http://purl.org/dc/elements/1.1/");

// Many feeds use HTML entities (&nbsp;) that XML does not know
class CHtmlEntityResolver : public QXmlStreamEntityResolver
{
public:
    QString resolveUndeclaredEntity(const QString& sName) override
    {
        const QString sEntity = QLatin1Char('&') + sName + QLatin1Char(';');
        const QString sChar = HtmlSanitizer::DecodeEntities(sEntity);
        return sChar == sEntity ? QStringLiteral("?") : sChar;
    }
};

QString ReadText(QXmlStreamReader& xml)
{
    return xml.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
}

// Content of the current element as markup (Atom, type="xhtml")
QString ReadInnerXml(QXmlStreamReader& xml)
{
    QString sOut;
    int nDepth = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            ++nDepth;
            sOut += QLatin1Char('<') + xml.name().toString();
            for (const QXmlStreamAttribute& attribute : xml.attributes())
                sOut += QLatin1Char(' ') + attribute.name().toString() + QLatin1String("=\"") + attribute.value().toString().toHtmlEscaped() + QLatin1Char('"');
            sOut += QLatin1Char('>');
        }
        else if (xml.isEndElement()) {
            if (nDepth-- == 0)
                break;
            if (xml.name() != QLatin1String("br") && xml.name() != QLatin1String("img") && xml.name() != QLatin1String("hr"))
                sOut += QLatin1String("</") + xml.name().toString() + QLatin1Char('>');
        }
        else if (xml.isCharacters() || xml.isEntityReference())
            sOut += xml.text().toString().toHtmlEscaped();
    }
    return sOut;
}

// Atom text construct as HTML
QString ReadAtomContent(QXmlStreamReader& xml)
{
    const QString sType = xml.attributes().value(QLatin1String("type")).toString().toLower();
    const QString sMode = xml.attributes().value(QLatin1String("mode")).toString().toLower();   // Atom 0.3
    if (sType == QLatin1String("xhtml") || sType == QLatin1String("application/xhtml+xml") || sMode == QLatin1String("xml"))
        return ReadInnerXml(xml);
    const QString sText = ReadText(xml);
    if (sType == QLatin1String("html") || sType == QLatin1String("text/html"))
        return sText;
    return sText.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>"));
}

QString ReadAtomTitle(QXmlStreamReader& xml)
{
    const QString sType = xml.attributes().value(QLatin1String("type")).toString().toLower();
    const QString sContent = ReadAtomContent(xml);
    if (sType.contains(QLatin1String("html")))
        return HtmlSanitizer::TitleToPlainText(sContent);
    return HtmlSanitizer::DecodeEntities(sContent).simplified();
}

QString Resolve(const QUrl& urlBase, const QString& sUrl)
{
    if (sUrl.isEmpty())
        return {};
    const QUrl url = urlBase.resolved(QUrl(sUrl));
    const bool bWeb = url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https");
    return bWeb ? QString::fromLatin1(url.toEncoded()) : QString();
}

// The best of the <link> elements of Atom is the one to the page itself
void ReadAtomLink(const QXmlStreamReader& xml, const QUrl& urlBase, QString& sUrl, QString* pEnclosure)
{
    const QXmlStreamAttributes attributes = xml.attributes();
    const QString sRel = attributes.value(QLatin1String("rel")).toString();
    const QString sHref = Resolve(urlBase, attributes.value(QLatin1String("href")).toString());
    if ((sRel.isEmpty() || sRel == QLatin1String("alternate")) && sUrl.isEmpty())
        sUrl = sHref;
    else if (sRel == QLatin1String("enclosure") && pEnclosure && pEnclosure->isEmpty())
        *pEnclosure = sHref;
}

QUrl ItemBase(const SParsedItem& item, const QUrl& urlFeed)
{
    return item.sUrl.isEmpty() ? urlFeed : QUrl(item.sUrl);
}

SParsedItem ReadRssItem(QXmlStreamReader& xml, const QUrl& urlFeed)
{
    SParsedItem item;
    QString sDescription, sContent, sGuidUrl;
    while (xml.readNextStartElement()) {
        const QString sName = xml.name().toString();
        const QString sNs = xml.namespaceUri().toString();
        if (sNs == kNsContent && sName == QLatin1String("encoded"))
            sContent = ReadText(xml);
        else if (sNs == kNsDc && sName == QLatin1String("creator"))
            item.sAuthor = HtmlSanitizer::TitleToPlainText(ReadText(xml));
        else if (sNs == kNsDc && sName == QLatin1String("date")) {
            const QDateTime dt = FeedParser::ParseDate(ReadText(xml));
            if (!item.dtPublished.isValid())
                item.dtPublished = dt;
        }
        else if (!sNs.isEmpty() && xml.prefix().size() > 0)
            xml.skipCurrentElement();       // media:title, atom:link, ... must not replace the elements of RSS
        else if (sName == QLatin1String("title"))
            item.sTitle = HtmlSanitizer::TitleToPlainText(ReadText(xml));
        else if (sName == QLatin1String("link"))
            item.sUrl = Resolve(urlFeed, ReadText(xml));
        else if (sName == QLatin1String("description"))
            sDescription = ReadText(xml);
        else if (sName == QLatin1String("author")) {
            if (const QString sAuthor = ReadText(xml); item.sAuthor.isEmpty())
                item.sAuthor = HtmlSanitizer::TitleToPlainText(sAuthor);
        }
        else if (sName == QLatin1String("pubDate")) {
            if (const QDateTime dt = FeedParser::ParseDate(ReadText(xml)); dt.isValid())
                item.dtPublished = dt;
        }
        else if (sName == QLatin1String("guid")) {
            const bool bPermaLink = xml.attributes().value(QLatin1String("isPermaLink")) != QLatin1String("false");
            item.sGuid = ReadText(xml);
            if (bPermaLink && item.sGuid.startsWith(QLatin1String("http")))
                sGuidUrl = Resolve(urlFeed, item.sGuid);
        }
        else if (sName == QLatin1String("enclosure")) {
            if (item.sEnclosure.isEmpty())
                item.sEnclosure = Resolve(urlFeed, xml.attributes().value(QLatin1String("url")).toString());
            xml.skipCurrentElement();
        }
        else
            xml.skipCurrentElement();
    }
    if (item.sUrl.isEmpty())
        item.sUrl = sGuidUrl;
    item.sHtml = HtmlSanitizer::Sanitize(sContent.isEmpty() ? sDescription : sContent, ItemBase(item, urlFeed));
    return item;
}

SParsedItem ReadAtomEntry(QXmlStreamReader& xml, const QUrl& urlFeed)
{
    SParsedItem item;
    QString sSummary, sContent;
    QDateTime dtUpdated;
    while (xml.readNextStartElement()) {
        const QString sName = xml.name().toString();
        const QString sNs = xml.namespaceUri().toString();
        if (sNs != kNsAtom && sNs != kNsAtom03)
            xml.skipCurrentElement();
        else if (sName == QLatin1String("title"))
            item.sTitle = ReadAtomTitle(xml);
        else if (sName == QLatin1String("id"))
            item.sGuid = ReadText(xml);
        else if (sName == QLatin1String("link")) {
            ReadAtomLink(xml, urlFeed, item.sUrl, &item.sEnclosure);
            xml.skipCurrentElement();
        }
        else if (sName == QLatin1String("summary"))
            sSummary = ReadAtomContent(xml);
        else if (sName == QLatin1String("content"))
            sContent = ReadAtomContent(xml);
        else if (sName == QLatin1String("published") || sName == QLatin1String("issued"))
            item.dtPublished = FeedParser::ParseDate(ReadText(xml));
        else if (sName == QLatin1String("updated") || sName == QLatin1String("modified"))
            dtUpdated = FeedParser::ParseDate(ReadText(xml));
        else if (sName == QLatin1String("author")) {
            while (xml.readNextStartElement()) {
                if (xml.name() == QLatin1String("name") && item.sAuthor.isEmpty())
                    item.sAuthor = ReadText(xml);
                else
                    xml.skipCurrentElement();
            }
        }
        else
            xml.skipCurrentElement();
    }
    if (!item.dtPublished.isValid())
        item.dtPublished = dtUpdated;
    item.sHtml = HtmlSanitizer::Sanitize(sContent.isEmpty() ? sSummary : sContent, ItemBase(item, urlFeed));
    return item;
}

// Articles are recognized by their guid. Without one (or if the feed uses it twice) link and title take its place.
void CompleteGuids(QList<SParsedItem>& aItems)
{
    QHash<QString, int> counts;
    for (SParsedItem& item : aItems) {
        if (item.sGuid.isEmpty())
            item.sGuid = item.sUrl;
        ++counts[item.sGuid];
    }
    QSet<QString> seen;
    QList<SParsedItem> aUnique;
    for (SParsedItem& item : aItems) {
        if (item.sGuid.isEmpty() || counts.value(item.sGuid) > 1) {
            const QString sKey = item.sUrl + QLatin1Char('\n') + item.sTitle + QLatin1Char('\n') + (item.sTitle.isEmpty() ? item.sHtml : QString());
            item.sGuid = QLatin1String("sha1:") + QString::fromLatin1(QCryptographicHash::hash(sKey.toUtf8(), QCryptographicHash::Sha1).toHex());
        }
        if (seen.contains(item.sGuid))
            continue;
        seen.insert(item.sGuid);
        aUnique.append(item);
    }
    aItems = aUnique;
}

} // namespace

SParsedFeed FeedParser::Parse(const QByteArray& baData, const QUrl& urlFeed)
{
    SParsedFeed feed;
    CHtmlEntityResolver resolver;
    QXmlStreamReader xml(baData.trimmed());
    xml.setEntityResolver(&resolver);

    if (!xml.readNextStartElement()) {
        feed.sError = xml.errorString();
        return feed;
    }

    const QString sRoot = xml.name().toString();
    const bool bAtom = sRoot == QLatin1String("feed");
    if (!bAtom && sRoot != QLatin1String("rss") && sRoot != QLatin1String("RDF")) {
        feed.sError = QStringLiteral("Not a feed (<%1>)").arg(sRoot);
        return feed;
    }

    // RSS 2.0 has the items inside of <channel>, RSS 1.0 next to it
    const auto ReadItem = [&]() {
        const SParsedItem item = bAtom ? ReadAtomEntry(xml, urlFeed) : ReadRssItem(xml, urlFeed);
        if (!xml.hasError())        // otherwise it is cut off
            feed.aItems.append(item);
    };
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement)
            continue;
        const QString sName = xml.name().toString();
        if (bAtom) {
            if (sName == QLatin1String("entry"))
                ReadItem();
            else if (sName == QLatin1String("title"))
                feed.sTitle = ReadAtomTitle(xml);
            else if (sName == QLatin1String("link"))
                ReadAtomLink(xml, urlFeed, feed.sWebsite, nullptr);
            else
                xml.skipCurrentElement();
        }
        else if (sName == QLatin1String("channel"))
            continue;
        else if (sName == QLatin1String("item"))
            ReadItem();
        else if (xml.prefix().isEmpty() && sName == QLatin1String("title"))
            feed.sTitle = HtmlSanitizer::TitleToPlainText(ReadText(xml));
        else if (xml.prefix().isEmpty() && sName == QLatin1String("link"))
            feed.sWebsite = Resolve(urlFeed, ReadText(xml));
        else
            xml.skipCurrentElement();
    }

    // A damaged feed is still good for the articles before the damage
    if (xml.hasError() && feed.aItems.isEmpty()) {
        feed.sError = QStringLiteral("%1 (line %2)").arg(xml.errorString()).arg(xml.lineNumber());
        return feed;
    }
    CompleteGuids(feed.aItems);
    feed.bOk = true;
    return feed;
}

QUrl FeedParser::FindFeedInHtml(const QByteArray& baData, const QUrl& urlPage)
{
    static const QRegularExpression s_reLink(QStringLiteral("<link\\s[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression s_reType(QStringLiteral("type\\s*=\\s*[\"']?application/(rss|atom)\\+xml"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression s_reHref(QStringLiteral("href\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s>]+))"), QRegularExpression::CaseInsensitiveOption);

    const QString sHtml = QString::fromUtf8(baData.left(512 * 1024));
    auto it = s_reLink.globalMatch(sHtml);
    while (it.hasNext()) {
        const QString sLink = it.next().captured(0);
        const QRegularExpressionMatch match = s_reHref.match(sLink);
        if (!s_reType.match(sLink).hasMatch() || !match.hasMatch())
            continue;
        const QString sHref = match.captured(1) + match.captured(2) + match.captured(3);
        const QString sUrl = Resolve(urlPage, HtmlSanitizer::DecodeEntities(sHref));
        if (!sUrl.isEmpty())
            return QUrl(sUrl);
    }
    return {};
}

QDateTime FeedParser::ParseDate(const QString& sDate)
{
    const QString s = sDate.simplified();
    QDateTime dt = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (dt.isValid()) {
        if (dt.timeSpec() == Qt::LocalTime)     // no time zone given
            dt.setTimeZone(QTimeZone::UTC);
        return dt.toUTC();
    }

    // RFC 822, tolerant: optional weekday, one or two digits, optional seconds, time zone as a name
    static const QRegularExpression s_re(QStringLiteral(
        "(\\d{1,2})[ -]([A-Za-z]{3})[a-z]*[ -](\\d{2,4}) (\\d{1,2}):(\\d{2})(?::(\\d{2}))?(?:\\.\\d+)?\\s*([+-]\\d{2}):?(\\d{2})?|"
        "(\\d{1,2})[ -]([A-Za-z]{3})[a-z]*[ -](\\d{2,4}) (\\d{1,2}):(\\d{2})(?::(\\d{2}))?(?:\\.\\d+)?\\s*([A-Za-z]*)"));
    const QRegularExpressionMatch match = s_re.match(s);
    if (!match.hasMatch())
        return {};
    const bool bNumeric = !match.captured(1).isEmpty();
    const int n = bNumeric ? 1 : 9;

    static const QStringList s_months = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
    const int nMonth = int(s_months.indexOf(match.captured(n + 1).toLower())) + 1;
    int nYear = match.captured(n + 2).toInt();
    if (nYear < 100)
        nYear += nYear < 70 ? 2000 : 1900;

    int nOffset = 0;    // minutes
    if (bNumeric) {
        nOffset = match.captured(7).mid(1).toInt() * 60 + match.captured(8).toInt();
        if (match.captured(7).startsWith(QLatin1Char('-')))
            nOffset = -nOffset;
    }
    else {
        static const QHash<QString, int> s_zones = {
            { "EST", -300 }, { "EDT", -240 }, { "CST", -360 }, { "CDT", -300 }, { "MST", -420 }, { "MDT", -360 },
            { "PST", -480 }, { "PDT", -420 }, { "CET", 60 }, { "CEST", 120 }, { "MEZ", 60 }, { "MESZ", 120 }, { "BST", 60 } };
        nOffset = s_zones.value(match.captured(15).toUpper(), 0);
    }

    const QDate date(nYear, nMonth, match.captured(n).toInt());
    const QTime time(match.captured(n + 3).toInt(), match.captured(n + 4).toInt(), qMin(match.captured(n + 5).toInt(), 59));
    if (!date.isValid() || !time.isValid())
        return {};
    return QDateTime(date, time, QTimeZone::UTC).addSecs(-nOffset * 60);
}
