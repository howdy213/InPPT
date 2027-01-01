#include <windows.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <cwchar>

// ------------------------------------------------------------
// 获取当前模块所在目录（带尾部反斜杠）
// ------------------------------------------------------------
std::wstring GetModulePath() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0) return L"";
    std::wstring path(buf, n);
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    return path.substr(0, pos + 1);
}

// ------------------------------------------------------------
// 从完整路径中提取文件名
// ------------------------------------------------------------
std::wstring GetFileName(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

// ------------------------------------------------------------
// 按进程名获取所有 PID（不区分大小写）
// ------------------------------------------------------------
std::vector<DWORD> GetPidsByName(const std::wstring& processName) {
    std::vector<DWORD> pids;
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE) return pids;

    PROCESSENTRY32 pe32{};
    pe32.dwSize = sizeof(pe32);

    if (Process32First(hSnapshot, &pe32)) {
        do {
            if (_wcsicmp(pe32.szExeFile, processName.c_str()) == 0) {
                pids.push_back(pe32.th32ProcessID);
            }
        } while (Process32Next(hSnapshot, &pe32));
    }
    CloseHandle(hSnapshot);
    return pids;
}

bool IsProcessRunning(const std::wstring& name) {
    return !GetPidsByName(name).empty();
}

// ------------------------------------------------------------
// 启动指定程序（workDir 为空则继承当前工作目录）
// ------------------------------------------------------------
bool LaunchProgram(const std::wstring& exePath, const std::wstring& workDir) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);

    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = L"\"" + exePath + L"\"";
    cmdLine.push_back(L'\0');

    BOOL ok = CreateProcessW(
        nullptr, cmdLine.data(),
        nullptr, nullptr,
        FALSE, 0,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si, &pi
    );

    if (!ok) return false;

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// ------------------------------------------------------------
// 关闭指定进程名的所有实例：
// 1) 先给它们的可见窗口发 WM_CLOSE
// 2) 最多等 3 秒
// 3) 仍存在的直接 TerminateProcess
// ------------------------------------------------------------
struct EnumCtx {
    const std::vector<DWORD>* pids;
};

BOOL CALLBACK EnumWindowsPostClose(HWND hwnd, LPARAM lParam) {
    EnumCtx* ctx = reinterpret_cast<EnumCtx*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    for (DWORD p : *ctx->pids) {
        if (p == pid) {
            if (IsWindowVisible(hwnd)) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            break;
        }
    }
    return TRUE;
}

void StopProgramByName(const std::wstring& processName) {
    std::vector<DWORD> pids = GetPidsByName(processName);
    if (pids.empty()) return;

    EnumCtx ctx{ &pids };
    EnumWindows(EnumWindowsPostClose, reinterpret_cast<LPARAM>(&ctx));

    for (int i = 0; i < 30; ++i) {
        Sleep(100);
        if (GetPidsByName(processName).empty()) return;
    }

    for (DWORD pid : GetPidsByName(processName)) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) {
            TerminateProcess(h, 0);
            CloseHandle(h);
        }
    }
}

// ------------------------------------------------------------
// 关闭指定进程名的所有实例 —— 但排除自己（防止把自己也杀掉）
// ------------------------------------------------------------
void StopProgramByNameExcludingSelf(const std::wstring& processName) {
    const DWORD myPid = GetCurrentProcessId();

    auto getOthers = [&]() {
        std::vector<DWORD> v;
        for (DWORD p : GetPidsByName(processName)) {
            if (p != myPid) v.push_back(p);
        }
        return v;
    };

    std::vector<DWORD> others = getOthers();
    if (others.empty()) return;

    // 1) 优雅关闭
    EnumCtx ctx{ &others };
    EnumWindows(EnumWindowsPostClose, reinterpret_cast<LPARAM>(&ctx));

    // 2) 最多等 3 秒
    for (int i = 0; i < 30; ++i) {
        Sleep(100);
        if (getOthers().empty()) return;
    }

    // 3) 强杀仍存在的实例
    for (DWORD pid : getOthers()) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) {
            TerminateProcess(h, 0);
            CloseHandle(h);
        }
    }
}

// ------------------------------------------------------------
// 入口
// ------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // ---------- 单实例互斥锁 ----------
    const std::wstring mutexName = L"Local\\InkeysWatcher_SingleInstance_Mutex";
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
    if (hMutex == nullptr) {
        return 0; // 创建失败，直接退出
    }

    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        int result = MessageBoxW(
            nullptr,
            L"检测到程序已有实例正在运行。\n\n"
            L"· 点击【确定】：关闭已存在的实例并退出本次启动。\n"
            L"· 点击【取消】：取消本次启动（保留已存在的实例）。",
            L"程序已在运行",
            MB_OKCANCEL | MB_ICONWARNING
        );

        if (result == IDOK) {
            // 关闭已存在的同名实例（排除自己）
            wchar_t buf[MAX_PATH];
            DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
            if (n > 0) {
                std::wstring selfName = GetFileName(std::wstring(buf, n));
                StopProgramByNameExcludingSelf(selfName);
            }
        }

        // 无论 OK 还是 Cancel，本次启动都不继续
        CloseHandle(hMutex);
        return 0;
    }

    // ---------- 配置区 ----------
    const std::wstring targetProcess  = L"wpp.exe";                 // 检测的进程
    const std::wstring moduleDir      = GetModulePath();            // 当前 exe 所在目录
    const std::wstring programToStart = moduleDir + L"Inkeys.exe";  // 同目录下的 Inkeys.exe
    const std::wstring targetToStop   = GetFileName(programToStart);
    const DWORD checkIntervalMs = 2000;
    // -----------------------------

    bool prevRunning = false;

    while (true) {
        bool running = IsProcessRunning(targetProcess);

        if (running && !prevRunning) {
            LaunchProgram(programToStart, moduleDir);
        } else if (!running && prevRunning) {
            StopProgramByName(targetToStop);
        }

        prevRunning = running;
        Sleep(checkIntervalMs);
    }

    // 理论上不会执行到这里
    ReleaseMutex(hMutex);
    CloseHandle(hMutex);
    return 0;
}