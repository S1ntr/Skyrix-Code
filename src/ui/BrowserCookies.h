#pragma once

#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace skyrix::qml {

// QML: keeps a browser profile's newest cookies over a crash (see CookieJournal).
//   BrowserCookies { id: cookies }  …  cookies.keep(profile, folder)  // before its first page
class BrowserCookies : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    using QObject::QObject;
    // `profile`: the WebEngineProfile, `folder`: where it is kept.
    Q_INVOKABLE void keep(QObject *profile, const QString &folder);
};

} // namespace skyrix::qml
