// SPDX-License-Identifier: GPL-3.0-or-later
#include "keyboardmonitor.h"

#include "keyboardlayout.h"

#include <QDir>
#include <QFileSystemWatcher>
#include <QSocketNotifier>

#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

const QString kInputDirectory = QStringLiteral("/dev/input");

// A new device node appears before udev has set its permissions.
constexpr int kSettleMs = 1000;
// Fallback for devices that were not readable yet at the last scan.
constexpr int kRescanMs = 10000;

bool testBit(const unsigned long *bits, int bit)
{
    constexpr int perWord = sizeof(unsigned long) * 8;
    return bits[bit / perWord] & (1UL << (bit % perWord));
}

/// True for devices with letter keys. Mice and headsets also report a few
/// keys; they are left alone.
bool isKeyboard(int fd)
{
    unsigned long bits[KEY_MAX / (sizeof(unsigned long) * 8) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0)
        return false;
    return testBit(bits, KEY_A) && testBit(bits, KEY_Z);
}

} // namespace

/// Maps a kernel key code (linux/input-event-codes.h) to what it means here.
Key KeyboardMonitor::classify(int code)
{
    static constexpr int rowStart[KeyboardLayout::rowCount] = {KEY_Q, KEY_A, KEY_Z};

    Key key;
    key.code = code;
    switch (code) {
    case KEY_BACKSPACE:
        key.kind = Key::Kind::Backspace;
        return key;
    // Fcitx5's default keys for the candidate list.
    case KEY_MINUS:
    case KEY_EQUAL:
    case KEY_PAGEUP:
    case KEY_PAGEDOWN:
    case KEY_UP:
    case KEY_DOWN:
        key.kind = Key::Kind::Paging;
        return key;
    // Keys that commit, cancel or type something else.
    case KEY_ESC:
    case KEY_TAB:
    case KEY_ENTER:
    case KEY_KPENTER:
    case KEY_SPACE:
    case KEY_GRAVE:
    case KEY_LEFTBRACE:
    case KEY_RIGHTBRACE:
    case KEY_BACKSLASH:
    case KEY_APOSTROPHE:
    case KEY_SEMICOLON: // when the scheme does not use it
    case KEY_COMMA:
    case KEY_DOT:
    case KEY_SLASH:
    case KEY_CAPSLOCK:
    case KEY_LEFT:
    case KEY_RIGHT:
    case KEY_HOME:
    case KEY_END:
    case KEY_INSERT:
    case KEY_DELETE:
    case KEY_KPASTERISK:
    case KEY_KPMINUS:
    case KEY_KPPLUS:
    case KEY_KPSLASH:
    case KEY_KPDOT:
        key.kind = Key::Kind::Other;
        return key;
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL:
    case KEY_LEFTALT:
    case KEY_RIGHTALT:
    case KEY_LEFTMETA:
    case KEY_RIGHTMETA:
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT:
        key.kind = Key::Kind::Modifier;
        return key;
    default:
        break;
    }
    // The codes of each letter row are consecutive.
    for (int row = 0; row < KeyboardLayout::rowCount; ++row) {
        const int offset = code - rowStart[row];
        if (offset >= 0 && offset < int(qstrlen(KeyboardLayout::rows[row]))) {
            key.kind = Key::Kind::Character;
            key.character = QLatin1Char(KeyboardLayout::rows[row][offset]);
            return key;
        }
    }
    if ((code >= KEY_1 && code <= KEY_0) || (code >= KEY_KP7 && code <= KEY_KP0))
        key.kind = Key::Kind::Other; // digits choose a candidate
    return key; // Ignored
}

KeyboardMonitor::KeyboardMonitor(QObject *parent)
    : QObject(parent)
{
    auto *settle = new QTimer(this);
    settle->setSingleShot(true);
    settle->setInterval(kSettleMs);
    connect(settle, &QTimer::timeout, this, &KeyboardMonitor::scan);

    auto *watcher = new QFileSystemWatcher({kInputDirectory}, this);
    connect(watcher, &QFileSystemWatcher::directoryChanged, settle, qOverload<>(&QTimer::start));

    m_rescan.setInterval(kRescanMs);
    connect(&m_rescan, &QTimer::timeout, this, &KeyboardMonitor::scan);
    m_rescan.start();

    scan();
}

