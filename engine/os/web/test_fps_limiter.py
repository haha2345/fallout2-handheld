"""A slow browser frame must still return control for paint and input."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FrameYieldTest(unittest.TestCase):
    def test_fast_and_slow_frames(self):
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('A C++ compiler is required')
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            (directory / 'SDL.h').write_text('''#pragma once
#include <cstdint>
using Uint32 = uint32_t;
using Uint64 = uint64_t;
struct SDL_Window;
struct SDL_Surface;
struct SDL_Renderer;
struct SDL_Texture;
unsigned int SDL_GetTicks();
Uint64 SDL_GetPerformanceCounter();
Uint64 SDL_GetPerformanceFrequency();
void SDL_Delay(unsigned int);
''')
            (directory / 'emscripten.h').write_text('void emscripten_sleep(unsigned int);\n')
            (directory / 'check.cc').write_text('''#include "fps_limiter.h"
#include "settings.h"
#include <initializer_list>
static unsigned int ticks;
static int delays, yields;
static unsigned int slept;
unsigned int SDL_GetTicks() { return ticks; }
Uint64 SDL_GetPerformanceCounter() { return static_cast<Uint64>(ticks) * 1000ULL; }
Uint64 SDL_GetPerformanceFrequency() { return 1000000ULL; }
void SDL_Delay(unsigned int ms) { ++delays; slept += ms; ticks += ms; }
void emscripten_sleep(unsigned int ms) { ++yields; slept += ms; }
namespace fallout {
Settings settings;
void perfMonitorSleep(unsigned int) {}
}
int main() {
    fallout::FpsLimiter limiter(60);
    for (unsigned int duration : {5u, 17u, 25u, 100u}) {
        ticks = 0; delays = yields = 0; slept = 0;
        fallout::fpsLimiterNotifyInput();
        limiter.mark();
        ticks = duration;
        limiter.throttle();
        if (duration < 16) {
            if (delays < 1 || yields != 0 || slept != 17 - duration) return 1;
        } else {
#ifdef __EMSCRIPTEN__
            if (delays != 0 || yields != 1 || slept != 0) return 2;
#else
            if (delays != 0 || yields != 0) return 3;
#endif
        }
    }
    // Idle power-saving stays at 60 FPS at 4s, drops to 30 FPS (33.33ms) after 8s
    // without activity, and fpsLimiterNotifyActivity() restores full 60 FPS (16.67ms).
    fallout::settings.handheld.idle_power_saver = true;
    ticks = 4000; delays = yields = 0; slept = 0;
    limiter.mark();
    ticks = 4010;
    limiter.throttle();
    if (delays < 1 || yields != 0 || slept != 7) return 4;
    ticks = 9000; delays = yields = 0; slept = 0;
    limiter.mark();
    ticks = 9010;
    limiter.throttle();
    if (delays < 1 || yields != 0 || slept != 23) return 5;
    ticks = 10000;
    fallout::fpsLimiterNotifyActivity();
    delays = yields = 0; slept = 0;
    limiter.mark();
    ticks = 10010;
    limiter.throttle();
    if (delays < 1 || yields != 0 || slept != 7) return 6;
    return 0;
}
''')
            for web in (False, True):
                with self.subTest(web=web):
                    executable = directory / ('web-check' if web else 'native-check')
                    command = [compiler, '-std=c++17', '-I' + str(directory), '-I' + str(ROOT / 'src')]
                    if web:
                        command.append('-D__EMSCRIPTEN__')
                    command += [str(ROOT / 'src/fps_limiter.cc'), str(directory / 'check.cc'), '-o', str(executable)]
                    subprocess.run(command, check=True, capture_output=True, text=True)
                    subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    unittest.main()
