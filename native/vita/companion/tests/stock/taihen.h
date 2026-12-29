// Linux simulator only. The upstream video option is outside this test.
#pragma once
static int taiLoadStartKernelModule(const char *name, int argc, void *args, int flags)
{
    (void)name; (void)argc; (void)args; (void)flags;
    return -1;
}
