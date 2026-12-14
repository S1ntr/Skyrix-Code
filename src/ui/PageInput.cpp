#include "ui/PageInput.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPointer>
#include <QQuickWindow>

namespace skyrix::qml {

namespace {

// Names a model is likely to use for keys, as Qt spells them.
QString qtKeyName(const QString &part)
{
    static const QHash<QString, QString> names{
        {"arrowup", "Up"},       {"arrowdown", "Down"},  {"arrowleft", "Left"},
        {"arrowright", "Right"}, {"enter", "Return"},    {"return", "Return"},
        {"esc", "Escape"},       {"escape", "Escape"},   {"cmd", "Meta"},
        {"command", "Meta"},     {"control", "Ctrl"},    {"option", "Alt"},
        {"pageup", "PgUp"},      {"pagedown", "PgDown"}, {"del", "Delete"},
        {"spacebar", "Space"},   {"space", "Space"},     {"backspace", "Backspace"},
        {"tab", "Tab"},          {"home", "Home"},       {"end", "End"},
        {"meta", "Meta"},        {"ctrl", "Ctrl"},       {"alt", "Alt"},
        {"shift", "Shift"},      {"insert", "Ins"},      {"delete", "Delete"}};
    const QString low = part.trimmed().toLower();
    return names.value(low, part.trimmed());
}

QString textOf(int key, Qt::KeyboardModifiers mods, const QString &typed)
{
    if (mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return {};
    if (!typed.isEmpty())
        return (mods & Qt::ShiftModifier) ? typed.toUpper() : typed;
    if (key == Qt::Key_Return || key == Qt::Key_Enter)
        return QStringLiteral("\r");
    if (key == Qt::Key_Tab)
        return QStringLiteral("\t");
    if (key == Qt::Key_Space)
        return QStringLiteral(" ");
    if (key == Qt::Key_Backspace)
        return QStringLiteral("\b");
    return {};
}

// The item of a WebEngineView that takes its input (Chromium's widget host): events sent to
// it reach the page even while the view is covered, disabled or off screen, and never land in
// another part of the app the way events sent to the window at a point would.
QQuickItem *inputItem(QQuickItem *view)
{
    // A page that is not on screen (another session's browser, a closed panel) is hidden for
    // Chromium, which drops pointer presses and keys sent to it: no real input then.
    if (!view || !view->isVisible() || !view->window() || !view->window()->isVisible())
        return nullptr;
    const QList<QQuickItem *> children = view->childItems();
    for (QQuickItem *c : children)
        if (QByteArray(c->metaObject()->className()).contains("RenderWidgetHostViewQtDelegate"))
            return c;
    for (QQuickItem *c : children)
        if (QQuickItem *deeper = inputItem(c); deeper && deeper != c)
            return deeper;
    return nullptr;
}

// A text field of the app the user had the keyboard in (the composer, …) gets it back once
// the page has the events: the agent's work must not take the user's typing.
class FocusKeeper {
public:
    explicit FocusKeeper(QQuickItem *view)
        : m_view(view),
          m_before(view && view->window() ? view->window()->activeFocusItem() : nullptr)
    {
    }
    ~FocusKeeper()
    {
        if (!m_before || !m_view || m_before == m_view ||
            !(m_before->flags() & QQuickItem::ItemAcceptsInputMethod))
            return;
        for (QQuickItem *p = m_before; p; p = p->parentItem())
            if (p == m_view)
                return; // it was in the page already
        m_before->forceActiveFocus();
    }

private:
    QPointer<QQuickItem> m_view;
    QPointer<QQuickItem> m_before;
};

void sendMouse(QQuickItem *target, QQuickItem *view, QEvent::Type type, QPointF viewPos,
               Qt::MouseButton button, Qt::MouseButtons buttons)
{
    QQuickWindow *w = view->window();
    const QPointF scene = view->mapToScene(viewPos);
    const QPointF global = w ? w->mapToGlobal(scene) : scene;
    const QPointF local = target->mapFromItem(view, viewPos);
    QMouseEvent e(type, local, scene, global, button, buttons, Qt::NoModifier);
    QElapsedTimer now;
    now.start();
    e.setTimestamp(quint64(now.msecsSinceReference()));
    QCoreApplication::sendEvent(target, &e);
}

} // namespace

bool PageInput::ready(QQuickItem *view) const { return inputItem(view) != nullptr; }

int PageInput::press(QQuickItem *view, const QString &keys)
{
    QStringList parts;
    if (keys.size() == 1) {
        parts << keys; // "+", "-", "ý": the key itself
    } else {
        parts = keys.split(QLatin1Char('+'));
        if (keys.endsWith(QLatin1String("++"))) // Ctrl++
            parts = keys.left(keys.size() - 1).split(QLatin1Char('+'), Qt::SkipEmptyParts) << "+";
    }
    // The last part is the key, the others are modifiers.
    Qt::KeyboardModifiers mods;
    for (int i = 0; i + 1 < parts.size(); ++i) {
        const QString m = qtKeyName(parts[i]).toLower();
        if (m == QLatin1String("ctrl"))
            mods |= Qt::ControlModifier;
        else if (m == QLatin1String("shift"))
            mods |= Qt::ShiftModifier;
        else if (m == QLatin1String("alt"))
            mods |= Qt::AltModifier;
        else if (m == QLatin1String("meta"))
            mods |= Qt::MetaModifier;
        else
            return -1;
    }
    const QString last = parts.isEmpty() ? QString() : parts.last();
    int key = Qt::Key_unknown;
    QString typed; // a character key: the text it types
    if (last.size() == 1) {
        const QChar c = last.at(0);
        typed = c.isUpper() ? QString(c.toLower()) : QString(c);
        if (c.isUpper() && parts.size() == 1)
            mods |= Qt::ShiftModifier; // "A" alone types a capital; "Ctrl+A" means the A key
        key = c.toUpper().unicode();
    } else {
        const QKeySequence seq(qtKeyName(last));
        if (seq.isEmpty() || seq[0].key() == Qt::Key_unknown)
            return -1;
        key = seq[0].key();
    }
    QQuickItem *target = inputItem(view);
    if (!target)
        return 0;
    FocusKeeper keep(view);
    view->forceActiveFocus();
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent e(type, key, mods, textOf(key, mods, typed));
        QCoreApplication::sendEvent(target, &e);
    }
    return 1;
}

bool PageInput::hover(QQuickItem *view, qreal x, qreal y)
{
    QQuickItem *target = inputItem(view);
    if (!target)
        return false;
    sendMouse(target, view, QEvent::MouseMove, QPointF(x, y), Qt::NoButton, Qt::NoButton);
    return true;
}

bool PageInput::click(QQuickItem *view, qreal x, qreal y)
{
    QQuickItem *target = inputItem(view);
    if (!target)
        return false;
    FocusKeeper keep(view);
    const QPointF p(x, y);
    sendMouse(target, view, QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton);
    sendMouse(target, view, QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
    sendMouse(target, view, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
    return true;
}

} // namespace skyrix::qml
