#include "ui/DevInput.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineF>
#include <QMouseEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <qpa/qwindowsysteminterface.h>

#include <memory>

#include "app/SessionManager.h"
#include "tools/BrowserTools.h"
#include "ui/QmlSingletons.h"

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
    // Responsiveness while the script runs: a 4 ms timer that arrives late means the UI
    // thread was busy (layout, highlighting, …). The worst stall is printed at the end and
    // at each `stalls` step (which starts a new measurement).
    struct Stalls {
        QElapsedTimer since;
        qint64 worst = 0, total = 0;
        int over50 = 0;
    };
    auto stalls = std::make_shared<Stalls>();
    const auto report = [stalls](const char *label) {
        fprintf(stderr, "%s: worst stall %lld ms, %d over 50 ms, %lld ms stalled in total\n", label,
                stalls->worst, stalls->over50, stalls->total);
        fflush(stderr);
        *stalls = {};
        stalls->since.start();
    };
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
        } else if (verb == QLatin1String("mclick")) { // the wheel button
            click(a, Qt::MiddleButton);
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
            // Like a real mouse: a move every ~4 px at 60 Hz.
            const int n = std::max(10, int(QLineF(a, b).length() / 4));
            for (int i = 1; i <= n; ++i)
                add(
                    [=] {
                        sendMouse(w, QEvent::MouseMove, a + (b - a) * (double(i) / n), Qt::NoButton,
                                  Qt::LeftButton);
                    },
                    16);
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
        } else if (verb == QLatin1String("probe")) {
            // Prints the items under a point (topmost first) with their window geometry:
            // finds thin targets such as the 1px SplitView handles.
            add([=] {
                std::function<void(QQuickItem *, int)> walk = [&](QQuickItem *item, int depth) {
                    const QList<QQuickItem *> kids = item->childItems();
                    for (auto it = kids.crbegin(); it != kids.crend(); ++it) {
                        QQuickItem *c = *it;
                        if (!c->isVisible() || c->width() <= 0 || c->height() <= 0)
                            continue;
                        const QRectF r = c->mapRectToScene(QRectF(0, 0, c->width(), c->height()));
                        if (!r.contains(a))
                            continue;
                        fprintf(stderr, "probe %*s%s '%s' %g,%g %gx%g\n", depth * 2, "",
                                c->metaObject()->className(), qPrintable(c->objectName()), r.x(),
                                r.y(), r.width(), r.height());
                        walk(c, depth + 1);
                    }
                };
                fprintf(stderr, "probe at %g,%g\n", a.x(), a.y());
                walk(w->contentItem(), 0);
            });
        } else if (verb == QLatin1String("centered")) {
            // Checks that every row of a list view (by objectName) is centred in it, at any
            // width and after any relayout: a row off centre is a warning, so the run fails.
            const QString name = rest;
            add([w, name] {
                std::function<QQuickItem *(QQuickItem *)> find = [&](QQuickItem *item) {
                    if (item->objectName() == name)
                        return item;
                    for (QQuickItem *c : item->childItems())
                        if (QQuickItem *hit = find(c))
                            return hit;
                    return static_cast<QQuickItem *>(nullptr);
                };
                QQuickItem *view = find(w->contentItem());
                auto *content =
                    view ? view->property("contentItem").value<QQuickItem *>() : nullptr;
                if (!content) {
                    qWarning("--input: centered: no list view '%s'", qPrintable(name));
                    return;
                }
                const qreal mid = view->width() / 2;
                int rows = 0;
                int off = 0;
                for (QQuickItem *row : content->childItems()) {
                    if (!row->isVisible() || row->height() <= 0)
                        continue;
                    for (QQuickItem *c : row->childItems()) {
                        if (!c->isVisible() || c->width() <= 0 ||
                            !QByteArray(c->metaObject()->className()).contains("Loader"))
                            continue;
                        ++rows;
                        const QRectF r =
                            c->mapRectToItem(view, QRectF(0, 0, c->width(), c->height()));
                        if (std::abs(r.center().x() - mid) > 1.5) {
                            ++off;
                            qWarning("--input: centered: row at y %g is off centre (x %g, width %g,"
                                     " view %g)",
                                     r.y(), r.x(), r.width(), view->width());
                        }
                    }
                }
                fprintf(stderr, "centered %s: %d row(s), %d off centre\n", qPrintable(name), rows,
                        off);
                if (rows == 0)
                    qWarning("--input: centered: '%s' shows no rows", qPrintable(name));
            });
        } else if (verb == QLatin1String("release")) { // release x,y [ms to wait after it]
            const int after = rest.section(QLatin1Char(' '), 1, 1).toInt();
            add([=] { sendMouse(w, QEvent::MouseButtonRelease, a, Qt::LeftButton, Qt::NoButton); },
                after > 0 ? after : 250);
        } else if (verb == QLatin1String("session")) { // switches to a session by its id
            add([rest] { qml::SessionsSingleton::instance->openSession(rest); }, 400);
        } else if (verb == QLatin1String("tool")) {
            // tool <browser tool> <json input>: runs it as the current session's agent would
            // and prints the answer (the agent's browser tools, checked end to end).
            const QString name = rest.section(QLatin1Char(' '), 0, 0);
            const QJsonObject input =
                QJsonDocument::fromJson(rest.section(QLatin1Char(' '), 1).toUtf8()).object();
            add([name, input] {
                auto *sessions = qml::SessionsSingleton::instance;
                static auto tools = BrowserTool::all([] {
                    return static_cast<IBrowser *>(qml::SessionsSingleton::instance->browser());
                });
                ITool *tool = nullptr;
                for (auto &t : tools)
                    if (t->name() == name)
                        tool = t.get();
                if (!tool) {
                    qWarning("--input: tool: no browser tool '%s'", qPrintable(name));
                    return;
                }
                ToolContext ctx;
                ctx.sessionId = sessions->currentSessionId();
                ToolJob *job = tool->start(input, ctx, sessions);
                QObject::connect(job, &ToolJob::finished, [name, job](const ToolResult &r) {
                    job->deleteLater();
                    fprintf(stderr, "tool %s%s:\n%s\n-----\n", qPrintable(name),
                            r.isError ? " (error)" : "", qPrintable(r.content));
                });
            });
        } else if (verb == QLatin1String("command")) { // a command by its id ("voice.toggle")
            add([rest] { qml::CommandsSingleton::instance->trigger(rest); }, 400);
        } else if (verb == QLatin1String("stalls")) {
            const QByteArray label = rest.isEmpty() ? QByteArrayLiteral("stalls") : rest.toUtf8();
            add([report, label] { report(label.constData()); });
        } else if (verb == QLatin1String("wait")) {
            add([] {}, rest.toInt());
        } else {
            qWarning("--input: unknown step '%s'", qPrintable(l));
        }
    }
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
    done = [done, report, probe] {
        probe->stop();
        report("input");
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
