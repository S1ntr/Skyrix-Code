#include "ui/PageInput.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QQuickWindow>

namespace skyrix::qml {

namespace {

// Names a model is likely to use for keys, as Qt spells them.
QString qtKeyName(QString part)
{
    static const QHash<QString, QString> names{
        {"arrowup", "Up"},   {"arrowdown", "Down"},  {"arrowleft", "Left"}, {"arrowright", "Right"},
        {"enter", "Return"}, {"return", "Return"},   {"esc", "Escape"},     {"escape", "Escape"},
        {"cmd", "Meta"},     {"command", "Meta"},    {"control", "Ctrl"},   {"option", "Alt"},
        {"pageup", "PgUp"},  {"pagedown", "PgDown"}, {"del", "Delete"},     {"spacebar", "Space"},
        {" ", "Space"}};
    const QString low = part.trimmed().toLower();
    return names.value(low, part.trimmed());
}

QString textOf(int key, Qt::KeyboardModifiers mods)
{
    if (mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return {};
    if (key == Qt::Key_Return || key == Qt::Key_Enter)
        return QStringLiteral("\r");
    if (key == Qt::Key_Tab)
        return QStringLiteral("\t");
    if (key == Qt::Key_Space)
        return QStringLiteral(" ");
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        const QChar c(QLatin1Char(char('a' + (key - Qt::Key_A))));
        return (mods & Qt::ShiftModifier) ? QString(c.toUpper()) : QString(c);
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9 && !(mods & Qt::ShiftModifier))
        return QString(QLatin1Char(char('0' + (key - Qt::Key_0))));
    return {};
}

void sendMouse(QQuickWindow *w, QEvent::Type type, QPointF pos, Qt::MouseButton button,
               Qt::MouseButtons buttons)
{
    QMouseEvent e(type, pos, w->mapToGlobal(pos), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}

} // namespace

bool PageInput::press(QQuickItem *view, const QString &keys)
{
    if (!view || !view->window())
        return false;
    QStringList parts = keys.split(QLatin1Char('+'));
    if (keys.endsWith(QLatin1String("++")) || keys == QLatin1String("+")) // the + key itself
        parts = keys.left(keys.size() - 1).split(QLatin1Char('+'), Qt::SkipEmptyParts) << "+";
    for (QString &p : parts)
        p = qtKeyName(p);
    const QKeySequence seq(parts.join(QLatin1Char('+')));
    if (seq.isEmpty() || seq[0].key() == Qt::Key_unknown)
        return false;
    const int key = seq[0].key();
    const Qt::KeyboardModifiers mods = seq[0].keyboardModifiers();
    view->forceActiveFocus();
    QQuickWindow *w = view->window();
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent e(type, key, mods, textOf(key, mods));
        QCoreApplication::sendEvent(w, &e);
    }
    return true;
}

void PageInput::hover(QQuickItem *view, qreal x, qreal y)
{
    if (!view || !view->window())
        return;
    sendMouse(view->window(), QEvent::MouseMove, view->mapToScene(QPointF(x, y)), Qt::NoButton,
              Qt::NoButton);
}

void PageInput::click(QQuickItem *view, qreal x, qreal y)
{
    if (!view || !view->window())
        return;
    QQuickWindow *w = view->window();
    const QPointF p = view->mapToScene(QPointF(x, y));
    sendMouse(w, QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton);
    sendMouse(w, QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
    sendMouse(w, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
}

} // namespace skyrix::qml
