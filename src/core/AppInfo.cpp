#include "core/AppInfo.h"

namespace skyrix {

QString AppInfo::name() { return QStringLiteral("Skyrix Code"); }
// SKYRIX_VERSION comes from CMake: the project version and its pre-release suffix.
#ifndef SKYRIX_VERSION
#define SKYRIX_VERSION "0.0.0"
#endif

QString AppInfo::version() { return QStringLiteral(SKYRIX_VERSION); }

} // namespace skyrix
