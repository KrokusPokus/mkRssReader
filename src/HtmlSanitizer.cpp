#include "HtmlSanitizer.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTextDocumentFragment>

namespace {

constexpr int kMaxDepth = 100;

const QSet<QString>& AllowedTags()
{
    static const QSet<QString> s_tags = {
        "a", "abbr", "b", "blockquote", "br", "caption", "cite", "code", "dd", "del", "details", "div", "dl", "dt", "em",
        "figcaption", "figure", "h1", "h2", "h3", "h4", "h5", "h6", "hr", "i", "img", "ins", "kbd", "li", "mark", "ol",
        "p", "pre", "q", "s", "samp", "small", "span", "strong", "sub", "summary", "sup", "table", "tbody", "td",
        "tfoot", "th", "thead", "tr", "tt", "u", "ul", "var" };
    return s_tags;
}

// Removed together with their content
const QSet<QString>& DroppedTags()
{
    static const QSet<QString> s_tags = {
        "applet", "audio", "button", "canvas", "embed", "frameset", "head", "iframe", "math", "noembed", "noframes", "noscript",
        "object", "script", "select", "style", "svg", "template", "textarea", "title", "video", "xmp" };
    return s_tags;
}

bool IsVoid(const QString& sTag)
{
    return sTag == QLatin1String("br") || sTag == QLatin1String("hr") || sTag == QLatin1String("img");
}

bool IsNameChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char(':') || c == QLatin1Char('_');
}

QString SafeUrl(const QString& sValue, const QUrl& urlBase, bool bImage)
{
    const QString sUrl = HtmlSanitizer::DecodeEntities(sValue).trimmed();
    if (sUrl.isEmpty() || sUrl.startsWith(QLatin1Char('#')))
        return {};
    if (bImage && sUrl.startsWith(QLatin1String("data:image/"), Qt::CaseInsensitive))
        return sUrl.toHtmlEscaped();

    QUrl url(sUrl);
    if (url.isRelative())
        url = urlBase.resolved(url);
    const QString sScheme = url.scheme();
    if (!url.isValid() || (sScheme != QLatin1String("http") && sScheme != QLatin1String("https") && (bImage || sScheme != QLatin1String("mailto"))))
        return {};
    return QString::fromLatin1(url.toEncoded()).toHtmlEscaped();
}

struct STag
{
    QString sName;
    bool    bClosing = false;
    QList<QPair<QString, QString>> aAttributes;
};

// nPos is at '<' and is moved behind the tag. False if this is not a tag; comments and declarations give an empty name.
bool ReadTag(const QString& s, qsizetype& nPos, STag& tag)
{
    const qsizetype nLen = s.size();
    qsizetype i = nPos + 1;
    if (i >= nLen)
        return false;

    if (s.at(i) == QLatin1Char('!') || s.at(i) == QLatin1Char('?')) {
        const bool bComment = QStringView(s).mid(i).startsWith(QLatin1String("!--"));
        const qsizetype nEnd = bComment ? s.indexOf(QLatin1String("-->"), i + 1) : s.indexOf(QLatin1Char('>'), i);
        nPos = nEnd < 0 ? nLen : nEnd + (bComment ? 3 : 1);
        return true;
    }
    if (s.at(i) == QLatin1Char('/')) {
        tag.bClosing = true;
        ++i;
    }
    if (i >= nLen || !s.at(i).isLetter())
        return false;
    const qsizetype nName = i;
    while (i < nLen && IsNameChar(s.at(i)))
        ++i;
    tag.sName = s.mid(nName, i - nName).toLower();

    while (i < nLen && s.at(i) != QLatin1Char('>')) {
        if (!IsNameChar(s.at(i))) {
            ++i;
            continue;
        }
        const qsizetype nAttr = i;
        while (i < nLen && IsNameChar(s.at(i)))
            ++i;
        const QString sAttr = s.mid(nAttr, i - nAttr).toLower();
        while (i < nLen && s.at(i).isSpace())
            ++i;
        QString sValue;
        if (i < nLen && s.at(i) == QLatin1Char('=')) {
            ++i;
            while (i < nLen && s.at(i).isSpace())
                ++i;
            if (i < nLen && (s.at(i) == QLatin1Char('"') || s.at(i) == QLatin1Char('\''))) {
                const QChar cQuote = s.at(i++);
                const qsizetype nEnd = s.indexOf(cQuote, i);
                sValue = s.mid(i, nEnd < 0 ? -1 : nEnd - i);
                i = nEnd < 0 ? nLen : nEnd + 1;
            }
            else {
                const qsizetype nValue = i;
                while (i < nLen && !s.at(i).isSpace() && s.at(i) != QLatin1Char('>'))
                    ++i;
                sValue = s.mid(nValue, i - nValue);
            }
        }
        tag.aAttributes.append({ sAttr, sValue });
    }
    nPos = qMin(i + 1, nLen);
    return true;
}

