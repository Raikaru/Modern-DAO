// No mixer is linked. Let the engine follow its ordinary audio initialization failure path.
#include <fmod_event.hpp>
#include "offline_audio.inl"

extern "C" FMOD_RESULT F_API FMOD_Memory_Initialize(void *, int, FMOD_MEMORY_ALLOCCALLBACK,
                                                    FMOD_MEMORY_REALLOCCALLBACK, FMOD_MEMORY_FREECALLBACK,
                                                    FMOD_MEMORY_TYPE)
{
    return FMOD_ERR_UNSUPPORTED;
}
extern "C" FMOD_RESULT F_API FMOD_Memory_GetStats(int *used, int *peak)
{
    if (used)
        *used = 0;
    if (peak)
        *peak = 0;
    return FMOD_ERR_UNINITIALIZED;
}
extern "C" FMOD_RESULT F_API FMOD_EventSystem_Create(FMOD_EVENTSYSTEM **events)
{
    if (events)
        *events = nullptr;
    fputs("FMOD unavailable, continuing with sound disabled.\n", stderr);
    return FMOD_ERR_UNSUPPORTED;
}
