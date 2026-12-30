#pragma once

#include <chrono>
#include <string>

class Renderer;

// One sample per completed game presentation. Simulation time, auxiliary
// cameras and screenshots can all advance independently of this clock.
class FrameRateDisplay {
public:
    using Clock = std::chrono::steady_clock;

    void Enable(bool enabled) {
        if (enabled != m_enabled) {
            Reset();
            m_enabled = enabled;
        }
    }
    bool Enabled() const { return m_enabled; }
    void Reset();
    void Draw(Renderer&, int width, int height, bool paused, bool vulkan);
    void Presented() {
        if (m_enabled && m_pending) PresentedAt(Clock::now());
    }

    // Separate the presentation boundary from drawing and from the clock
    // source so that a missed or repeated presentation cannot count twice.
    void Prepare(int width, int height, bool paused, bool vulkan);
    void PresentedAt(Clock::time_point time);
    const std::string& Label() const { return m_label; }

private:
    bool m_enabled = false, m_pending = false, m_paused = false, m_vulkan = false;
    int m_width = 0, m_height = 0;
    bool m_started = false;
    Clock::time_point m_start{};
    unsigned m_intervals = 0;
    std::string m_label;
};
