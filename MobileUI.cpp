/*!
 * Copyright (c) 2016 J-P Nurmi
 * Copyright (c) 2026 Emeric Grange
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "MobileUI.h"

#if defined(Q_OS_IOS)
#include "MobileUI_ios.h"
#elif defined(Q_OS_ANDROID)
#include "MobileUI_android.h"
#else
#include "MobileUI_private.h"
#endif

#include <QGuiApplication>
#include <QStyleHints>
#include <QInputMethod>
#include <QMetaEnum>
#include <QQmlEngine>
#include <QScreen>
#include <QWindow>
#include <QTimer>
#include <QDebug>

#include <cmath>

/* ************************************************************************** */

MobileUI *MobileUI::getInstance()
{
    static MobileUI *instance = new MobileUI(QCoreApplication::instance());
    return instance;
}

MobileUI *MobileUI::create(QQmlEngine *, QJSEngine *)
{
    MobileUI *instance = getInstance();
    QJSEngine::setObjectOwnership(instance, QJSEngine::CppOwnership);
    return instance;
}

/* ************************************************************************** */

MobileUI::MobileUI(QObject *parent) : QObject(parent)
{
#if defined(Q_OS_IOS)
    m_platform = new IosMobileUI(this);
#elif defined(Q_OS_ANDROID)
    m_platform = new AndroidMobileUI(this);
#else
    m_platform = new PlatformMobileUI(this);
#endif

    // The backend may emit these from a native thread, the connections are then queued.
    connect(m_platform, &PlatformMobileUI::safeAreaMetricsUpdated, this, &MobileUI::applySafeAreas);
    connect(m_platform, &PlatformMobileUI::keyboardHeightUpdated, this, &MobileUI::applyKeyboardHeight);

#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    // Track the on-screen keyboard height through Qt's input method (cross-platform).
    // Important caveat:
    // This is driven by Qt's input-method signals (keyboardRectangleChanged / visibleChanged)
    // Implementing a real WindowInsets(Animation) native listener on Android requires
    // a Java/Kotlin helper class, which is... Too heavy...
    // In practice Qt fires these signals when the keyboard shows/hides, which is
    // enough for everything except tracking the keyboard's slide-in/out per frame animation.
    if (QInputMethod *im = qApp->inputMethod())
    {
        connect(im, &QInputMethod::keyboardRectangleChanged, m_platform, &PlatformMobileUI::refreshKeyboardHeight);
        connect(im, &QInputMethod::visibleChanged, m_platform, &PlatformMobileUI::refreshKeyboardHeight);
    }

    // Set up the retry timers used by refreshMobileUI()
    for (unsigned i = 0; i < 4; ++i)
    {
        m_retryTimers[i].setSingleShot(true);
        m_retryTimers[i].setInterval(m_retryDelays[i]);
        connect(&m_retryTimers[i], &QTimer::timeout, this, [this]() {
            refreshSystemBars();
            refreshSafeAreas();
        });
    }

    QScreen *screen = qApp->primaryScreen();
    if (screen)
    {
        double screenSizeInch = std::sqrt(std::pow(screen->physicalSize().width(), 2.0) +
                                          std::pow(screen->physicalSize().height(), 2.0)) / (2.54 * 10.0);

        if (screenSizeInch >= 7.0) m_isTablet = true;
        else m_isPhone = true;
    }

    // The application window doesn't exist yet when this object is created from QML,
    // so we defer the signal hookup and the first safe area computation (and mostly
    // everything else too) until the event loop is running.
    QTimer::singleShot(0, this, [this]() {
        connectSignals(); // connectSignals() must be called only ONCE

        refreshSystemBars();
        refreshSafeAreas();
        refreshDeviceTheme();
        refreshScreenOrientation();
    });
#else
    // Desktop platforms: the device theme follows the color scheme reported by Qt.
    if (QStyleHints *hints = qApp->styleHints())
    {
        connect(hints, &QStyleHints::colorSchemeChanged,
                this, [this](Qt::ColorScheme) { refreshDeviceTheme(); });
    }
    refreshDeviceTheme();
#endif
}

/* ************************************************************************** */

