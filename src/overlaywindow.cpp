// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlaywindow.h"

#include "inputmethodwatcher.h"
#include "keyboardmonitor.h"
#include "overlaymenu.h"
#include "windowplacement.h"

#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QSignalBlocker>
#include <QWheelEvent>
#include <QWindow>

namespace {

constexpr int kFadeInMs = 120;
constexpr int kFadeOutMs = 300;
constexpr int kSyncMs = 250;
// One notch of a mouse wheel; touchpads send it in small pieces.
constexpr int kWheelStep = 120;

} // namespace

OverlayWindow::OverlayWindow(const SchemeLibrary &schemes, QWidget *parent)
    : QWidget(parent)
    , m_schemes(schemes)
    , m_tracker(&m_composition)
    , m_stats(PracticeStats::defaultFilePath())
{
    m_clock.start();
    setWindowTitle(QGuiApplication::applicationDisplayName());
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true); // hovering holds the chart
    m_theme = ChartTheme::fromPalette(palette());

    // The parts, before anything is connected, so that nothing can reach a
    // part that is not there yet.
    m_inputMethod = new InputMethodWatcher(m_settings.inputMethodNames(), this);
    m_keyboard = new KeyboardMonitor(this);
    chooseScheme(); // sets the size, which the placement needs
    m_placement = WindowPlacement::create(this, &m_settings, [this](bool moving) {
        m_visibility.setHeld(VisibilityMachine::Hold::Drag, moving, now());
    });

    connect(m_inputMethod, &InputMethodWatcher::activeChanged, this, &OverlayWindow::sync);
    connect(m_inputMethod, &InputMethodWatcher::fcitxProfileChanged, this, &OverlayWindow::chooseScheme);
    connect(m_keyboard, &KeyboardMonitor::keyEvent, this, &OverlayWindow::onKey);
    connect(m_keyboard, &KeyboardMonitor::availabilityChanged, this, &OverlayWindow::sync);

    connect(&m_composition, &Composition::changed, this, [this] {
        m_visibility.setPending(m_composition.isPending(), now());
        update();
    });
    connect(&m_composition, &Composition::finalTimed, &m_stats, &PracticeStats::addFinalTime);
    connect(&m_composition, &Composition::slipFound, &m_stats, &PracticeStats::addSlip);
    connect(&m_highlights, &KeyHighlights::changed, this, qOverload<>(&QWidget::update));

    m_fade.setEasingCurve(QEasingCurve::InOutCubic);
    connect(&m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_visible = value.toReal();
        update();
    });
    connect(&m_fade, &QVariantAnimation::finished, this, [this] {
        if (m_visible <= 0.0)
            m_visibility.fadeOutFinished();
    });
    connect(&m_visibility, &VisibilityMachine::stateChanged, this, &OverlayWindow::showState);

    applySettings();
    connect(&m_syncTimer, &QTimer::timeout, this, &OverlayWindow::sync);
    m_syncTimer.start(kSyncMs);
    sync();
}

OverlayWindow::~OverlayWindow() = default;

// --- scheme and settings ----------------------------------------------------

void OverlayWindow::chooseScheme()
{
    const QString wanted = m_settings.scheme();
    const Scheme *scheme = wanted.isEmpty() ? m_schemes.findByFcitxProfile(m_inputMethod->fcitxProfile())
                                            : m_schemes.find(wanted);
    if (!scheme)
        scheme = m_schemes.fallback();
    if (!scheme || scheme->id() == m_composition.scheme().id())
        return;

    m_composition.setScheme(*scheme);
    m_stats.setScheme(scheme->id());
    applySize();
    update();
}

void OverlayWindow::applySize()
{
    setFixedSize(ChartPainter::size(m_composition.scheme(), m_settings.scale()));
    if (m_placement) // not yet while the constructor picks the first scheme
        m_placement->sizeChanged();
}

void OverlayWindow::applySettings()
{
    m_visibility.setIdleLimit(m_settings.idleSeconds() * 1000, now());
    m_visibility.setOnlyWhenStuck(m_settings.onlyWhenStuck(), now());
}

// --- keyboard ---------------------------------------------------------------

void OverlayWindow::onKey(const Key &key, bool pressed)
{
    const bool character = key.kind == Key::Kind::Character;
    if (!pressed) {
        m_tracker.keyReleased(key);
        if (character)
            m_highlights.release(key.character); // even if the scheme changed meanwhile
        return;
    }

    const bool onChart = character && m_composition.scheme().isKey(key.character);
    bool active = shuangpinActive();
    if (!active && onChart) {
        // It may have been switched on a moment ago.
        m_focus.report(m_inputMethod->refresh(), QGuiApplication::focusWindow() != nullptr, now());
        active = m_focus.isShuangpinActive();
    }

    const bool typed = m_tracker.keyPressed(key, now(), active);
    if (onChart)
        m_highlights.press(key.character);

    if (key.kind == Key::Kind::Modifier || key.kind == Key::Kind::Ignored)
        return; // not typing
    m_visibility.setShuangpinActive(active, now());
    m_visibility.keyPressed(typed, now());
}

// --- showing and hiding -----------------------------------------------------

bool OverlayWindow::shuangpinActive()
{
    m_focus.report(m_inputMethod->isShuangpinActive(), QGuiApplication::focusWindow() != nullptr, now());
    return m_focus.isShuangpinActive();
}

void OverlayWindow::sync()
{
    const bool active = shuangpinActive();
    if (!active)
        m_tracker.inputMethodLeft();
    m_visibility.setKeyboardAvailable(m_keyboard->isAvailable(), now());
    m_visibility.setShuangpinActive(active, now());
    m_visibility.tick(now());
}

