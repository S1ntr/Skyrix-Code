#include "ui/DevServerProbe.h"

#include <QPointer>

namespace skyrix::qml {

DevServerProbe::DevServerProbe(QObject *parent) : QObject(parent) {}

void DevServerProbe::detect(const QString &projectRoot)
{
    const int generation = ++m_generation;
    m_busy = true;
    emit busyChanged();
    QPointer<DevServerProbe> self(this);
    m_detector.detect(projectRoot, [self, generation](const QString &url, const QString &reason) {
        if (!self || generation != self->m_generation)
            return; // a newer search replaced this one
        self->m_busy = false;
        emit self->busyChanged();
        if (url.isEmpty())
            emit self->notFound();
        else
            emit self->found(url, reason);
    });
}

} // namespace skyrix::qml
