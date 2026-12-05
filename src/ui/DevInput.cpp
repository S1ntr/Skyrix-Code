#include "ui/DevInput.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QTimer>
#include <QWheelEvent>
#include <algorithm>
#include <cstdio>
#include <qpa/qwindowsysteminterface.h>

#include <memory>

namespace skyrix {

namespace {

struct Step {
    std::function<void()> run;
    int waitMs;
};

QElapsedTimer &clock()
{
    static QElapsedTimer t;
    if (!t.isValid())
        t.start();
    return t;
}

QPointF pointOf(const QString &text)
{
    const QStringList xy = text.split(QLatin1Char(','));
    return {xy.value(0).toDouble(), xy.value(1).toDouble()};
}

void sendMouse(QQuickWindow *w, QEvent::Type type, QPointF pos, Qt::MouseButton button,
               Qt::MouseButtons buttons)
{
    QMouseEvent e(type, pos, w->mapToGlobal(pos), button, buttons, Qt::NoModifier);
    e.setTimestamp(quint64(clock().elapsed())); // flickables and handlers read event times
    QCoreApplication::sendEvent(w, &e);
}

void sendKey(QQuickWindow *w, int key, Qt::KeyboardModifiers mods, const QString &text)
{
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent e(type, key, mods, text);
        e.setTimestamp(quint64(clock().elapsed()));
        QCoreApplication::sendEvent(w, &e);
    }
}

} // namespace

void runDevInput(QQuickWindow *w, const QString &script, std::function<void()> done)
{
    // The window is not active on screen (dev runs never take the user's focus); tell Qt it
    // has the focus so keys reach the focused item.
    QWindowSystemInterface::handleFocusWindowChanged(w, Qt::OtherFocusReason);
    QWindowSystemInterface::flushWindowSystemEvents();
    auto steps = std::make_shared<QList<Step>>();
    const auto add = [&steps](std::function<void()> f, int waitMs = 30) {
        steps->append({std::move(f), waitMs});
    };
    const auto click = [&add, w](QPointF p, Qt::MouseButton b) {
        add([=] { sendMouse(w, QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton); });
        add([=] { sendMouse(w, QEvent::MouseButtonPress, p, b, b); });
        add([=] { sendMouse(w, QEvent::MouseButtonRelease, p, b, Qt::NoButton); }, 250);
    };
    const QStringList lines = script.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const QString l = line.trimmed();
        const QString verb = l.section(QLatin1Char(' '), 0, 0);
        const QString rest = l.section(QLatin1Char(' '), 1);
        const QPointF a = pointOf(rest.section(QLatin1Char(' '), 0, 0));
        if (verb == QLatin1String("move")) {
            add([=] { sendMouse(w, QEvent::MouseMove, a, Qt::NoButton, Qt::NoButton); }, 250);
        } else if (verb == QLatin1String("click")) {
            click(a, Qt::LeftButton);
        } else if (verb == QLatin1String("rclick")) {
            click(a, Qt::RightButton);
        } else if (verb == QLatin1String("dclick")) {
            click(a, Qt::LeftButton);
            add([=] {
                sendMouse(w, QEvent::MouseButtonDblClick, a, Qt::LeftButton, Qt::LeftButton);
                sendMouse(w, QEvent::MouseButtonRelease, a, Qt::LeftButton, Qt::NoButton);
            });
        } else if (verb == QLatin1String("drag") || verb == QLatin1String("hold")) {
            const QPointF b = pointOf(rest.section(QLatin1Char(' '), 1, 1));
            add([=] { sendMouse(w, QEvent::MouseMove, a, Qt::NoButton, Qt::NoButton); });
            add([=] { sendMouse(w, QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton); });
            for (int i = 1; i <= 10; ++i)
                add([=] {
                    sendMouse(w, QEvent::MouseMove, a + (b - a) * (i / 10.0), Qt::NoButton,
                              Qt::LeftButton);
                });
            if (verb == QLatin1String("hold"))
                continue;
            add([=] { sendMouse(w, QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton); },
                250);
        } else if (verb == QLatin1String("wheel")) {
            const int delta = rest.section(QLatin1Char(' '), 1, 1).toInt();
            add([=] {
                QWheelEvent e(a, w->mapToGlobal(a), {}, {0, delta}, Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(w, &e);
            });
        } else if (verb == QLatin1String("type")) {
            for (const QChar c : rest)
                // Text only (no key code): plain letters must not trigger shortcuts.
                add([=] { sendKey(w, Qt::Key_unknown, Qt::NoModifier, QString(c)); }, 10);
        } else if (verb == QLatin1String("key")) {
            const QKeySequence seq(rest);
            if (!seq.isEmpty())
                add([=] { sendKey(w, seq[0].key(), seq[0].keyboardModifiers(), {}); }, 250);
        } else if (verb == QLatin1String("wait")) {
            add([] {}, rest.toInt());
        } else {
            qWarning("--input: unknown step '%s'", qPrintable(l));
        }
    }
    // Responsiveness while the script runs: a 4 ms timer that arrives late means the UI
    // thread was busy (layout, highlighting, …). The worst stall is printed at the end.
    struct Stalls {
        QElapsedTimer since;
        qint64 worst = 0, total = 0;
        int over50 = 0;
    };
    auto stalls = std::make_shared<Stalls>();
    auto *probe = new QTimer(w);
    probe->setTimerType(Qt::PreciseTimer);
    probe->setInterval(4);
    stalls->since.start();
    QObject::connect(probe, &QTimer::timeout, w, [stalls] {
        const qint64 late = stalls->since.restart() - 4;
        if (late > 8) {
            stalls->total += late;
            stalls->worst = std::max(stalls->worst, late);
            if (late > 50)
                ++stalls->over50;
        }
    });
    probe->start();
    done = [done, stalls, probe] {
        probe->stop();
        fprintf(stderr, "input: worst stall %lld ms, %d over 50 ms, %lld ms stalled in total\n",
                stalls->worst, stalls->over50, stalls->total);
        fflush(stderr);
        done();
    };
    auto next = std::make_shared<std::function<void(int)>>();
    *next = [steps, w, done = std::move(done), next](int i) {
        if (i >= steps->size()) {
            done();
            return;
        }
        steps->at(i).run();
        QTimer::singleShot(steps->at(i).waitMs, w, [next, i] { (*next)(i + 1); });
    };
    (*next)(0);
}

} // namespace skyrix
