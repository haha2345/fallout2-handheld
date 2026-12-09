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

// Marks recent user input or active gameplay/animation progress so smart idle
// power-saving keeps full 60 FPS during active travel or transitions.
void fpsLimiterNotifyInput();
void fpsLimiterNotifyActivity();

} // namespace fallout

#endif /* FPS_LIMITER_H */
