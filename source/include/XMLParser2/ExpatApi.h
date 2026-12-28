#pragma once
#if defined(DAO_LINUX_ENGINE)
#include "expat_wide.h"
#else

// The engine links Expat statically and receives UTF-16 text in its callbacks.
#define XML_STATIC
#define XML_UNICODE
#define XML_UNICODE_WCHAR_T
#include <expat.h>
#endif
