#include "main_window.h"
#include "paste_target.h"

#include <QApplication>
#include <QCursor>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QStackedLayout>
#include <QWindow>

namespace {
MainWindow *passivePanelTarget = nullptr;

Qt::KeyboardModifiers panelKeyModifiers() {
    Qt::KeyboardModifiers modifiers;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) modifiers |= Qt::ControlModifier;
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) modifiers |= Qt::ShiftModifier;
    if (GetAsyncKeyState(VK_MENU) & 0x8000) modifiers |= Qt::AltModifier;
    if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) modifiers |= Qt::MetaModifier;
    return modifiers;
}

int panelQtKey(DWORD key) {
    if (key >= '0' && key <= '9') return Qt::Key_0 + int(key - '0');
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) return Qt::Key_0 + int(key - VK_NUMPAD0);
    if (key >= 'A' && key <= 'Z') return Qt::Key_A + int(key - 'A');
    if (key >= VK_F1 && key <= VK_F24) return Qt::Key_F1 + int(key - VK_F1);
    switch (key) {
    case VK_LEFT: return Qt::Key_Left;
    case VK_RIGHT: return Qt::Key_Right;
    case VK_UP: return Qt::Key_Up;
    case VK_DOWN: return Qt::Key_Down;
    case VK_HOME: return Qt::Key_Home;
    case VK_END: return Qt::Key_End;
    case VK_PRIOR: return Qt::Key_PageUp;
    case VK_NEXT: return Qt::Key_PageDown;
    case VK_RETURN: return Qt::Key_Return;
    case VK_ESCAPE: return Qt::Key_Escape;
    case VK_SPACE: return Qt::Key_Space;
    case VK_TAB: return Qt::Key_Tab;
    case VK_DELETE: return Qt::Key_Delete;
    case VK_INSERT: return Qt::Key_Insert;
    case VK_BACK: return Qt::Key_Backspace;
    case VK_APPS: return Qt::Key_Menu;
    default: return int(MapVirtualKeyW(key, MAPVK_VK_TO_CHAR) & 0x7fffffff);
    }
}
}

// 不激活浏览时只接管面板操作键，普通输入仍交给原应用；吞掉的按键成对释放。
LRESULT CALLBACK MainWindow::panelKeyboardProc(int code, WPARAM message, LPARAM data) {
    auto *panel = passivePanelTarget;
    const auto *input = reinterpret_cast<const KBDLLHOOKSTRUCT *>(data);
    if (code < 0 || !panel || !input || input->vkCode >= 256 || input->dwExtraInfo == PasteTarget::InputMarker)
        return CallNextHookEx(nullptr, code, message, data);
    const auto vk = input->vkCode;
    if (message == WM_KEYUP || message == WM_SYSKEYUP) {
        if (!panel->swallowedPanelKeys_.test(vk)) return CallNextHookEx(nullptr, code, message, data);
        panel->swallowedPanelKeys_.reset(vk);
        QMetaObject::invokeMethod(panel, [panel] { panel->updatePanelInputHooks(); }, Qt::QueuedConnection);
        return 1;
    }
    if ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN)
        && panel->swallowedPanelKeys_.test(vk) && !panel->passiveBrowsing_) return 1;
    if (panel->passiveBrowsing_ && !panel->targetWindow_) panel->capturePasteTarget(GetForegroundWindow());
    auto *popup = QApplication::activePopupWidget();
    if ((message != WM_KEYDOWN && message != WM_SYSKEYDOWN) || !panel->passiveBrowsing_
        || !panel->isVisible() || panel->settingsPage_ || QApplication::activeModalWidget()
        || (popup && !panel->isPanelWindow((PanelTarget)popup->internalWinId()))
        || GetForegroundWindow() != panel->targetWindow_)
        return CallNextHookEx(nullptr, code, message, data);
    const auto modifiers = panelKeyModifiers();
    if (modifiers.testFlag(Qt::MetaModifier)) return CallNextHookEx(nullptr, code, message, data);
    const int key = panelQtKey(vk);
    const bool search = (key == Qt::Key_F && modifiers == Qt::ControlModifier)
        || (key == Qt::Key_Tab && (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier));
    bool handled = search || (modifiers == Qt::NoModifier
        && ((key >= Qt::Key_1 && key <= Qt::Key_9) || key == Qt::Key_Escape || key == Qt::Key_Menu
            || key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down
            || key == Qt::Key_Home || key == Qt::Key_End || key == Qt::Key_PageUp || key == Qt::Key_PageDown
            || key == Qt::Key_Delete));
    if (popup && modifiers == Qt::NoModifier && (key == Qt::Key_Return || key == Qt::Key_Space)) handled = true;
    if (!handled && key) {
        QString pressed = QKeySequence(modifiers | key).toString(QKeySequence::PortableText);
        pressed.replace(QStringLiteral("Return"), QStringLiteral("Enter"), Qt::CaseInsensitive);
        const auto normalized = AppSettings::normalizedShortcut(pressed);
        for (const auto *shortcut : {&panel->settings_.pasteShortcut, &panel->settings_.plainTextPasteShortcut,
                                    &panel->settings_.previewShortcut, &panel->settings_.pinShortcut,
                                    &panel->settings_.pasteAsFileShortcut, &panel->settings_.moreShortcut, &panel->settings_.openShortcut})
            handled = handled || (!shortcut->isEmpty() && normalized == AppSettings::normalizedShortcut(*shortcut));
    }
    if (!handled) return CallNextHookEx(nullptr, code, message, data);
    const bool repeat = panel->swallowedPanelKeys_.test(vk);
    panel->swallowedPanelKeys_.set(vk);
    const int generation = panel->panelShowGeneration_;
    QMetaObject::invokeMethod(panel, [panel, key, modifiers, repeat, search, generation,
                                    menu = QPointer<QWidget>(popup), hadMenu = popup != nullptr] {
        if (!panel->isVisible() || !panel->passiveBrowsing_ || generation != panel->panelShowGeneration_
            || GetForegroundWindow() != panel->targetWindow_) return;
        if (hadMenu && (!menu || !menu->isVisible())) return;
        if (search) {
            if (menu) menu->close();
            panel->activatePanel(panel->searchBox_);
            return;
        }
        QKeyEvent event(QEvent::KeyPress, key, modifiers, {}, repeat);
        QApplication::sendEvent(menu ? menu.data() : panel->historyStack_->currentWidget(), &event);
    }, Qt::QueuedConnection);
    return 1;
}

