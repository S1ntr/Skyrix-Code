#pragma once

#include <QObject>
#include <QVariantList>

namespace skyrix {

class ISettingsSearch;

// QML face of the Settings search (singleton `SettingsSearch`).
class SettingsSearchController : public QObject {
    Q_OBJECT

public:
    explicit SettingsSearchController(const ISettingsSearch *index, QObject *parent = nullptr);

    // [{ page, anchor, label, pageLabel, isPage }], best first.
    Q_INVOKABLE QVariantList search(const QString &query) const;

private:
    const ISettingsSearch *m_index;
};

} // namespace skyrix
