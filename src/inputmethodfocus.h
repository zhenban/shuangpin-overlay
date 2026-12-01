// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QtTypes>

/// Whether Shuangpin is active in the window being typed in.
///
/// The input method reports on whichever window has the keyboard. A click
/// on the chart can give it the keyboard for a moment, and then the answer
/// is about the chart, not about where the typing goes. Answers given while
/// the chart has the keyboard, or just after it was clicked (the focus
/// change may not have been seen yet), are set aside.
class InputMethodFocus
{
public:
    /// How long after a click answers are not trusted.
    static constexpr int settleMs = 1000;

    /// An answer from the input method. @p chartFocused: one of our own
    /// windows has the keyboard. @p now is any monotonic clock.
    void report(bool active, bool chartFocused, qint64 now)
    {
        if (chartFocused || (m_pressedAt >= 0 && now - m_pressedAt < settleMs))
            return;
        m_active = active;
    }
    void chartPressed(qint64 now) { m_pressedAt = now; }

    bool isShuangpinActive() const { return m_active; }

private:
    bool m_active = true;
    qint64 m_pressedAt = -1;
};