// 未激活窗口收不到完整的外部点击和滚轮消息，仅在浏览期间补齐这两类交互。
LRESULT CALLBACK MainWindow::panelMouseProc(int code, WPARAM message, LPARAM data) {
    auto *panel = passivePanelTarget;
    const auto *input = reinterpret_cast<const MSLLHOOKSTRUCT *>(data);
    if (code < 0 || !panel || !input || !panel->passiveBrowsing_ || !panel->isVisible()
        || QApplication::activeModalWidget())
        return CallNextHookEx(nullptr, code, message, data);
    auto *popup = QApplication::activePopupWidget();
    if (popup && !panel->isPanelWindow((PanelTarget)popup->internalWinId()))
        return CallNextHookEx(nullptr, code, message, data);
    const bool inside = panel->isPanelWindow(WindowFromPoint(input->pt));
    const bool pressed = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN
        || message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN;
    if (pressed) {
        if (inside) panel->capturePasteTarget(GetForegroundWindow());
        else if (!panel->isPinned_) {
            const int generation = panel->panelShowGeneration_;
            QMetaObject::invokeMethod(panel, [panel, generation] {
                if (panel->passiveBrowsing_ && generation == panel->panelShowGeneration_) panel->hidePanel();
            }, Qt::QueuedConnection);
        }
    }
    if (inside && (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL)) {
        // Qt 使用逻辑坐标，不能直接把钩子的物理像素坐标用于高 DPI 屏幕。
        const QPoint position = QCursor::pos();
        const int delta = static_cast<short>(HIWORD(input->mouseData));
        const QPoint angle = message == WM_MOUSEWHEEL ? QPoint(0, delta) : QPoint(delta, 0);
        const auto modifiers = panelKeyModifiers();
        const int generation = panel->panelShowGeneration_;
        QMetaObject::invokeMethod(panel, [panel, position, angle, modifiers, generation] {
            if (!panel->passiveBrowsing_ || !panel->isVisible() || generation != panel->panelShowGeneration_) return;
            auto *widget = QApplication::widgetAt(position);
            if (!widget || !panel->isPanelWindow(reinterpret_cast<HWND>(widget->window()->internalWinId()))) return;
            QWheelEvent event(QPointF(widget->mapFromGlobal(position)), QPointF(position), {}, angle,
                              QApplication::mouseButtons(), modifiers, Qt::NoScrollPhase, false);
            QApplication::sendEvent(widget, &event);
        }, Qt::QueuedConnection);
        return 1;
    }
    return CallNextHookEx(nullptr, code, message, data);
}

bool MainWindow::isPanelWindow(HWND window) const {
    const HWND root = window ? GetAncestor(window, GA_ROOT) : nullptr;
    auto *widget = root ? QWidget::find(reinterpret_cast<WId>(root)) : nullptr;
    return root && (root == reinterpret_cast<HWND>(internalWinId())
        || (hoverPreview_ && root == reinterpret_cast<HWND>(hoverPreview_->internalWinId()))
        || (widget && widget->property("passivePanelMenu").toBool()));
}

