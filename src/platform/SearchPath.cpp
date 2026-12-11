#include "platform/SearchPath.h"

#include <QDir>
#include <QStringList>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace skyrix {

bool searchableDir(const QString &dir)
{
#ifdef Q_OS_WIN
    const QString trimmed = dir.trimmed();
    if (trimmed.isEmpty())
        return true;
    // Listing the folder goes through every link on the way, as a program looking for a file
    // there does.
    const std::wstring pattern =
        QDir::toNativeSeparators(QDir(trimmed).filePath(QStringLiteral("*"))).toStdWString();
    WIN32_FIND_DATAW data;
    const HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                      FindExSearchNameMatch, nullptr, 0);
    if (h != INVALID_HANDLE_VALUE) {
        FindClose(h);
        return true;
    }
    switch (GetLastError()) {
    case 448:  // ERROR_UNTRUSTED_MOUNT_POINT: a junction the OS will not follow
    case 1920: // ERROR_CANT_ACCESS_FILE: a link nothing can open
    case 1921: // ERROR_CANT_RESOLVE_FILENAME: links going round in a loop
    case 4392: // ERROR_INVALID_REPARSE_DATA
    case 123:  // ERROR_INVALID_NAME: not a path at all
        return false;
    default: // missing, no permission, a drive not ready: other programs cope with these
        return true;
    }
#else
    Q_UNUSED(dir)
    return true;
#endif
}

QString cleanSearchPath(const QString &path, const std::function<bool(const QString &)> &usable)
{
    QStringList kept;
    for (const QString &entry : path.split(QDir::listSeparator())) {
        QString dir = entry.trimmed();
        if (dir.size() >= 2 && dir.startsWith(QLatin1Char('"')) && dir.endsWith(QLatin1Char('"')))
            dir = dir.mid(1, dir.size() - 2);
        if (dir.isEmpty() || usable(dir))
            kept << entry;
    }
    return kept.join(QDir::listSeparator());
}

QStringList cleanProcessSearchPath()
{
    const QString before = qEnvironmentVariable("PATH");
    QStringList dropped;
    const QString after = cleanSearchPath(before, [&dropped](const QString &dir) {
        if (searchableDir(dir))
            return true;
        dropped << dir;
        return false;
    });
    if (after != before) {
#ifdef Q_OS_WIN
        // Wide on purpose: a folder name outside the ANSI code page must survive.
        _wputenv_s(L"PATH", after.toStdWString().c_str());
#else
        qputenv("PATH", after.toLocal8Bit());
#endif
    }
    return dropped;
}

} // namespace skyrix
