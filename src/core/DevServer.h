#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include <functional>

namespace skyrix {

// A port the project's dev server may listen on, and why we think so.
struct DevServerCandidate {
    int port = 0;
    QString reason;     // "package.json script", "Vite default", …
    bool guess = false; // a common port the project does not name: must serve a web page
};

class IDevServerDetector {
public:
    virtual ~IDevServerDetector() = default;
    // Finds the running dev server of the project: `done(url, reason)` once, on the
    // caller's thread; url empty when nothing answers.
    virtual void detect(const QString &projectRoot,
                        std::function<void(const QString &url, const QString &reason)> done) = 0;
};

// Reads the ports the project names (package.json scripts, vite.config, .env), then the
// defaults of the frameworks it uses, then common ones, and tries them all at once on
// 127.0.0.1 and ::1 (Vite on newer Node listens on IPv6 only). The first port in that
// order that accepts a connection wins.
class DevServerDetector : public QObject, public IDevServerDetector {
    Q_OBJECT
public:
    explicit DevServerDetector(QObject *parent = nullptr);

    void detect(const QString &projectRoot,
                std::function<void(const QString &url, const QString &reason)> done) override;

    // Ports to try, most likely first, without duplicates.
    static QList<DevServerCandidate> candidates(const QString &projectRoot);

    int timeoutMs = 600;
};

} // namespace skyrix
