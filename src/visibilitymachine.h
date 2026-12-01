// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "visibilitypolicy.h"

#include <QObject>
#include <QtTypes>

/// Whether the chart is on screen, as a state machine.
///
///     Hidden ──key, or stuck──▶ Shown ──idle, or input method left──▶ FadingOut
///       ▲                        ▲                                       │
///       │                        └──────key, pointer, or held────────────┤
///       └─────────────────────────── fade finished ──────────────────────┘
///
/// Everything that matters comes in as an event, each with the time it
/// happened on any monotonic clock, and the only output is the state.
/// The window turns states into pictures: Shown fades in and takes clicks,
/// FadingOut fades out and still takes them, Hidden lets clicks through.
///
/// The rules for staying on screen are VisibilityPolicy's.
class VisibilityMachine : public QObject
{
    Q_OBJECT
public:
    enum class State { Shown, FadingOut, Hidden };
    Q_ENUM(State)

    /// Reasons to stay on screen whatever the rules say. They only count
    /// while the chart can be seen: a hidden chart cannot be pointed at.
    enum class Hold {
        Menu = 0x1,
        Drag = 0x2,
        Hover = 0x4, ///< the pointer moved over the chart
    };

    explicit VisibilityMachine(QObject *parent = nullptr);

    State state() const { return m_state; }

    // --- settings ---
    /// 0 means never hide for idleness.
    void setIdleLimit(int ms, qint64 now);
    void setOnlyWhenStuck(bool on, qint64 now);

    // --- what happens outside ---
    void setKeyboardAvailable(bool available, qint64 now);
    void setShuangpinActive(bool active, qint64 now);
    /// A half-typed syllable is waiting for its second key, or no longer.
    void setPending(bool pending, qint64 now);
    /// Any key but a modifier. @p typed: it went into the composition.
    void keyPressed(bool typed, qint64 now);
    /// Re-checks the rules; call regularly.
    void tick(qint64 now);

    // --- the chart itself ---
    void pointerMoved(qint64 now);
    void pointerPressed(qint64 now);
    void setHeld(Hold hold, bool held, qint64 now);
    /// The window has finished fading out.
    void fadeOutFinished();

Q_SIGNALS:
    void stateChanged(VisibilityMachine::State state);

private:
    VisibilityPolicy::Facts facts(qint64 now) const;
    void activity(qint64 now);
    void evaluate(qint64 now);
    void setState(State state);

    State m_state = State::Shown;
    int m_idleLimitMs = 0;
    bool m_onlyWhenStuck = false;
    bool m_keyboardAvailable = true;
    bool m_shuangpinActive = true;
    bool m_pending = false;
    int m_holds = 0;
    qint64 m_lastActivity = 0;
    qint64 m_stuckAt = -1; ///< when a pending syllable counts as stuck
};
