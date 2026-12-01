// SPDX-License-Identifier: GPL-3.0-or-later
#include "inputmethodfocus.h"

#include <QTest>

class TestInputMethodFocus : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void followsTheInputMethod()
    {
        InputMethodFocus focus;
        QVERIFY(focus.isShuangpinActive());
        focus.report(false, false, 0);
        QVERIFY(!focus.isShuangpinActive());
        focus.report(true, false, 1);
        QVERIFY(focus.isShuangpinActive());
    }

    void ignoresAnswersAboutTheChart()
    {
        InputMethodFocus focus;
        focus.report(true, false, 0);
        focus.report(false, true, 100); // the chart has the keyboard
        QVERIFY(focus.isShuangpinActive());
    }

    void ignoresAnswersJustAfterAClick()
    {
        InputMethodFocus focus;
        focus.report(true, false, 0);
        focus.chartPressed(1000);
        // The focus may have moved before anyone noticed.
        focus.report(false, false, 1000 + InputMethodFocus::settleMs - 1);
        QVERIFY(focus.isShuangpinActive());
        focus.report(false, false, 1000 + InputMethodFocus::settleMs);
        QVERIFY(!focus.isShuangpinActive());
    }
};

QTEST_GUILESS_MAIN(TestInputMethodFocus)
#include "test_inputmethodfocus.moc"
