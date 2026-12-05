#include "app/SettingsSearchController.h"

#include <QVariantMap>

#include "core/SettingsIndex.h"

namespace skyrix {

SettingsSearchController::SettingsSearchController(const ISettingsSearch *index, QObject *parent)
    : QObject(parent), m_index(index)
{
}

QVariantList SettingsSearchController::search(const QString &query) const
{
    QVariantList out;
    for (const SettingsHit &h : m_index->search(query))
        out.append(QVariantMap{{"page", h.entry.page},
                               {"anchor", h.entry.anchor},
                               {"label", h.entry.label},
                               {"pageLabel", h.pageLabel},
                               {"isPage", h.entry.isPage()}});
    return out;
}

} // namespace skyrix
