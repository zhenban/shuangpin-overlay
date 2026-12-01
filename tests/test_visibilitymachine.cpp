// SPDX-License-Identifier: GPL-3.0-or-later
#include "visibilitymachine.h"

#include <QSignalSpy>
#include <QTest>

#include <memory>

using State = VisibilityMachine::State;
using Hold = VisibilityMachine::Hold;

class TestVisibilityMachine : public QObject
{
    Q_OBJECT

    static constexpr int kLimit = 10000;

    /// Runs the clock past the idle limit and lets the fade finish.
    static void hide(VisibilityMachine &machine, qint64 &now)
    {
        now += kLimit + 1;
        machine.tick(now);
        QCOMPARE(machine.state(), State::FadingOut);
        machine.fadeOutFinished();
        QCOMPARE(machine.state(), State::Hidden);
    }

    /// The composition changes first, then the key is reported, as in the
    /// window.
    static void type(VisibilityMachine &machine, bool pendingAfter, qint64 now)
    {
        machine.setPending(pendingAfter, now);
        machine.keyPressed(true, now);
    }

private Q_SLOTS:
    void init()
    {
        m_owner = std::make_unique<VisibilityMachine>();
        m_owner->setIdleLimit(kLimit, 0);
    }

    void fadesOutWhenIdleAndComesBackOnTyping()
    {
        qint64 now = 0;
        m_owner->tick(kLimit - 1);
        QCOMPARE(m_owner->state(), State::Shown);
        hide(*m_owner, now);

        m_owner->keyPressed(false, ++now); // Space, say: not a scheme key
        QCOMPARE(m_owner->state(), State::Hidden);
        type(*m_owner, true, ++now);
        QCOMPARE(m_owner->state(), State::Shown);
    }

    void caughtWhileFadingOutItComesBack()
    {
        m_owner->tick(kLimit + 1);
        QCOMPARE(m_owner->state(), State::FadingOut);
        m_owner->pointerPressed(kLimit + 100);
        QCOMPARE(m_owner->state(), State::Shown);
        m_owner->tick(kLimit + 100 + kLimit - 1); // the idle time starts again
        QCOMPARE(m_owner->state(), State::Shown);
    }

    void aHiddenChartCannotBeTouched()
    {
        qint64 now = 0;
        hide(*m_owner, now);
        m_owner->pointerPressed(++now);
        m_owner->pointerMoved(++now);
        m_owner->setHeld(Hold::Hover, true, ++now);
        QCOMPARE(m_owner->state(), State::Hidden);
    }

    void staysWhileHeldAndCountsIdleFromTheRelease()
    {
        m_owner->setHeld(Hold::Drag, true, 1000);
        m_owner->tick(600000);
        QCOMPARE(m_owner->state(), State::Shown);

        m_owner->setHeld(Hold::Drag, false, 600000);
        m_owner->tick(600000 + kLimit - 1);
        QCOMPARE(m_owner->state(), State::Shown);
        m_owner->tick(600000 + kLimit + 1);
        QCOMPARE(m_owner->state(), State::FadingOut);
    }

    void holdsAreIndependent()
    {
        m_owner->setHeld(Hold::Menu, true, 0);
        m_owner->setHeld(Hold::Hover, true, 0);
        m_owner->setHeld(Hold::Hover, false, 0);
        m_owner->tick(600000);
        QCOMPARE(m_owner->state(), State::Shown); // the menu is still open
        m_owner->setHeld(Hold::Menu, false, 600000);
        m_owner->tick(600000 + kLimit + 1);
        QCOMPARE(m_owner->state(), State::FadingOut);
    }