// 菜单也属于浏览操作，保持不激活；键盘事件由浏览钩子交给当前弹出菜单。
void MainWindow::preparePanelMenu(QMenu *menu) {
    if (!passiveBrowsing_) return;
    auto menus = menu->findChildren<QMenu *>();
    menus.prepend(menu);
    for (auto *item : menus) {
        item->setProperty("passivePanelMenu", true);
        item->setAttribute(Qt::WA_ShowWithoutActivating);
        item->setWindowFlag(Qt::WindowDoesNotAcceptFocus);
        item->winId();
        // QWidget 保留 Popup 交互；原生 Tool 避免强制激活，并显式置顶以覆盖历史面板。
        auto *window = item->windowHandle();
        window->setFlags((window->flags() & ~Qt::WindowType_Mask) | Qt::Tool | Qt::FramelessWindowHint
                         | Qt::WindowStaysOnTopHint);
        const HWND handle = reinterpret_cast<HWND>(window->winId());
        SetWindowLongPtrW(handle, GWL_EXSTYLE, GetWindowLongPtrW(handle, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
    }
}

// 在 Qt 事件循环中重新读取前台窗口，避免快速切换时使用过期的事件句柄。
void CALLBACK MainWindow::foregroundChanged(HWINEVENTHOOK hook, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    auto *panel = passivePanelTarget;
    if (!panel || panel->foregroundHook_ != hook) return;
    QMetaObject::invokeMethod(panel, [panel, hook] {
        if (panel->foregroundHook_ == hook) panel->syncForegroundWindow();
    }, Qt::QueuedConnection);
}

void MainWindow::syncForegroundWindow() {
    if (!passiveBrowsing_ || !isVisible()) return;
    const HWND foreground = GetForegroundWindow();
    if (!foreground || isPanelWindow(foreground) || foreground == targetWindow_) return;
    if (isPinned_ || !targetWindow_) capturePasteTarget(foreground);
    else hidePanel();
}

void MainWindow::updatePanelInputHooks() {
    if (passiveBrowsing_) {
        passivePanelTarget = this;
        if (!foregroundHook_)
            foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                             nullptr, foregroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (!panelKeyboardHook_) panelKeyboardHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, panelKeyboardProc, GetModuleHandleW(nullptr), 0);
        if (!panelMouseHook_) panelMouseHook_ = SetWindowsHookExW(WH_MOUSE_LL, panelMouseProc, GetModuleHandleW(nullptr), 0);
    } else {
        if (foregroundHook_) { UnhookWinEvent(foregroundHook_); foregroundHook_ = nullptr; }
        if (panelMouseHook_) { UnhookWindowsHookEx(panelMouseHook_); panelMouseHook_ = nullptr; }
        // 关闭面板或进入搜索后，仍吞掉已接管按键的抬起，避免泄漏给原输入框。
        if (panelKeyboardHook_ && swallowedPanelKeys_.none()) { UnhookWindowsHookEx(panelKeyboardHook_); panelKeyboardHook_ = nullptr; }
        if (!panelKeyboardHook_) passivePanelTarget = nullptr;
    }
    // 仅在系统通知不可用时启用高频轮询。
    const int interval = !clipboardNotificationsAvailable_ || (passiveBrowsing_ && !foregroundHook_) ? 250 : 2000;
    if (clipboardPollTimer_.interval() != interval) clipboardPollTimer_.setInterval(interval);
}

// 保持原窗口句柄不变，分别控制首次显示和后续鼠标点击是否激活。
bool MainWindow::setPassiveBrowsing(bool passive) {
    passiveBrowsing_ = passive;
    updatePanelInputHooks();
    if (passive && (!panelKeyboardHook_ || !panelMouseHook_)) {
        passiveBrowsing_ = false;
        updatePanelInputHooks();
        return false;
    }
    for (auto *window : {static_cast<QWidget *>(this), hoverPreview_}) {
        if (!window) continue;
        window->setAttribute(Qt::WA_ShowWithoutActivating, passive);
        const HWND handle = reinterpret_cast<HWND>(window->winId());
        const LONG_PTR style = GetWindowLongPtrW(handle, GWL_EXSTYLE);
        SetWindowLongPtrW(handle, GWL_EXSTYLE, passive ? style | WS_EX_NOACTIVATE : style & ~WS_EX_NOACTIVATE);
        SetWindowPos(handle, passive || isPinned_ ? HWND_TOPMOST : HWND_NOTOPMOST,
                     0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    return true;
}

// 只有用户明确进入搜索、设置或编辑等交互时，才把输入焦点交给本应用。
void MainWindow::activatePanel(QWidget *focus) {
    while (auto *popup = QApplication::activePopupWidget()) {
        if (!popup->property("passivePanelMenu").toBool()) break;
        popup->close();
    }
    setPassiveBrowsing(false);
    QWidget *window = focus ? focus->window() : this;
    window->raise();
    window->activateWindow();
    SetForegroundWindow(reinterpret_cast<HWND>(window->winId()));
    if (focus) focus->setFocus(Qt::ShortcutFocusReason);
}