QString WriteAttributes(const STag& tag, const QUrl& urlBase)
{
    QString sOut;
    QSet<QString> seen;
    for (const auto& [sName, sValue] : tag.aAttributes) {
        if (seen.contains(sName))
            continue;
        QString sSafe;
        if (tag.sName == QLatin1String("a") && sName == QLatin1String("href"))
            sSafe = SafeUrl(sValue, urlBase, false);
        else if (tag.sName == QLatin1String("img") && sName == QLatin1String("src"))
            sSafe = SafeUrl(sValue, urlBase, true);
        else if (sName == QLatin1String("title") || sName == QLatin1String("alt"))
            sSafe = HtmlSanitizer::DecodeEntities(sValue).toHtmlEscaped();
        else if (sName == QLatin1String("width") || sName == QLatin1String("height") || sName == QLatin1String("colspan")
                 || sName == QLatin1String("rowspan") || sName == QLatin1String("start")) {
            bool bOk = false;
            const int n = sValue.toInt(&bOk);
            if (bOk && n >= 0 && n <= 10000)
                sSafe = QString::number(n);
        }
        if (sSafe.isEmpty())
            continue;
        seen.insert(sName);
        sOut += QLatin1Char(' ') + sName + QLatin1String("=\"") + sSafe + QLatin1Char('"');
    }
    return sOut;
}

} // namespace

QString HtmlSanitizer::Sanitize(const QString& sHtml, const QUrl& urlBase)
{
    QString sOut;
    sOut.reserve(sHtml.size());
    QStringList aOpen;

    qsizetype nPos = 0;
    while (nPos < sHtml.size()) {
        const QChar c = sHtml.at(nPos);
        if (c == QLatin1Char('>')) {
            sOut += QLatin1String("&gt;");
            ++nPos;
            continue;
        }
        if (c != QLatin1Char('<')) {
            sOut += c;
            ++nPos;
            continue;
        }

        STag tag;
        if (!ReadTag(sHtml, nPos, tag)) {
            sOut += QLatin1String("&lt;");
            ++nPos;
            continue;
        }

        if (!tag.bClosing && DroppedTags().contains(tag.sName)) {
            const qsizetype nEnd = sHtml.indexOf(QLatin1String("</") + tag.sName, nPos, Qt::CaseInsensitive);
            if (nEnd >= 0) {
                const qsizetype nClose = sHtml.indexOf(QLatin1Char('>'), nEnd);
                nPos = nClose < 0 ? sHtml.size() : nClose + 1;
            }
            continue;   // without an end tag only the tag itself is removed
        }
        if (!AllowedTags().contains(tag.sName))
            continue;

        if (tag.bClosing) {
            const qsizetype nOpen = aOpen.lastIndexOf(tag.sName);
            if (nOpen < 0)
                continue;
            while (aOpen.size() > nOpen)
                sOut += QLatin1String("</") + aOpen.takeLast() + QLatin1Char('>');
        }
        else if (IsVoid(tag.sName)) {
            const QString sAttributes = WriteAttributes(tag, urlBase);
            if (tag.sName != QLatin1String("img") || sAttributes.contains(QLatin1String(" src=")))
                sOut += QLatin1Char('<') + tag.sName + sAttributes + QLatin1Char('>');
        }
        else if (aOpen.size() < kMaxDepth) {
            sOut += QLatin1Char('<') + tag.sName + WriteAttributes(tag, urlBase) + QLatin1Char('>');
            aOpen.append(tag.sName);
        }
    }
    while (!aOpen.isEmpty())
        sOut += QLatin1String("</") + aOpen.takeLast() + QLatin1Char('>');
    return sOut;
}

QString HtmlSanitizer::DecodeEntities(const QString& sText)
{
    if (!sText.contains(QLatin1Char('&')))
        return sText;

    static const QRegularExpression s_re(QStringLiteral("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[a-zA-Z][a-zA-Z0-9]{1,31});"));
    QString sOut;
    qsizetype nLast = 0;
    auto it = s_re.globalMatch(sText);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const QString sName = match.captured(1);
        QString sChar;
        if (sName == QLatin1String("amp"))
            sChar = QStringLiteral("&");
        else if (sName == QLatin1String("lt"))
            sChar = QStringLiteral("<");
        else if (sName == QLatin1String("gt"))
            sChar = QStringLiteral(">");
        else if (sName == QLatin1String("quot"))
            sChar = QStringLiteral("\"");
        else if (sName == QLatin1String("apos"))
            sChar = QStringLiteral("'");
        else if (sName == QLatin1String("nbsp"))
            sChar = QChar(QChar::Nbsp);
        else    // Qt knows all names
            sChar = QTextDocumentFragment::fromHtml(match.captured(0)).toPlainText();
        sOut += QStringView(sText).mid(nLast, match.capturedStart() - nLast);
        sOut += sChar.isEmpty() ? match.captured(0) : sChar;
        nLast = match.capturedEnd();
    }
    sOut += QStringView(sText).mid(nLast);
    return sOut;
}

QString HtmlSanitizer::ToPlainText(const QString& sHtml)
{
    static const QRegularExpression s_reTags(QStringLiteral("<[^>]*>"));
    QString s = sHtml;
    return DecodeEntities(s.replace(s_reTags, QStringLiteral(" "))).simplified();
}

QString HtmlSanitizer::TitleToPlainText(const QString& sTitle)
{
    // Only common inline tags: "vector<int>" must stay as it is
    static const QRegularExpression s_reTags(QStringLiteral("</?(a|b|br|code|em|i|p|span|strong|sub|sup|tt|u)(\\s[^>]*)?/?>"),
                                             QRegularExpression::CaseInsensitiveOption);
    QString s = sTitle;
    return DecodeEntities(s.remove(s_reTags)).simplified();
}