void OverlayWindow::showState(VisibilityMachine::State state)
{
    switch (state) {
    case VisibilityMachine::State::Shown:
        setClickThrough(false);
        fadeTo(1.0);
        break;
    case VisibilityMachine::State::FadingOut:
        fadeTo(0.0); // still takes clicks: it can be caught on its way out
        break;
    case VisibilityMachine::State::Hidden:
        m_placement->cancelDrag();
        // The input region, like the picture, takes effect when the surface
        // is next committed, so set it first and let the wiping repaint
        // carry both. Set afterwards, it would wait for the next picture,
        // and the hidden chart would go on catching clicks.
        setClickThrough(true);
        repaint();
        break;
    }
}

void OverlayWindow::fadeTo(qreal target)
{
    const qreal from = m_visible;
    m_fade.stop();
    {
        // A finished animation still sits at the end of its last run, and
        // re-evaluates there whenever a key value is replaced. Keep that
        // from reaching m_visible, or the fade would start at its end.
        const QSignalBlocker blocker(&m_fade);
        m_fade.setStartValue(from);
        m_fade.setEndValue(target);
        m_fade.setDuration(qMax(1, int((target > from ? kFadeInMs : kFadeOutMs) * qAbs(target - from))));
    }
    m_fade.start();
}

void OverlayWindow::setClickThrough(bool on)
{
    // The mask goes on the QWindow: a widget mask would also clip painting
    // and leave the old picture behind. With a one-pixel input region,
    // clicks reach whatever is underneath.
    if (QWindow *window = windowHandle())
        window->setMask(on ? QRegion(0, 0, 1, 1) : QRegion());
}

// --- painting ---------------------------------------------------------------

ChartState OverlayWindow::chartState() const
{
    ChartState state = ChartState::of(m_composition, m_settings.hintsEnabled());
    state.lit = m_highlights.strengths();
    return state;
}

void OverlayWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (m_visible <= 0.0 || (m_placement && m_placement->drawsElsewhere())) {
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        return;
    }
    // Draw opaque first, then blend the whole chart at once, so overlapping
    // shapes do not show through each other.
    const qreal ratio = devicePixelRatioF();
    QPixmap chart(size() * ratio);
    chart.setDevicePixelRatio(ratio);
    chart.fill(Qt::transparent);
    {
        QPainter chartPainter(&chart);
        ChartPainter::paint(chartPainter, m_composition.scheme(), chartState(), m_theme, m_settings.scale());
    }
    painter.setOpacity(m_settings.opacity() * m_visible);
    painter.drawPixmap(0, 0, chart);
}

void OverlayWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        m_theme = ChartTheme::fromPalette(palette());
        update();
    }
    QWidget::changeEvent(event);
}

// --- pointer ----------------------------------------------------------------

bool OverlayWindow::event(QEvent *event)
{
    using Hold = VisibilityMachine::Hold;
    switch (event->type()) {
    case QEvent::MouseButtonPress:
        m_focus.chartPressed(now());
        m_visibility.pointerPressed(now());
        m_placement->pointerEvent(event);
        return true;
    case QEvent::MouseMove: {
        // A chart that appears under a resting pointer is entered, and may
        // be sent a move to the same place; only real motion is hovering.
        const QPoint position = static_cast<QMouseEvent *>(event)->position().toPoint();
        if (position != m_lastPointer) {
            m_lastPointer = position;
            m_visibility.pointerMoved(now());
            m_visibility.setHeld(Hold::Hover, true, now());
        }
        m_placement->pointerEvent(event);
        return true;
    }
    case QEvent::MouseButtonRelease:
        m_visibility.pointerMoved(now());
        m_placement->pointerEvent(event);
        return true;
    case QEvent::Enter:
        m_lastPointer = static_cast<QEnterEvent *>(event)->position().toPoint();
        m_placement->pointerEvent(event);
        break;
    case QEvent::Leave:
        m_visibility.setHeld(Hold::Hover, false, now());
        m_placement->pointerEvent(event);
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void OverlayWindow::wheelEvent(QWheelEvent *event)
{
    // Horizontal scrolling and the end of a touchpad scroll come with no
    // vertical movement at all.
    const int delta = event->angleDelta().y();
    if (delta == 0)
        return;
    m_visibility.pointerMoved(now());
    m_wheelDelta += delta;
    const int steps = m_wheelDelta / kWheelStep;
    if (steps == 0)
        return;
    m_wheelDelta -= steps * kWheelStep;
    if (event->modifiers() & Qt::ControlModifier) {
        m_settings.stepScale(steps);
        applySize();
    } else {
        m_settings.stepOpacity(steps);
    }
    update();
}

void OverlayWindow::contextMenuEvent(QContextMenuEvent *event)
{
    using Hold = VisibilityMachine::Hold;
    m_placement->cancelDrag(); // the menu takes the button's release

    OverlayMenu::Context context;
    context.settings = &m_settings;
    context.stats = &m_stats;
    context.schemes = &m_schemes;
    context.currentScheme = &m_composition.scheme();
    context.keyboardAvailable = m_keyboard->isAvailable();
    context.canFollowFcitx = !m_inputMethod->fcitxProfile().isEmpty();

    OverlayMenu menu(context, this);
    connect(&menu, &OverlayMenu::schemeChoiceChanged, this, &OverlayWindow::chooseScheme);
    connect(&menu, &OverlayMenu::settingsChanged, this, [this] {
        applySettings();
        update();
    });

    m_visibility.setHeld(Hold::Menu, true, now());
    menu.exec(event->globalPos());
    m_visibility.setHeld(Hold::Menu, false, now());
}
