#pragma once

#include <QObject>
#include <QProcessEnvironment>
#include <QStringList>

#include <memory>

namespace skyrix {

// A pseudo terminal running one program: ConPTY on Windows, forkpty on Unix.
// Output arrives as raw bytes (VT sequences included) on the owner's thread.
class IPty : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~IPty() override = default;

    virtual bool start(const QString &program, const QStringList &arguments,
                       const QString &workingDirectory, const QProcessEnvironment &env, int columns,
                       int rows) = 0;
    virtual void write(const QByteArray &data) = 0;
    virtual void resize(int columns, int rows) = 0;
    // Ends the program and everything it started.
    virtual void kill() = 0;
    virtual bool running() const = 0;

    static std::unique_ptr<IPty> create(QObject *parent = nullptr);
    // The user's shell: %COMSPEC% / PowerShell on Windows, $SHELL elsewhere.
    static QString defaultShell();

signals:
    void output(const QByteArray &data);
    void finished(int exitCode);
};

} // namespace skyrix
