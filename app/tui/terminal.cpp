#include "tui/terminal.hpp"

#include <cstdio>
#include <cstring>

#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace gfg::tui {

Terminal::~Terminal() { close(); }

#if defined(_WIN32)

bool Terminal::open() {
    if (open_) return true;
    in_ = GetStdHandle(STD_INPUT_HANDLE);
    out_ = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD inMode = 0, outMode = 0;
    if (!GetConsoleMode(in_, &inMode) || !GetConsoleMode(out_, &outMode)) return false;  // not a console
    oldInMode_ = inMode;
    oldOutMode_ = outMode;
    oldCp_ = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleMode(out_, outMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN);
    SetConsoleMode(in_, (inMode | ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS) &
                            ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_QUICK_EDIT_MODE | ENABLE_MOUSE_INPUT));
    open_ = true;
    write("\x1b[?1049h\x1b[?25l\x1b[2J");
    return true;
}

void Terminal::close() {
    if (!open_) return;
    write("\x1b[0m\x1b[?25h\x1b[?1049l");
    SetConsoleMode(in_, oldInMode_);
    SetConsoleMode(out_, oldOutMode_);
    SetConsoleOutputCP(oldCp_);
    open_ = false;
}

void Terminal::size(int& cols, int& rows) const {
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        cols = info.srWindow.Right - info.srWindow.Left + 1;
        rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    } else {
        cols = 120;
        rows = 40;
    }
}

bool Terminal::poll(KeyEvent& ev) {
    ev = KeyEvent{};
    if (!open_) return false;
    for (;;) {
        DWORD n = 0;
        if (!GetNumberOfConsoleInputEvents(in_, &n) || n == 0) return false;
        INPUT_RECORD rec{};
        DWORD read = 0;
        if (!ReadConsoleInputW(in_, &rec, 1, &read) || read == 0) return false;
        if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
            ev.key = Key::Resize;
            return true;
        }
        if (rec.EventType != KEY_EVENT || !rec.Event.KeyEvent.bKeyDown) continue;
        const auto& k = rec.Event.KeyEvent;
        switch (k.wVirtualKeyCode) {
            case VK_UP: ev.key = Key::Up; return true;
            case VK_DOWN: ev.key = Key::Down; return true;
            case VK_LEFT: ev.key = Key::Left; return true;
            case VK_RIGHT: ev.key = Key::Right; return true;
            case VK_RETURN: ev.key = Key::Enter; return true;
            case VK_ESCAPE: ev.key = Key::Escape; return true;
            case VK_TAB: ev.key = Key::Tab; return true;
            case VK_BACK: ev.key = Key::Backspace; return true;
            default: break;
        }
        const wchar_t c = k.uChar.UnicodeChar;
        if (c >= 32 && c < 127) {
            ev.key = Key::Char;
            ev.ch = static_cast<char>(c);
            return true;
        }
    }
}

void Terminal::write(const std::string& s) {
    if (s.empty()) return;
    DWORD written = 0;
    HANDLE h = out_ ? static_cast<HANDLE>(out_) : GetStdHandle(STD_OUTPUT_HANDLE);
    WriteConsoleA(h, s.data(), static_cast<DWORD>(s.size()), &written, nullptr);
}

#else  // POSIX

bool Terminal::open() {
    if (open_) return true;
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return false;
    termios t{};
    if (tcgetattr(STDIN_FILENO, &t) != 0) return false;
    static_assert(sizeof(termios) <= sizeof(termiosBuf_), "termios buffer too small");
    std::memcpy(termiosBuf_, &t, sizeof(t));
    termiosSaved_ = true;
    t.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    open_ = true;
    write("\x1b[?1049h\x1b[?25l\x1b[2J");
    return true;
}

void Terminal::close() {
    if (!open_) return;
    write("\x1b[0m\x1b[?25h\x1b[?1049l");
    if (termiosSaved_) {
        termios t{};
        std::memcpy(&t, termiosBuf_, sizeof(t));
        tcsetattr(STDIN_FILENO, TCSANOW, &t);
    }
    open_ = false;
}

void Terminal::size(int& cols, int& rows) const {
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
        cols = ws.ws_col;
        rows = ws.ws_row;
    } else {
        cols = 120;
        rows = 40;
    }
}

bool Terminal::poll(KeyEvent& ev) {
    ev = KeyEvent{};
    unsigned char c = 0;
    if (::read(STDIN_FILENO, &c, 1) != 1) return false;
    if (c == 27) {
        unsigned char seq[2] = {0, 0};
        if (::read(STDIN_FILENO, &seq[0], 1) != 1) { ev.key = Key::Escape; return true; }
        if (::read(STDIN_FILENO, &seq[1], 1) != 1) { ev.key = Key::Escape; return true; }
        if (seq[0] == '[') {
            switch (seq[1]) {
                case 'A': ev.key = Key::Up; return true;
                case 'B': ev.key = Key::Down; return true;
                case 'C': ev.key = Key::Right; return true;
                case 'D': ev.key = Key::Left; return true;
                default: break;
            }
        }
        ev.key = Key::Escape;
        return true;
    }
    if (c == '\r' || c == '\n') { ev.key = Key::Enter; return true; }
    if (c == '\t') { ev.key = Key::Tab; return true; }
    if (c == 127 || c == 8) { ev.key = Key::Backspace; return true; }
    if (c >= 32 && c < 127) { ev.key = Key::Char; ev.ch = static_cast<char>(c); return true; }
    return false;
}

void Terminal::write(const std::string& s) {
    size_t off = 0;
    while (off < s.size()) {
        const ssize_t n = ::write(STDOUT_FILENO, s.data() + off, s.size() - off);
        if (n <= 0) break;
        off += static_cast<size_t>(n);
    }
}

#endif

}  // namespace gfg::tui