void MobileUI::connectSignals()
{
    // When orientation changes, we need to at least recompute the safe areas.

    QScreen *screen = qApp->primaryScreen();
    if (screen)
    {
        QObject::connect(screen, &QScreen::orientationChanged,
                         this, [this](Qt::ScreenOrientation) { refreshMobileUI(); });
    }

    // The application window may not exist yet, or be replaced later,
    // so track it through focus changes (its visibility changes are connected in refreshWindow()).

    QObject::connect(qApp, &QGuiApplication::focusWindowChanged,
                     this, [this](QWindow *) { if (refreshWindow()) refreshMobileUI(); });
    refreshWindow();

    // The OS may reset the native system bar styles/colors when the application
    // returns to the foreground, so we re-apply them when becoming active again.

    QObject::connect(qApp, &QGuiApplication::applicationStateChanged,
                     this, [this](Qt::ApplicationState state) { if (state == Qt::ApplicationActive) refreshMobileUI(); });

    // A light/dark mode change does not emit orientationChanged/visibilityChanged,
    // so make sure we re-apply our settings.

    if (QStyleHints *hints = qApp->styleHints())
    {
        QObject::connect(hints, &QStyleHints::colorSchemeChanged,
                         this, [this](Qt::ColorScheme) { refreshMobileUI(); refreshDeviceTheme(); });
    }
}

/* ************************************************************************** */

/*!
 * \brief Tell whether a window can be tracked as the application window.
 * \param window: the window to check (may be nullptr).
 * \return true for a top-level, regular window (not a popup, tooltip, dialog...).
 */
static bool isApplicationWindow(const QWindow *window)
{
    return window && window->isTopLevel() && window->type() == Qt::Window;
}

bool MobileUI::refreshWindow()
{
    QWindow *window = QGuiApplication::focusWindow();
    if (!isApplicationWindow(window)) window = nullptr;

    // No focus window while the application is in the background, keep tracking the current one
    if (!window) window = m_platform->getWindow();

    if (!window)
    {
        const QWindowList windows = QGuiApplication::topLevelWindows();
        for (QWindow *w : windows)
        {
            if (isApplicationWindow(w) && w->isVisible())
            {
                window = w;
                break;
            }
        }
    }

    if (window == m_platform->getWindow()) return false;

    QObject::disconnect(m_windowVisibilityConnection);
    m_platform->setWindow(window);

    if (window)
    {
        m_windowVisibilityConnection = QObject::connect(window, &QWindow::visibilityChanged,
                                                        this, [this](QWindow::Visibility) { refreshMobileUI(); });
    }

    return true;
}

/* ************************************************************************** */

void MobileUI::refreshMobileUI()
{
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    // Re-apply the native bar colors / themes (lost on rotation or resume)
    refreshSystemBars();

    // Re-compute safe areas (changed on rotation)
    refreshSafeAreas();

    // After an orientation or visibility change the native insets and bar sizes are not always settled immediately,
    // so re-read them a few times with increasing delays until they stabilize.
    for (unsigned i = 0; i < 4; ++i)
    {
        m_retryTimers[i].start();
    }
#endif
}

/* ************************************************************************** */

void MobileUI::refreshDeviceTheme()
{
    const MobileUI::Theme theme = m_platform->getDeviceTheme();
    if (theme == MobileUI::Auto) return; // could not be read, keep the current one

    if (theme != m_osTheme)
    {
        m_osTheme = theme;
        Q_EMIT deviceThemeUpdated();
    }
}

void MobileUI::refreshSystemBars()
{
    // colors
    if (m_statusbarColor.isValid()) m_platform->setColor_statusbar(m_statusbarColor);
    if (m_navbarColor.isValid()) m_platform->setColor_navbar(m_navbarColor);

    // themes
    if (m_statusbarTheme > MobileUI::Auto) m_platform->setTheme_statusbar(m_statusbarTheme);
    else if (m_statusbarThemeSet > MobileUI::Auto) m_platform->setTheme_statusbar(m_statusbarThemeSet);
    if (m_navbarTheme > MobileUI::Auto) m_platform->setTheme_navbar(m_navbarTheme);
    else if (m_navbarThemeSet > MobileUI::Auto) m_platform->setTheme_navbar(m_navbarThemeSet);
}

void MobileUI::refreshScreenOrientation()
{
    if (m_screenOrientation != MobileUI::Unlocked)
    {
        m_platform->setScreenLockOrientation(m_screenOrientation);
    }
}

/* ************************************************************************** */

QColor MobileUI::getStatusbarColor() const
{
    return m_statusbarColor;
}