KeyboardMonitor::~KeyboardMonitor()
{
    const QStringList paths = m_devices.keys();
    for (const QString &path : paths)
        close(path, false); // whoever listens may be going away too
}

void KeyboardMonitor::scan()
{
    const bool wasAvailable = isAvailable();
    const QDir directory(kInputDirectory);
    const QStringList names = directory.entryList({QStringLiteral("event*")}, QDir::System);
    for (const QString &name : names) {
        const QString path = directory.filePath(name);
        if (m_devices.contains(path))
            continue;
        const int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (!isKeyboard(fd)) {
            ::close(fd);
            continue;
        }
        auto *notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, [this, path] { read(path); });
        Device device;
        device.fd = fd;
        device.notifier = notifier;
        m_devices.insert(path, device);
    }
    if (wasAvailable != isAvailable())
        Q_EMIT availabilityChanged();
}

void KeyboardMonitor::read(const QString &path)
{
    const int fd = m_devices.value(path).fd;
    input_event events[32];
    while (true) {
        const ssize_t bytes = ::read(fd, events, sizeof(events));
        if (bytes < 0) {
            if (errno == EINTR)
                continue;
            if (errno != EAGAIN) { // unplugged, or Bluetooth went away
                close(path, true);
                if (!isAvailable())
                    Q_EMIT availabilityChanged();
            }
            return;
        }
        if (bytes == 0)
            return;
        const int count = int(bytes / sizeof(input_event));
        for (int i = 0; i < count; ++i) {
            const auto device = m_devices.find(path);
            if (device == m_devices.end())
                return; // closed while handling an event
            handle(*device, events[i]);
        }
    }
}

void KeyboardMonitor::handle(Device &device, const input_event &event)
{
    if (event.type == EV_SYN) {
        if (event.code == SYN_DROPPED) {
            // The kernel's buffer overflowed: events were lost. Ignore the
            // rest of this report, then ask which keys are really down.
            device.dropped = true;
        } else if (event.code == SYN_REPORT && device.dropped) {
            device.dropped = false;
            resync(device);
        }
        return;
    }
    // Codes from BTN_MISC up are buttons.
    if (event.type != EV_KEY || event.code >= BTN_MISC || device.dropped)
        return;
    const Key key = classify(event.code);
    switch (event.value) {
    case 1:
        device.down.insert(event.code);
        Q_EMIT keyEvent(key, true);
        break;
    case 0:
        device.down.remove(event.code);
        Q_EMIT keyEvent(key, false);
        break;
    case 2: // auto-repeat: the input method acts on it too, as on a press
        if (key.kind != Key::Kind::Modifier)
            Q_EMIT keyEvent(key, true);
        break;
    default:
        break;
    }
}

void KeyboardMonitor::resync(Device &device)
{
    unsigned long bits[KEY_MAX / (sizeof(unsigned long) * 8) + 1] = {};
    if (ioctl(device.fd, EVIOCGKEY(sizeof(bits)), bits) < 0)
        return;
    const QSet<int> down = device.down;
    for (const int code : down) {
        if (!testBit(bits, code)) {
            device.down.remove(code);
            Q_EMIT keyEvent(classify(code), false);
        }
    }
}

void KeyboardMonitor::close(const QString &path, bool announce)
{
    const Device device = m_devices.take(path);
    // Keys held on a keyboard that went away will never be released:
    // say so, or a Shift would stay down for ever.
    if (announce) {
        for (const int code : device.down)
            Q_EMIT keyEvent(classify(code), false);
    }
    if (device.notifier) {
        device.notifier->setEnabled(false);
        device.notifier->deleteLater();
    }
    if (device.fd >= 0)
        ::close(device.fd);
}
