// SPDX-License-Identifier: GPL-3.0-or-later
#include "visibilitymachine.h"

VisibilityMachine::VisibilityMachine(QObject *parent)
    : QObject(parent)
{
}

void VisibilityMachine::setIdleLimit(int ms, qint64 now)
{
    m_idleLimitMs = ms;
    activity(now); // a new limit counts from now
    evaluate(now);
}

void VisibilityMachine::setOnlyWhenStuck(bool on, qint64 now)
{
    m_onlyWhenStuck = on;
    activity(now);
    evaluate(now);
}

void VisibilityMachine::setKeyboardAvailable(bool available, qint64 now)
{
    m_keyboardAvailable = available;
    evaluate(now);
}

void VisibilityMachine::setShuangpinActive(bool active, qint64 now)
{
    m_shuangpinActive = active;
    evaluate(now);
}

void VisibilityMachine::setPending(bool pending, qint64 now)
{
    m_pending = pending;
    if (!pending)
        m_stuckAt = -1;
    evaluate(now);
}

void VisibilityMachine::keyPressed(bool typed, qint64 now)
{
    activity(now);
    m_stuckAt = typed && m_pending ? now + VisibilityPolicy::stuckDelayMs : -1;
    if (typed && VisibilityPolicy::showOnKey(facts(now)))
        setState(State::Shown);
    evaluate(now);
}

void VisibilityMachine::tick(qint64 now)
{
    evaluate(now);
}

void VisibilityMachine::pointerMoved(qint64 now)
{
    if (m_state == State::Hidden)
        return;
    activity(now);
    evaluate(now);
}

void VisibilityMachine::pointerPressed(qint64 now)
{
    if (m_state == State::Hidden)
        return;
    // Caught while fading out: it comes back.
    activity(now);
    setState(State::Shown);
}

void VisibilityMachine::setHeld(Hold hold, bool held, qint64 now)
{
    const int bit = int(hold);
    if (held) {
        if (m_state == State::Hidden)
            return;
        m_holds |= bit;
    } else {
        if (!(m_holds & bit))
            return;
        m_holds &= ~bit;
        activity(now); // let go just now: the idle time starts here
    }
    evaluate(now);
}

void VisibilityMachine::fadeOutFinished()
{
    if (m_state != State::FadingOut)
        return;
    m_holds = 0; // nothing can point at a hidden chart
    setState(State::Hidden);
}

VisibilityPolicy::Facts VisibilityMachine::facts(qint64 now) const
{
    VisibilityPolicy::Facts facts;
    facts.shown = m_state != State::Hidden;
    facts.keyboardAvailable = m_keyboardAvailable;
    facts.shuangpinActive = m_shuangpinActive;
    facts.pending = m_pending;
    facts.held = m_holds != 0;
    facts.onlyWhenStuck = m_onlyWhenStuck;
    facts.idleMs = now - m_lastActivity;
    facts.idleLimitMs = m_idleLimitMs;
    return facts;
}

void VisibilityMachine::activity(qint64 now)
{
    m_lastActivity = now;
}

void VisibilityMachine::evaluate(qint64 now)
{
    // In "only when stuck" mode, hesitating after an initial brings it back.
    if (m_stuckAt >= 0 && now >= m_stuckAt) {
        m_stuckAt = -1;
        if (m_onlyWhenStuck && m_pending && m_shuangpinActive) {
            setState(State::Shown);
            return;
        }
    }
    const bool show = VisibilityPolicy::shouldBeShown(facts(now));
    switch (m_state) {
    case State::Hidden:
        if (show) // without a keyboard, the input method alone decides
            setState(State::Shown);
        break;
    case State::Shown:
    case State::FadingOut:
        setState(show ? State::Shown : State::FadingOut);
        break;
    }
}

void VisibilityMachine::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    Q_EMIT stateChanged(state);
}
