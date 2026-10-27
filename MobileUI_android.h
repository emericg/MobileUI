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

#ifndef MOBILEUI_ANDROID_H
#define MOBILEUI_ANDROID_H
/* ************************************************************************** */

#include "MobileUI_private.h"

#include <QVariant>
#include <QJniObject>

#include <functional>

/* ************************************************************************** */

/*!
 * \brief Android backend for MobileUI (JNI to the activity Window, WindowInsets and system services).
 *
 * Implements the PlatformMobileUI interface. Most calls are dispatched to the Android main thread,
 * reads either wait for a bounded time, or deliver their result asynchronously through signals.
 */
class AndroidMobileUI : public PlatformMobileUI
{
    Q_OBJECT

    //! Maximum time the Qt thread waits for a result from the Android main thread.
    static constexpr int s_androidMainThreadTimeoutMs = 100;

    /*!
     * \brief Run a runnable on the Android main thread, and wait (for a bounded time) for its result.
     * \param runnable: the code to run, it must only capture by value (it may outlive this call).
     * \return the runnable result, or an invalid QVariant if it did not complete in time.
     *
     * The Android main thread may itself be blocked waiting on the Qt thread,
     * for instance while the activity is paused and its surface destroyed,
     * so an unbounded wait could deadlock both threads.
     */
    static QVariant runOnAndroidMainThreadSync(const std::function<QVariant()> &runnable);

    QJniObject m_vibrator;          //!< Cached Vibrator service, resolved on first use.
    QJniObject m_cameraManager;     //!< Cached CameraManager service, resolved on first torch use.
    QJniObject m_torchCameraId;     //!< Cached id of the camera driving the torch, resolved on first torch use.

public:
    explicit AndroidMobileUI(QObject *parent = nullptr);

    MobileUI::Theme getDeviceTheme() const override;

    bool getSystemBarColorsSupported() const override;

    void setColor_statusbar(const QColor &color) override;
    void setTheme_statusbar(const MobileUI::Theme theme) override;

    void setColor_navbar(const QColor &color) override;
    void setTheme_navbar(const MobileUI::Theme theme) override;

    void refreshSafeAreaMetrics() override;
    void refreshKeyboardHeight() override;

    int getScreenBrightness() const override;
    void setScreenBrightness(const int value) override;

    void setScreenLockOrientation(const MobileUI::ScreenLockOrientation orientation) override;

    void setScreenAlwaysOn(const bool on) override;

    void setScreenSecure(const bool on) override;

    void setScreenHighRefreshRate(const bool value) override;

    void triggerHapticFeedback(const MobileUI::HapticFeedback type) override;

    bool setTorch(const bool on) override;

    void backToHomeScreen() override;
};

/* ************************************************************************** */
#endif // MOBILEUI_ANDROID_H
