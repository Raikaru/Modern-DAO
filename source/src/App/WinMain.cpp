// The original translation unit of the WinMain object 0x00416AC0..0x00416D60.
// Proven separate from PlatformWin32.cpp by GOG .CRT$XCU (PlatformWin32 has 4 key text map initializers +
// 12 zero slots at [48..63]; WinMain has 2 infinity initializers + 2 zero slots at [64..67]) and by .text order
// (PlatformWin32::`scalar deleting destructor' 0x00416AA0 ends PlatformWin32, followed by std::string::c_str
// 0x00416AC0 + WinMain 0x00416AD0).

#include "PCH/AppPCH.h"
#include "Math/MathEpsilon.h"
#include "Math/MathPi.h"
#include <limits>
#include "Eclipse/PlatformWin32.h"
#include "EclipseGame.h"
#include "Multithreading/ThreadManager.h"
#include "Gff4/FlatFile.h"
#include <windows.h>
#include "Port/ApplicationProvider.h"
#include "Port/FileProvider.h"
#include "Port/LocationProvider.h"

// FUNCTION: 0x00416AD0
int __stdcall WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nShowCmd)
{
    unsigned int restart;
    int result;
    result = -1;
    restart = 0;
    int hasUpdate = 0;
    ECBase::ECString updateArgs(L"");
    const auto directory = ::dao::port::paths::parentDirectory(::dao::port::paths::executable());
    if (!directory.empty())
        ::dao::port::files::setWorkingDirectory(directory.c_str());

    auto mutex = ::dao::port::openMutex(L"dragonage");
    if (mutex && mutex->tryLock())
    {
        Eclipse::PlatformWin32 *platform =
            new Eclipse::PlatformWin32(hInstance, LoadIconW(hInstance, MAKEINTRESOURCEW(106)), nShowCmd);
        if (platform != 0)
        {
            if (Multithreading::ThreadManager::Create())
            {
                EclipseGame *game = EclipseGame::Create(platform);
                if (game != 0)
                {
                    result = game->Run(ECBase::ECString(lpCmdLine));
                    hasUpdate = game->hasPendingUpdate;
                    restart = game->restartRequested;
                    if (hasUpdate != 0)
                        updateArgs = game->updateArguments;
                    EclipseGame::Destroy();
                }
                Multithreading::ThreadManager::Destroy();
            }
            delete platform;
        }
        mutex->unlock();
        mutex.reset();
        if (restart != 0)
        {
            if (hasUpdate != 0)
            {
                ::dao::port::replaceProcess("DAUpdater.exe", updateArgs.ToNarrow().c_str());
            }
            else
                ::dao::port::replaceProcess("DragonAge.exe", "-autoload");
        }
        return result;
    }
    return -1;
}

float DAT_00c1d3d8 = std::numeric_limits<float>::infinity();
double DAT_00c1d3d0 = std::numeric_limits<double>::infinity();

// FUNCTION: 0x00ACE380 `dynamic initializer for 'DAT_00c1d3d8''
// FUNCTION: 0x00ACE390 `dynamic initializer for 'DAT_00c1d3d0''
