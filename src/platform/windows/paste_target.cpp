#include "paste_target.h"

#include <QString>
#include <windows.h>

namespace PasteTarget {

std::optional<Snapshot> capture(quintptr windowId) {
    const auto window = reinterpret_cast<HWND>(windowId);
    DWORD process = 0;
    const DWORD thread = window ? GetWindowThreadProcessId(window, &process) : 0;
    if (!thread || process == GetCurrentProcessId()) return std::nullopt;
    Snapshot result;
    result.window = windowId;
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (!GetGUIThreadInfo(thread, &info)) return result;
    if (info.hwndFocus && (info.hwndFocus == window || IsChild(window, info.hwndFocus)))
        result.focus = reinterpret_cast<quintptr>(info.hwndFocus);
    if (info.hwndCaret) {
        RECT caret = info.rcCaret;
        MapWindowPoints(info.hwndCaret, nullptr, reinterpret_cast<POINT *>(&caret), 2);
        result.caret = QRect(caret.left, caret.top, caret.right - caret.left, caret.bottom - caret.top);
    }
    return result;
}

bool prepare(quintptr windowId, bool keepFocus) {
    const auto window = reinterpret_cast<HWND>(windowId);
    if (!window || !IsWindow(window)) return false;
    // 只还原最小化窗口，保留目标原有的最大化状态。
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    if (!keepFocus) SetForegroundWindow(window);
    return true;
}

Result send(quintptr windowId, quintptr focusId, bool keepFocus, bool directText, bool copy) {
    const auto window = reinterpret_cast<HWND>(windowId);
    const auto focus = reinterpret_cast<HWND>(focusId);
    if (!IsWindow(window)) return Result::Failed;
    if (GetForegroundWindow() != window) return Result::WaitingForTarget;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000 || GetAsyncKeyState(VK_MENU) & 0x8000
        || GetAsyncKeyState(VK_SHIFT) & 0x8000 || GetAsyncKeyState(VK_LWIN) & 0x8000
        || GetAsyncKeyState(VK_RWIN) & 0x8000) return Result::WaitingForModifiers;

    // 仅在主动激活后恢复输入控件，非激活浏览保持目标已有焦点。
    wchar_t controlClass[32]{};
    const bool nativeEdit = focus && GetClassNameW(focus, controlClass, 32)
        && QString::fromWCharArray(controlClass).compare(QStringLiteral("Edit"), Qt::CaseInsensitive) == 0;
    if (focus && !keepFocus) {
        if (!IsWindow(focus) || (focus != window && !IsChild(window, focus))) return Result::Failed;
        const DWORD targetThread = GetWindowThreadProcessId(focus, nullptr);
        const DWORD currentThread = GetCurrentThreadId();
        const bool attached = targetThread && targetThread != currentThread
            && AttachThreadInput(currentThread, targetThread, TRUE);
        if (attached || targetThread == currentThread) SetFocus(focus);
        if (attached) AttachThreadInput(currentThread, targetThread, FALSE);
        GUITHREADINFO info{};
        info.cbSize = sizeof(info);
        if (!GetGUIThreadInfo(targetThread, &info) || info.hwndFocus != focus) {
            // 框架可能将焦点交给宿主或其子窗口。拒绝向无关控件或其他窗口发送。
            if (copy || nativeEdit || !GetGUIThreadInfo(0, &info) || !info.hwndFocus
                || (info.hwndFocus != focus && !IsChild(focus, info.hwndFocus)
                    && !IsChild(info.hwndFocus, focus))) return Result::Failed;
        }
        if (GetForegroundWindow() != window) return Result::Failed;
    }
    if (!copy && directText && nativeEdit) {
        // 异步投递给原生 Edit，避免同步等待期间阻塞本线程响应剪贴板延迟渲染。
        return PostMessageW(focus, WM_PASTE, 0, 0) ? Result::Sent : Result::Failed;
    }
    INPUT inputs[4]{};
    const WORD key = copy ? 'C' : 'V';
    const WORD keys[4]{VK_CONTROL, key, key, VK_CONTROL};
    for (int i = 0; i < 4; ++i) {
        inputs[i].type = INPUT_KEYBOARD;
        inputs[i].ki.wVk = keys[i];
        inputs[i].ki.dwFlags = (i >= 2) ? KEYEVENTF_KEYUP : 0;
        // 与键盘钩子共用标记，只忽略本应用注入的按键。
        inputs[i].ki.dwExtraInfo = InputMarker;
    }
    return SendInput(4, inputs, sizeof(INPUT)) == 4 ? Result::Sent : Result::Failed;
}

bool sendTab(quintptr windowId, quintptr) {
    const auto window = reinterpret_cast<HWND>(windowId);
    if (!IsWindow(window) || GetForegroundWindow() != window) return false;
    INPUT inputs[2]{};
    for (int i = 0; i < 2; ++i) {
        inputs[i].type = INPUT_KEYBOARD;
        inputs[i].ki.wVk = VK_TAB;
        inputs[i].ki.dwFlags = i == 1 ? KEYEVENTF_KEYUP : 0;
        inputs[i].ki.dwExtraInfo = InputMarker;
    }
    return SendInput(2, inputs, sizeof(INPUT)) == 2;
}

}
