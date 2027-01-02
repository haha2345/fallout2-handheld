#ifndef SAVE_MUSIC_POLICY_H_
#define SAVE_MUSIC_POLICY_H_

namespace fallout {

// Whether a save operation should pause background music for its duration.
// Manual/menu saves pause music as before; background autosaves pass
// keepMusicPlaying=true so multi-second SD writes do not mute the soundtrack.
constexpr bool saveShouldPauseMusic(bool keepMusicPlaying)
{
    return !keepMusicPlaying;
}

} // namespace fallout

#endif // SAVE_MUSIC_POLICY_H_
