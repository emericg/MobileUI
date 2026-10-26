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

#ifndef MOBILEUI_PRIVATE_H
#define MOBILEUI_PRIVATE_H
/* ************************************************************************** */

#include "MobileUI.h"

#include <QPointer>
#include <QWindow>

#include <functional>

/* ************************************************************************** */

/*!
 * \brief System bar sizes and screen safe area insets, in device-independent pixels.
 */
struct MobileUISafeAreaMetrics
{
    int statusbarHeight = 0;
    int navbarHeight = 0;
    int top = 0;
    int left = 0;
    int right = 0;
    int bottom = 0;
};

/* ************************************************************************** */

class MobileUIPrivate
{
public:
    MobileUIPrivate() = default;
    ~MobileUIPrivate() = default;

    /*!
     * \brief The application window MobileUI is tracking.
     *
     * Set by MobileUI::refreshWindow(), and only accessed from the GUI thread.
     * Backends must read what they need from it before dispatching work to a native thread.
     */
    QPointer<QWindow> m_window;

    /*!
     * \brief Read the device theme.
     * \return MobileUI::Light or MobileUI::Dark, or MobileUI::Auto when it could not be read.
     */
    int getDeviceTheme() const;

    void setColor_statusbar(const QColor &color);
    void setTheme_statusbar(const MobileUI::Theme theme);

    void setColor_navbar(const QColor &color);
    void setTheme_navbar(const MobileUI::Theme theme);

    /*!
     * \brief Read all system bar sizes and safe area insets in a single pass.
     * \param context: the object the callback is delivered to, the callback is dropped if it is destroyed.
     * \param callback: receives the metrics, on the thread of context.
     *        It is not called when the metrics could not be read (the caller keeps its previous values).
     *
     * A single pass means a single backend round-trip,
     * which matters for the Android backend and its Android main thread usage.
     * The Android backend never waits for the Android main thread, as it may itself be waiting
     * on the Qt thread (ex: an input method query), the callback is then called asynchronously.
     */
    void getSafeAreaMetrics(QObject *context, std::function<void (const MobileUISafeAreaMetrics &)> callback) const;

    /*!
     * \brief Read the on-screen keyboard height.
     * \param context: the object the callback is delivered to, the callback is dropped if it is destroyed.
     * \param callback: receives the keyboard height (in device-independent pixels),
     *        or -1 if the backend can't read it, on the thread of context.
     *
     * Same threading rules as getSafeAreaMetrics().
     */
    void getKeyboardHeight(QObject *context, std::function<void (int)> callback) const;

    int getScreenBrightness() const;
    void setScreenBrightness(const int value);

    void setScreenLockOrientation(const MobileUI::ScreenLockOrientation orientation);

    void setScreenAlwaysOn(const bool on);

    void setScreenSecure(const bool on);

    void setScreenHighRefreshRate(const bool value);

    void triggerHapticFeedback(const MobileUI::HapticFeedback type);

    bool setTorch(const bool on);

    void backToHomeScreen();
};

/* ************************************************************************** */
#endif // MOBILEUI_PRIVATE_H
