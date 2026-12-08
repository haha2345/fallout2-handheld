#ifndef FALLOUT_AUTOSAVE_RING_H_
#define FALLOUT_AUTOSAVE_RING_H_

namespace fallout {

enum class AutoSaveReason {
    MapEnter,
    PostCombat,
    AppBackground,
};

// Initializes the 5-slot circular autosave ring state from existing slots
// and clears any stale pending autosave request from a prior session.
void autosaveRingInit();

// Queues a deferred autosave to run at the end of mainLoop() once all script
// requests, dialogs, combat, animations, and modal UI have settled.
void autosaveRingRequest(AutoSaveReason reason);

// Processes any deferred autosave request when engine state is safe.
void autosaveRingTick();

// Immediately attempts an autosave if all safety gates pass (used for
// AppBackground where the process may be suspended before the next frame).
void autosaveRingTrigger(AutoSaveReason reason);

} // namespace fallout

#endif /* FALLOUT_AUTOSAVE_RING_H_ */