void MobileUI::setStatusbarColor(const QColor &color)
{
    //qDebug() << "MobileUI::setStatusbarColor(" << color.name() << ") luminance:" << colorLuminance(color);
    if (!color.isValid()) return;

    const bool changed = (m_statusbarColor != color);

    // Re-apply anyway, and battle with the OS fighting us...
    m_statusbarColor = color;
    m_platform->setColor_statusbar(color);

    // In "auto" mode, the theme follows the reference color, so re-resolve it.
    setStatusbarTheme_fromColor_refresh();

    if (changed) Q_EMIT statusbarUpdated();
}

QColor MobileUI::getStatusbarContentColor() const
{
    return m_statusbarContentColor;
}

void MobileUI::setStatusbarContentColor(const QColor &color)
{
    const bool changed = (m_statusbarContentColor != color);

    m_statusbarContentColor = color;

    // In "auto" mode, the theme follows the reference color, so re-resolve it.
    setStatusbarTheme_fromColor_refresh();

    if (changed) Q_EMIT statusbarUpdated();
}

MobileUI::Theme MobileUI::getStatusbarTheme() const
{
    return m_statusbarTheme;
}
MobileUI::Theme MobileUI::getStatusbarThemeSet() const
{
    if (m_statusbarTheme > MobileUI::Auto) return m_statusbarTheme;
    if (m_statusbarThemeSet > MobileUI::Auto) return m_statusbarThemeSet;
    return MobileUI::Auto;
}

void MobileUI::setStatusbarTheme(const MobileUI::Theme theme)
{
    if (!QMetaEnum::fromType<MobileUI::Theme>().valueToKey(theme))
    {
        qWarning() << "MobileUI::setStatusbarTheme() ignoring unknown theme:" << theme;
        return;
    }

    bool changed = (theme != m_statusbarTheme);
    if (!changed) changed = (theme != m_statusbarThemeSet);

    if (theme > MobileUI::Auto)
    {
        m_statusbarTheme = m_statusbarThemeSet = theme;

        // Set & apply the new theme
        m_platform->setTheme_statusbar(m_statusbarTheme);
    }
    else // if (theme == MobileUI::Auto)
    {
        m_statusbarTheme = m_statusbarThemeSet = MobileUI::Auto;

        // Derive & apply a new theme from the reference color, if possible
        setStatusbarTheme_fromColor_refresh();
    }

    if (changed) Q_EMIT statusbarUpdated();
}

MobileUI::Theme MobileUI::deriveStatusbarTheme(const QColor &color) const
{
    if (m_statusbarTheme == MobileUI::Auto)
    {
        if (color.isValid() && color.alpha() > 0)
        {
            return static_cast<MobileUI::Theme>(!isColorLight_android(color));
        }
    }

    return MobileUI::Auto;
}

void MobileUI::setStatusbarTheme_fromColor(const QColor &color)
{
    if (m_statusbarTheme != MobileUI::Auto) return;

    const MobileUI::Theme theme = deriveStatusbarTheme(color);

    if (theme > MobileUI::Auto && theme != m_statusbarThemeSet)
    {
        m_statusbarThemeSet = theme;
        m_platform->setTheme_statusbar(m_statusbarThemeSet);
        Q_EMIT statusbarUpdated();
    }
}

void MobileUI::setStatusbarTheme_fromColor_refresh()
{
    if (m_statusbarTheme != MobileUI::Auto) return;

    if (m_statusbarContentColor.isValid() && m_statusbarContentColor.alpha() > 0)
    {
        setStatusbarTheme_fromColor(m_statusbarContentColor);
    }
    else if (m_statusbarColor.isValid() && m_statusbarColor.alpha() > 0)
    {
        setStatusbarTheme_fromColor(m_statusbarColor);
    }
    else
    {
        // No usable reference color (transparent bar, no content color): fall back to a deterministic default
        if (m_osTheme != m_statusbarThemeSet)
        {
            m_statusbarThemeSet = m_osTheme;
            m_platform->setTheme_statusbar(m_statusbarThemeSet);
            Q_EMIT statusbarUpdated();
        }
    }
}

/* ************************************************************************** */

QColor MobileUI::getNavbarColor() const
{
    return m_navbarColor;
}

void MobileUI::setNavbarColor(const QColor &color)
{
    //qDebug() << "MobileUI::setNavbarColor(" << color.name() << ") luminance:" << colorLuminance(color);
    if (!color.isValid()) return;

    const bool changed = (m_navbarColor != color);

    // We re-apply anyway, and battle with the OS fighting us...
    m_navbarColor = color;
    m_platform->setColor_navbar(color);

    // In "auto" mode, the theme follows the reference color, so re-resolve it.
    setNavbarTheme_fromColor_refresh();

    if (changed) Q_EMIT navbarUpdated();
}

