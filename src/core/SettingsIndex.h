#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace skyrix {

// One thing the Settings search can find: a whole page or one option on it.
// `anchor` names the item on the page to scroll to and flash (empty = the page itself).
struct SettingsEntry {
    QString page;   // page id of SettingsDialog: appearance, providers, subscriptions, …
    QString anchor; // empty for a page entry
    QString label;  // what the user sees in the result list
    QStringList keywords;
    bool isPage() const { return anchor.isEmpty(); }
};

struct SettingsHit {
    SettingsEntry entry;
    QString pageLabel;
    int score = 0;
};

class ISettingsSearch {
public:
    virtual ~ISettingsSearch() = default;
    // Best matches first; an empty query finds nothing.
    virtual QList<SettingsHit> search(const QString &query, int limit = 12) const = 0;
};

// Static catalog of the Settings pages and their options, plus entries that come
// from elsewhere at run time (providers, subscription services, installed skills),
// read through source functions on every search so they are never stale.
class SettingsIndex final : public ISettingsSearch {
public:
    using Source = std::function<QList<SettingsEntry>()>;

    SettingsIndex();

    void addSource(Source source);
    QList<SettingsHit> search(const QString &query, int limit = 12) const override;

    // Label of a page id ("" when unknown).
    QString pageLabel(const QString &page) const;

    // The built-in pages and options (no run-time entries).
    static QList<SettingsEntry> staticEntries();
    // Every provider of the catalog: model providers on "providers", search on "search".
    static QList<SettingsEntry> providerEntries();

private:
    QList<SettingsEntry> m_static;
    QList<Source> m_sources;
};

} // namespace skyrix
