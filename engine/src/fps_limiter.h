#ifndef FPS_LIMITER_H
#define FPS_LIMITER_H

namespace fallout {

class FpsLimiter {
public:
    FpsLimiter(unsigned int fps = 60);
    void mark();
    void throttle() const;

private:
    const unsigned int _fps;
    unsigned int _ticks;
};

// Marks recent user input activity so smart idle power-saving keeps full 60 FPS.
void fpsLimiterNotifyInput();

} // namespace fallout

#endif /* FPS_LIMITER_H */