QColor MobileUI::getNavbarContentColor() const
{
    return m_navbarContentColor;
}

void MobileUI::setNavbarContentColor(const QColor &color)
{
    const bool changed = (m_navbarContentColor != color);

    m_navbarContentColor = color;

    // In "auto" mode, the theme follows the reference color, so re-resolve it.
    setNavbarTheme_fromColor_refresh();

    if (changed) Q_EMIT navbarUpdated();
}

MobileUI::Theme MobileUI::getNavbarTheme() const
{
    return m_navbarTheme;
}
MobileUI::Theme MobileUI::getNavbarThemeSet() const
{
    if (m_navbarTheme > MobileUI::Auto) return m_navbarTheme;
    if (m_navbarThemeSet > MobileUI::Auto) return m_navbarThemeSet;
    return MobileUI::Auto;
}

void MobileUI::setNavbarTheme(const MobileUI::Theme theme)
{
    if (!QMetaEnum::fromType<MobileUI::Theme>().valueToKey(theme))
    {
        qWarning() << "MobileUI::setNavbarTheme() ignoring unknown theme:" << theme;
        return;
    }

    bool changed = (theme != m_navbarTheme);
    if (!changed) changed = (theme != m_navbarThemeSet);

    if (theme > MobileUI::Auto)
    {
        m_navbarTheme = m_navbarThemeSet = theme;

        // Set & apply the new theme
        m_platform->setTheme_navbar(m_navbarTheme);
    }
    else // if (theme == MobileUI::Auto)
    {
        m_navbarTheme = m_navbarThemeSet = MobileUI::Auto;

        // Derive & apply a new theme from the reference color, if possible
        setNavbarTheme_fromColor_refresh();
    }

    if (changed) Q_EMIT navbarUpdated();
}

MobileUI::Theme MobileUI::deriveNavbarTheme(const QColor &color) const
{
    if (m_navbarTheme == MobileUI::Auto)
    {
        if (color.isValid() && color.alpha() > 0)
        {
            return static_cast<MobileUI::Theme>(!isColorLight_android(color));
        }
    }

    return MobileUI::Auto;
}

void MobileUI::setNavbarTheme_fromColor(const QColor &color)
{
    if (m_navbarTheme != MobileUI::Auto) return;

    const MobileUI::Theme theme = deriveNavbarTheme(color);

    if (theme > MobileUI::Auto && theme != m_navbarThemeSet)
    {
        m_navbarThemeSet = theme;
        m_platform->setTheme_navbar(m_navbarThemeSet);
        Q_EMIT navbarUpdated();
    }
}

void MobileUI::setNavbarTheme_fromColor_refresh()
{
    if (m_navbarTheme != MobileUI::Auto) return;

    if (m_navbarContentColor.isValid() && m_navbarContentColor.alpha() > 0)
    {
        setNavbarTheme_fromColor(m_navbarContentColor);
    }
    else if (m_navbarColor.isValid() && m_navbarColor.alpha() > 0)
    {
        setNavbarTheme_fromColor(m_navbarColor);
    }
    else
    {
        // no usable reference color (transparent bar, no content color): fall back to a deterministic default
        if (m_osTheme != m_navbarThemeSet)
        {
            m_navbarThemeSet = m_osTheme;
            m_platform->setTheme_navbar(m_navbarThemeSet);
            Q_EMIT navbarUpdated();
        }
    }
}

/* ************************************************************************** */

void MobileUI::refreshSafeAreas()
{
    m_platform->refreshSafeAreaMetrics();
}

void MobileUI::applySafeAreas(const MobileUISafeAreaMetrics &m)
{
    int statusbar = m.statusbarHeight, navbar = m.navbarHeight;
    int top = m.top, left = m.left, right = m.right, bottom = m.bottom;

    const QWindow *window = m_platform->getWindow();
    const bool fullscreenMode = (window && window->visibility() == QWindow::FullScreen);

    // When the window is in "full screen" mode, the system bars are not shown
    if (fullscreenMode)
    {
        statusbar = 0;
        navbar = 0;
    }

    // Notify the UI safeAreas have changed, if needed
    if (statusbar != m_statusbarHeight || navbar != m_navbarHeight ||
        top != m_safeAreaTop || left != m_safeAreaLeft ||
        right != m_safeAreaRight || bottom != m_safeAreaBottom)
    {
        m_statusbarHeight = statusbar;
        m_navbarHeight = navbar;
        m_safeAreaTop = top;
        m_safeAreaLeft = left;
        m_safeAreaRight = right;
        m_safeAreaBottom = bottom;

        Q_EMIT safeAreaUpdated();
    }
}

