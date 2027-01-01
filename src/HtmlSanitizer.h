#ifndef HTMLSANITIZER_H
#define HTMLSANITIZER_H

#include <QString>
#include <QUrl>

// Feed content is foreign HTML that is shown next to other articles on one page. Only known harmless tags and attributes
// pass, every opened tag is closed again, and links are made absolute (http, https, mailto only).
namespace HtmlSanitizer
{
    QString Sanitize(const QString& sHtml, const QUrl& urlBase);

    QString DecodeEntities(const QString& sText);
    QString ToPlainText(const QString& sHtml);      // for searching
    QString TitleToPlainText(const QString& sTitle); // titles are text, but many feeds put HTML into them
}

#endif // HTMLSANITIZER_H
