#pragma once
// Crash reports in the play log: on a crash (an access violation, an
// uncaught exception, abort), the log gets what happened, the step of the
// frame the game was in, and on Windows the call stack with function names
// and lines from the debug build's symbols. For bug reports: the log is
// written line by line, so it survives the crash.

namespace jddvd::crash {

// Installs the handlers (once, at start).
void install();

// Marks the step of the frame the game is in while it lives (nested steps
// restore the outer one).
class Step {
public:
    explicit Step(const char* name) noexcept;
    ~Step();
    Step(const Step&) = delete;
    Step& operator=(const Step&) = delete;

private:
    const char* outer_;
};

// The innermost step, or "" outside any.
[[nodiscard]] const char* current() noexcept;

} // namespace jddvd::crash
