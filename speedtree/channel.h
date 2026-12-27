#pragma once
#include "protocol.h"

namespace dao_tree
{
// The parent controls the exact path and inherits only the three worker
// handles. Closing the parent write end sends EOF even on abnormal game exit.
class Channel
{
    Handle process;
    Handle send;
    Handle receive;

    static std::wstring WorkerPath()
    {
        wchar_t exe[32768];
        DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
        Require(n && n < std::size(exe), "Cannot determine game directory");
        std::wstring path(exe, n);
        auto slash = path.find_last_of(L"\\/");
        Require(slash != std::wstring::npos, "No game directory");
        path.resize(slash + 1);
        return path + L"dao-speedtree-x86.exe";
    }

    struct Attributes
    {
        std::vector<Byte> storage;
        PPROC_THREAD_ATTRIBUTE_LIST list;
        Attributes()
        {
            SIZE_T size = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
            Require(size != 0, "Cannot size worker handle list");
            storage.resize(size);
            list = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
            Require(InitializeProcThreadAttributeList(list, 1, 0, &size) != FALSE, "Worker handle list");
        }
        ~Attributes() { DeleteProcThreadAttributeList(list); }
    };

public:
    Channel()
    {
        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        Handle input, output, errors;
        Require(CreatePipe(input.Receive(), send.Receive(), &sa, 65536) &&
                SetHandleInformation(send.Get(), HANDLE_FLAG_INHERIT, 0) &&
                CreatePipe(receive.Receive(), output.Receive(), &sa, 65536) &&
                SetHandleInformation(receive.Get(), HANDLE_FLAG_INHERIT, 0),
                "Cannot create SpeedTree pipes");
        errors.Reset(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        Require(errors.Get() != INVALID_HANDLE_VALUE, "Cannot create child error stream");

        HANDLE handles[] = {input.Get(), output.Get(), errors.Get()};
        Attributes attributes;
        Require(UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                           handles, sizeof(handles), nullptr, nullptr) != FALSE,
                "Cannot restrict SpeedTree worker handle inheritance");
        STARTUPINFOEXW info{};
        info.StartupInfo.cb = sizeof(info);
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.StartupInfo.hStdInput = input.Get();
        info.StartupInfo.hStdOutput = output.Get();
        info.StartupInfo.hStdError = errors.Get();
        info.lpAttributeList = attributes.list;
        const auto path = WorkerPath();
        std::wstring command = L"\"" + path + L"\" --stdio";
        PROCESS_INFORMATION child{};
        if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE,
                            EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                            nullptr, nullptr, &info.StartupInfo, &child)) {
            throw std::runtime_error("Cannot launch dao-speedtree-x86.exe next to the application. Win32 error " +
                                     std::to_string(GetLastError()));
        }
        process.Reset(child.hProcess);
        CloseHandle(child.hThread);
    }

    ~Channel()
    {
        send.Reset();
        receive.Reset();
        WaitForSingleObject(process.Get(), 2000);
    }

    Packet Call(Request op, Word id = 0, Packet body = {})
    {
        Message request{op, id, std::move(body)};
        request.Send(send.Get());
        Message reply{};
        Require(reply.Receive(receive.Get()), "SpeedTree worker unavailable. Check Win32 DLLs and VC80 CRT.");
        if (reply.op == Request::Error)
            throw std::runtime_error(reply.body.Text());
        Require(reply.op == op && reply.object == id, "Mismatched SpeedTree response");
        return std::move(reply.body);
    }
};
} // namespace dao_tree
