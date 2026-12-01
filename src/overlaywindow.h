// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "chartpainter.h"
#include "composition.h"
#include "inputmethodfocus.h"
#include "key.h"
#include "keyhighlights.h"
#include "practicestats.h"
#include "schemelibrary.h"
#include "settings.h"
#include "typingtracker.h"
#include "visibilitymachine.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

#include <memory>

class InputMethodWatcher;
class KeyboardMonitor;
class WindowPlacement;

/// The floating chart. It owns the parts and connects them; each part does
/// one job:
///
///  - KeyboardMonitor and InputMethodWatcher report what happens outside
///  - TypingTracker and Composition follow what is being typed
///  - VisibilityMachine decides when the chart is on screen
///  - WindowPlacement puts it there, ChartPainter draws it
///
/// What is left here is passing events on, and presentation: fading in and
/// out, letting clicks through, and turning the current state into a
/// picture.
class OverlayWindow : public QWidget
{
    Q_OBJECT
public:
    explicit OverlayWindow(const SchemeLibrary &schemes, QWidget *parent = nullptr);
    ~OverlayWindow() override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    qint64 now() const { return m_clock.elapsed(); }

    void onKey(const Key &key, bool pressed);
    void chooseScheme();
    void applySize();
    void applySettings();

    /// Whether Shuangpin is on where the typing goes, not in the chart.
    bool shuangpinActive();
    /// Brings the state machine up to date with the world and the clock.
    void sync();
    void showState(VisibilityMachine::State state);
    void fadeTo(qreal target);
    void setClickThrough(bool on);

    ChartState chartState() const;

    QElapsedTimer m_clock;
    Settings m_settings;
    SchemeLibrary m_schemes;
    Composition m_composition;
    TypingTracker m_tracker;
    PracticeStats m_stats;
    KeyHighlights m_highlights;
    VisibilityMachine m_visibility;
    InputMethodFocus m_focus;
    KeyboardMonitor *m_keyboard = nullptr;
    InputMethodWatcher *m_inputMethod = nullptr;
    std::unique_ptr<WindowPlacement> m_placement;
    ChartTheme m_theme;

    qreal m_visible = 1.0; // 0 hidden .. 1 shown, animated
    QVariantAnimation m_fade;
    QTimer m_syncTimer;
    int m_wheelDelta = 0;  // scrolled but not yet a whole step
    QPoint m_lastPointer;  // where the pointer was last seen on the chart
};
