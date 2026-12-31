#pragma once
namespace dao::port
{
Application &application();
ProcessLock openMutex(const wchar_t *);
bool replaceProcess(const char *, const char *);
} // namespace dao::port
