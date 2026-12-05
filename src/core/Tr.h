#pragma once

#include <QCoreApplication>
#include <QString>

#include <initializer_list>

namespace skyrix {

// Translation for code outside QObject classes. lupdate files a tr() call under the class
// it sits in ("skyrix::FileOps"), or under the namespace for a free function ("skyrix"); a
// file's own tr() helper asks those contexts in order and keeps the first translation.
// `n` >= 0: a plural text ("%n files"); without a translation %n becomes the number.
inline QString trIn(std::initializer_list<const char *> contexts, const char *source, int n = -1)
{
    const QString original = QString::fromUtf8(source);
    QString fallback = original;
    if (n >= 0)
        fallback.replace(QLatin1String("%n"), QString::number(n));
    for (const char *context : contexts) {
        const QString t = QCoreApplication::translate(context, source, nullptr, n);
        if (t != original && t != fallback)
            return t;
    }
    return fallback;
}

} // namespace skyrix
