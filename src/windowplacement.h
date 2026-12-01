// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include <memory>

class QEvent;
class QWidget;
class Settings;

/// How the overlay is put on the screen and moved around. Which
/// implementation is used depends on what the display server offers.
///
/// Both kinds see the same pointer events and keep one promise: isMoving()
/// is true from the moment a drag starts until it is over, and every change
/// is reported. A drag that can no longer finish normally is ended by
/// cancelDrag(), so it is never left hanging.
class WindowPlacement
{
public:
    using MovingChanged = std::function<void(bool moving)>;

    virtual ~WindowPlacement() = default;

    /// Picks the best placement for the widget. Call before it is shown.
    static std::unique_ptr<WindowPlacement> create(QWidget *widget, Settings *settings, MovingChanged movingChanged);

    /// A pointer event on the widget: press, move, release, enter or leave.
    virtual void pointerEvent(QEvent *event) = 0;
    /// Ends a drag that cannot finish normally: a menu opened, the chart
    /// is going away.
    virtual void cancelDrag() = 0;
    bool isMoving() const { return m_moving; }

    /// True while something else shows the chart, and the widget should
    /// draw nothing.
    virtual bool drawsElsewhere() const { return false; }

    /// The widget changed size; keep it where it belongs.
    virtual void sizeChanged() = 0;

protected:
    explicit WindowPlacement(MovingChanged movingChanged);
    void setMoving(bool moving);

private:
    MovingChanged m_movingChanged;
    bool m_moving = false;
};
