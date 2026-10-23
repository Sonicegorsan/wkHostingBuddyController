// The generator's second stack argument and the loader's EAX are native
// filename contracts. Preserve all other registers, flags and callee cleanup.
extern "C"
{
    extern void *hbcMapOriginalGenerateFile, *hbcMapOriginalReadFile;
    extern void* hbcMapOriginalGeneratePng;
    const char* hbcMapForecastPath(const char* original);

    __attribute__((naked)) void hbcMapGenerateFileHook()
    {
        __asm__ volatile("pushfl; pushal; push 44(%esp); call _hbcMapForecastPath; add $4,%esp;"
                         "mov %eax,44(%esp); popal; popfl; jmp *_hbcMapOriginalGenerateFile;");
    }

    __attribute__((naked)) void hbcMapReadFileHook()
    {
        __asm__ volatile("pushfl; pushal; push 28(%esp); call _hbcMapForecastPath; add $4,%esp;"
                         "mov %eax,28(%esp); popal; popfl; jmp *_hbcMapOriginalReadFile;");
    }

    // PNG generation has the same filename slot, but fifteen stack arguments.
    __attribute__((naked)) void hbcMapGeneratePngHook()
    {
        __asm__ volatile("pushfl; pushal; push 44(%esp); call _hbcMapForecastPath; add $4,%esp;"
                         "mov %eax,44(%esp); popal; popfl; jmp *_hbcMapOriginalGeneratePng;");
    }
}
