#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

namespace skyrix {

// Releases of Skyrix Code on GitHub (the repository's Releases), for Settings → Updates.
// Stable releases are plain versions ("v0.2.0"); betas are GitHub pre-releases with a
// pre-release suffix ("v0.3.0-beta.1").
struct ReleaseAsset {
    QString name;
    QString url; // browser_download_url
    qint64 size = 0;
};

struct Release {
    QString tag;     // "v0.3.0-beta.1"
    QString version; // "0.3.0-beta.1"
    QString name;    // the release title
    QString notes;   // Markdown: what is new
    QDateTime published;
    bool prerelease = false;
    QString page; // html_url
    QList<ReleaseAsset> assets;
};

namespace updates {

constexpr const char *kRepository = "S1ntr/Skyrix-Code";

// The GitHub API's /releases answer, newest first; drafts left out.
QList<Release> parse(const QByteArray &json);
// Semantic versions with an optional "v" and pre-release part:
// 0.2.0 < 0.3.0-beta.1 < 0.3.0-beta.2 < 0.3.0-rc.1 < 0.3.0. <0, 0, >0 like strcmp.
int compare(const QString &a, const QString &b);
// The newest release for a channel ("stable": no pre-releases, "beta": both) that is newer
// than `current`; nullptr when there is none.
const Release *newest(const QList<Release> &all, const QString &channel, const QString &current);
// The installer of this platform: Windows .exe (setup), macOS .dmg, Linux .AppImage.
// os: "windows" | "macos" | "linux" (defaults to the running one).
ReleaseAsset assetFor(const Release &r, QString os = {});

} // namespace updates

} // namespace skyrix
