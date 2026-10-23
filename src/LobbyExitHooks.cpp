extern "C"
{
    extern void* hbcLobbyOriginalLeave;
    void hbcLobbyBeforeLeave(void* object);

    // Native 4BAE40 takes its object in EAX, with no stack arguments. The helper
    // must not change its inputs, flags, stack cleanup or return value.
    __attribute__((naked)) void hbcLobbyLeaveHook()
    {
        __asm__ volatile("pushfl; pushal; push 28(%esp); call _hbcLobbyBeforeLeave; add $4,%esp;"
                         "popal; popfl; jmp *_hbcLobbyOriginalLeave;");
    }
}
