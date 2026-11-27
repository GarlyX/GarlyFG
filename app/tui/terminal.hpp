#pragma once
// Raw terminal access: VT/ANSI output, non-blocking key input, size queries.
// Windows (conhost / Windows Terminal) and POSIX terminals are supported.

#include <string>

namespace gfg::tui {

enum class Key { None, Up, Down, Left, Right, Enter, Escape, Tab, Backspace, Char, Resize };

struct KeyEvent {
    Key key = Key::None;
    char ch = 0;  // for Key::Char (ASCII, lower/upper as typed)
};

class Terminal {
public:
    Terminal() = default;
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    bool open();   // alternate screen, hidden cursor, raw input
    void close();  // restore everything
    bool isOpen() const { return open_; }

    void size(int& cols, int& rows) const;
    bool poll(KeyEvent& ev);  // non-blocking
    void write(const std::string& s);

private:
    bool open_ = false;
#if defined(_WIN32)
    void* in_ = nullptr;
    void* out_ = nullptr;
    unsigned long oldInMode_ = 0, oldOutMode_ = 0;
    unsigned int oldCp_ = 0;
#else
    bool termiosSaved_ = false;
    char termiosBuf_[128] = {};
#endif
};

}  // namespace gfg::tui