    void holdsEndWithTheChart()
    {
        qint64 now = 0;
        m_owner->setHeld(Hold::Hover, true, now); // left without a Leave
        m_owner->setHeld(Hold::Hover, false, now);
        m_owner->setHeld(Hold::Hover, true, now);
        m_owner->setShuangpinActive(false, now);
        QCOMPARE(m_owner->state(), State::Shown); // held
        m_owner->setHeld(Hold::Hover, false, now);
        QCOMPARE(m_owner->state(), State::FadingOut);
        m_owner->setShuangpinActive(true, now);
        hide(*m_owner, now);
        type(*m_owner, false, ++now);
        QCOMPARE(m_owner->state(), State::Shown);
        hide(*m_owner, now); // no hold left over from before
    }

    void leavingShuangpinHides()
    {
        m_owner->setShuangpinActive(false, 100);
        QCOMPARE(m_owner->state(), State::FadingOut);
        m_owner->fadeOutFinished();
        type(*m_owner, true, 200); // not tracked: the tracker sees no Shuangpin
        m_owner->setShuangpinActive(false, 200);
        m_owner->keyPressed(false, 200);
        QCOMPARE(m_owner->state(), State::Hidden);
    }

    void neverMeansNever()
    {
        m_owner->setIdleLimit(0, 0);
        m_owner->setPending(true, 0);
        m_owner->tick(3600000);
        QCOMPARE(m_owner->state(), State::Shown);
        m_owner->setPending(false, 3600000);
        m_owner->tick(7200000);
        QCOMPARE(m_owner->state(), State::Shown);
    }

    void halfASyllableWaitsLonger()
    {
        type(*m_owner, true, 0);
        m_owner->tick(59000);
        QCOMPARE(m_owner->state(), State::Shown);
        m_owner->tick(61000);
        QCOMPARE(m_owner->state(), State::FadingOut);
    }

    void onlyWhenStuck()
    {
        m_owner->setOnlyWhenStuck(true, 0);
        m_owner->tick(2000); // lingers 1.5 s, then goes
        QCOMPARE(m_owner->state(), State::FadingOut);
        m_owner->fadeOutFinished();

        type(*m_owner, true, 3000); // an initial: not shown yet
        QCOMPARE(m_owner->state(), State::Hidden);
        m_owner->tick(3000 + VisibilityPolicy::stuckDelayMs - 1);
        QCOMPARE(m_owner->state(), State::Hidden);
        m_owner->tick(3000 + VisibilityPolicy::stuckDelayMs);
        QCOMPARE(m_owner->state(), State::Shown); // hesitated: there it is

        type(*m_owner, false, 5000); // the final: lingers, then goes
        m_owner->tick(6400);
        QCOMPARE(m_owner->state(), State::Shown);
        m_owner->tick(6600);
        QCOMPARE(m_owner->state(), State::FadingOut);
        m_owner->fadeOutFinished();

        type(*m_owner, true, 7000); // fluent typing never shows it
        type(*m_owner, false, 7300);
        m_owner->tick(9000);
        QCOMPARE(m_owner->state(), State::Hidden);
    }

    void withoutAKeyboardTheInputMethodDecides()
    {
        m_owner->setKeyboardAvailable(false, 0);
        m_owner->tick(3600000);
        QCOMPARE(m_owner->state(), State::Shown);
        m_owner->setShuangpinActive(false, 3600000);
        QCOMPARE(m_owner->state(), State::FadingOut);
        m_owner->fadeOutFinished();
        m_owner->setShuangpinActive(true, 3600001);
        QCOMPARE(m_owner->state(), State::Shown);
    }

    void reportsEachChangeOnce()
    {
        QSignalSpy spy(m_owner.get(), &VisibilityMachine::stateChanged);
        m_owner->tick(kLimit + 1);
        m_owner->tick(kLimit + 2);
        m_owner->fadeOutFinished();
        m_owner->fadeOutFinished();
        QCOMPARE(spy.count(), 2);
        QCOMPARE(spy.at(0).at(0).value<State>(), State::FadingOut);
        QCOMPARE(spy.at(1).at(0).value<State>(), State::Hidden);
    }

private:
    std::unique_ptr<VisibilityMachine> m_owner; // a fresh one for each test
};

QTEST_GUILESS_MAIN(TestVisibilityMachine)
#include "test_visibilitymachine.moc"
