#include "ui/DevInput.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QTimer>
#include <QWheelEvent>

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