/* ************************************************************************** */

void MobileUI::applyKeyboardHeight(int height)
{
    if (height < 0)
    {
        // Fall back to Qt's input method
        QInputMethod *im = qApp->inputMethod();
        height = (im && im->isVisible()) ? qRound(im->keyboardRectangle().height()) : 0;
    }

    if (height != m_keyboardHeight)
    {
        m_keyboardHeight = height;
        Q_EMIT keyboardUpdated();
    }
}

/* ************************************************************************** */

int MobileUI::getScreenBrightness() const
{
    return m_platform->getScreenBrightness();
}

void MobileUI::setScreenBrightness(const int value)
{
    const bool changed = (value != m_screenBrightness);

    // We re-apply, the OS might have changed that on its own
    m_screenBrightness = value;
    m_platform->setScreenBrightness(value);

    if (changed) Q_EMIT screenUpdated();
}

/* ************************************************************************** */

MobileUI::ScreenLockOrientation MobileUI::getScreenLockOrientation() const
{
    return m_screenOrientation;
}

void MobileUI::setScreenLockOrientation(const MobileUI::ScreenLockOrientation orientation)
{
    if (!QMetaEnum::fromType<MobileUI::ScreenLockOrientation>().valueToKey(orientation))
    {
        qWarning() << "MobileUI::setScreenLockOrientation() ignoring unknown orientation:" << orientation;
        return;
    }

    const bool changed = (orientation != m_screenOrientation);

    // We re-apply anyway, the OS might have changed that on its own
    m_screenOrientation = orientation;
    m_platform->setScreenLockOrientation(orientation);

    // Forcing the screen orientation does not emit QScreen::orientationChanged,
    // so we refresh the safe areas ourselves
    refreshMobileUI();

    if (changed) Q_EMIT screenUpdated();
}

/* ************************************************************************** */

bool MobileUI::getScreenAlwaysOn() const
{
    return m_screenAlwaysOn;
}

void MobileUI::setScreenAlwaysOn(const bool value)
{
    const bool changed = (value != m_screenAlwaysOn);

    // We re-apply, the OS might have changed that on its own
    m_screenAlwaysOn = value;
    m_platform->setScreenAlwaysOn(value);

    if (changed) Q_EMIT screenUpdated();
}

/* ************************************************************************** */

void MobileUI::setScreenHighRefreshRate(const bool value)
{
    const bool changed = (value != m_screenHighRefreshRate);

    m_screenHighRefreshRate = value;
    m_platform->setScreenHighRefreshRate(value);

    if (changed) Q_EMIT screenUpdated();
}

/* ************************************************************************** */

void MobileUI::setScreenSecure(const bool value)
{
    const bool changed = (value != m_screenSecure);

    m_screenSecure = value;
    m_platform->setScreenSecure(value);

    if (changed) Q_EMIT screenUpdated();
}

/* ************************************************************************** */

void MobileUI::hapticFeedback(const MobileUI::HapticFeedback type)
{
    m_platform->triggerHapticFeedback(type);
}
void MobileUI::vibrate(const MobileUI::HapticFeedback type)
{
    m_platform->triggerHapticFeedback(type);
}

/* ************************************************************************** */

void MobileUI::setTorchEnabled(const bool on)
{
    if (m_platform->setTorch(on))
    {
        if (on != m_torchEnabled)
        {
            m_torchEnabled = on;
            Q_EMIT torchUpdated();
        }
    }
}

/* ************************************************************************** */

void MobileUI::backToHomeScreen()
{
    m_platform->backToHomeScreen();
}

/* ************************************************************************** */

double MobileUI::colorLuminance(const QColor &color)
{
    return (0.299 * color.red() + 0.587 * color.green() + 0.114 * color.blue()) / 255.0;
}

bool MobileUI::isColorLight_android(const QColor &color)
{
    return colorLuminance(color) > 0.8;
}

bool MobileUI::isColorLight_hyperos(const QColor &color)
{
    return colorLuminance(color) > 0.5;
}

/* ************************************************************************** */
