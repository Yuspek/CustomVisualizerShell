#include "ShellCore.h"
#include <iostream>
#include <sstream>
#include <algorithm>
#include <direct.h>
#include <iomanip>
#include <tlhelp32.h>
#include <fstream>
#include <chrono>
#include <ctime>

ShellCore::ShellCore() : m_running(true), m_onProcessCreated(nullptr), m_onJobCommand(nullptr), m_startSuspended(false), m_hConsole(NULL) {
    // initConsoleWindow() çağrısı kaldırıldı: Artık konsol penceresi yok (FreeConsole),
    // terminal gömülü GUI EDIT kontrolünde çalışıyor.
}


ShellCore::~ShellCore() {}

void ShellCore::run() {
    m_running = true;

    std::cout << "=======================================================================\n";
    std::cout << "  SpecTer v1.0 (Milestone 1-3 Entegre: ShellCore + JobManager + Profiler)\n";
    std::cout << "  İpucu: 'help' yazarak tüm komutları ve modül mimarisini görebilirsiniz.\n";
    std::cout << "=======================================================================\n\n";

    while (m_running) {
        std::string currentDir = getCurrentWorkingDirectory();
        std::cout << "SpecTer [" << currentDir << "]> ";

        std::string inputLine;
        if (!std::getline(std::cin, inputLine)) {
            break; // EOF veya stdin kapandi
        }

        // Boş satırları atla
        if (inputLine.empty()) {
            continue;
        }

        // Komut geçmişine kaydet & Audit Log yaz
        m_history.push_back(inputLine);
        writeAuditLog("CMD: " + inputLine);

        // Komut satırını tokenlarına ayır
        std::vector<std::string> args = parseCommand(inputLine);
        if (args.empty()) {
            continue;
        }

        // ⏱️ 'time <komut>' Süreç Zaman Ölçer (Benchmark) Kontrolü
        if (args[0] == "time" && args.size() > 1) {
            LARGE_INTEGER freq, start, end;
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&start);

            std::string subCmdLine = inputLine.substr(5);
            std::vector<std::string> subArgs(args.begin() + 1, args.end());

            if (!executeBuiltIn(subArgs)) {
                ProcessInfo procInfo = launchProcess(subCmdLine, m_startSuspended);
                if (procInfo.success) {
                    if (!procInfo.stdOutput.empty()) std::cout << procInfo.stdOutput;
                    if (!procInfo.stdError.empty()) std::cerr << "[STDERR]: " << procInfo.stdError;
                    if (procInfo.hProcess != NULL) CloseHandle(procInfo.hProcess);
                    if (procInfo.hThread != NULL) CloseHandle(procInfo.hThread);
                }
            }

            QueryPerformanceCounter(&end);
            double elapsedMs = static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / freq.QuadPart;
            std::cout << "\n[⏱️ Süreç Çalışma Süresi (Benchmark): " << std::fixed << std::setprecision(2) << elapsedMs << " ms]\n\n";
            continue;
        }

        // Dahili (Built-in) komut kontrolü
        if (executeBuiltIn(args)) {
            continue;
        }

        // Harici (External) süreç baslatma
        // m_startSuspended: JobManager sandbox aktifken true, hook ile Job atandıktan sonra ResumeThread yapılır
        ProcessInfo procInfo = launchProcess(inputLine, m_startSuspended);

        if (procInfo.success) {
            // STDOUT ciktisini ekrana yazdir
            if (!procInfo.stdOutput.empty()) {
                std::cout << procInfo.stdOutput;
            }

            // STDERR ciktisini ekrana yazdir
            if (!procInfo.stdError.empty()) {
                std::cerr << "[STDERR]: " << procInfo.stdError;
            }

            std::cout << "\n[Process Exited with Code: " << procInfo.exitCode << " | PID: " << procInfo.dwProcessId << "]\n\n";

            // Process & Thread Handle'larini kapat (Resource cleanup)
            if (procInfo.hProcess != NULL) CloseHandle(procInfo.hProcess);
            if (procInfo.hThread != NULL) CloseHandle(procInfo.hThread);
        } else {
            std::cerr << "[ShellCore HATA]: Surec baslatilamadi! " << procInfo.stdError << "\n\n";
        }
    }

    std::cout << "SpecTer kapatılıyor. Hoşçakalın!\n";
}

std::vector<std::string> ShellCore::parseCommand(const std::string& input) {
    std::vector<std::string> tokens;
    std::string currentToken;
    bool inDoubleQuotes = false;
    bool inSingleQuotes = false;

    for (size_t i = 0; i < input.length(); ++i) {
        char c = input[i];

        if (c == '"' && !inSingleQuotes) {
            inDoubleQuotes = !inDoubleQuotes;
        } else if (c == '\'' && !inDoubleQuotes) {
            inSingleQuotes = !inSingleQuotes;
        } else if ((c == ' ' || c == '\t') && !inDoubleQuotes && !inSingleQuotes) {
            if (!currentToken.empty()) {
                tokens.push_back(currentToken);
                currentToken.clear();
            }
        } else {
            currentToken += c;
        }
    }

    if (!currentToken.empty()) {
        tokens.push_back(currentToken);
    }

    return tokens;
}

// Klasor ve icerigini ozyineli (recursive) silme yardimcisi
static bool deleteDirectoryRecursively(const std::string& path) {
    std::string search = path + "\\*";
    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(search.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return false;
    do {
        std::string name = fd.cFileName;
        if (name == "." || name == "..") continue;
        std::string fullPath = path + "\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            deleteDirectoryRecursively(fullPath);
        } else {
            DeleteFileA(fullPath.c_str());
        }
    } while (FindNextFileA(hFind, &fd));
    FindClose(hFind);
    return RemoveDirectoryA(path.c_str()) != 0;
}

bool ShellCore::executeBuiltIn(const std::vector<std::string>& args) {
    if (args.empty()) return false;

    std::string cmd = args[0];
    std::transform(cmd.begin(), cmd.end(), cmd.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    if (cmd == "exit" || cmd == "quit") {
        m_running = false;
        return true;
    }

    if (cmd == "sysinfo" || cmd == "systeminfo") {
        printSysInfo();
        return true;
    }

    if (cmd == "ps" || cmd == "procs" || cmd == "processes") {
        std::string filter = (args.size() > 1) ? args[1] : "";
        printProcessList(filter);
        return true;
    }

    if (cmd == "kill" || cmd == "taskkill") {
        if (args.size() < 2) {
            std::cerr << "[kill HATA]: PID belirtilmedi. Kullanım: kill <PID>\n";
        } else {
            try {
                DWORD pid = static_cast<DWORD>(std::stoul(args[1]));
                killProcessByPID(pid);
            } catch (...) {
                std::cerr << "[kill HATA]: Geçersiz PID sayısı: " << args[1] << "\n";
            }
        }
        return true;
    }

    if (cmd == "attach") {
        if (args.size() < 2) {
            std::cerr << "[attach HATA]: Hedef PID veya süreç adı belirtilmedi.\n";
            std::cerr << "  Kullanım: attach <PID>  veya  attach <süreç_adı>  veya  attach self\n";
            std::cerr << "  Örnek   : attach notepad  |  attach 1234  |  ps notepad\n";
        } else {
            attachToProcess(args[1]);
        }
        return true;
    }

    if (cmd == "detach") {
        detachFromProcess();
        return true;
    }

    if (cmd == "history") {
        printHistory();
        return true;
    }

    if (cmd == "report" || cmd == "export") {
        std::string filename = (args.size() > 1) ? args[1] : "specter_report.txt";
        exportReport(filename);
        return true;
    }

    if (cmd == "time" || cmd == "date") {
        SYSTEMTIME st;
        GetLocalTime(&st);
        std::cout << "\n  [Sistem Zamani] : "
                  << std::setfill('0') << std::setw(2) << st.wDay << "."
                  << std::setfill('0') << std::setw(2) << st.wMonth << "."
                  << st.wYear << "  "
                  << std::setfill('0') << std::setw(2) << st.wHour << ":"
                  << std::setfill('0') << std::setw(2) << st.wMinute << ":"
                  << std::setfill('0') << std::setw(2) << st.wSecond << "\n\n";
        return true;
    }


    // Sürücü değiştirme: c:, d:, e: vb.
    if (cmd.length() == 2 && std::isalpha(static_cast<unsigned char>(cmd[0])) && cmd[1] == ':') {
        std::string drivePath = cmd + "\\";
        if (SetCurrentDirectoryA(drivePath.c_str())) {
            std::cout << "Mevcut Dizin: " << getCurrentWorkingDirectory() << "\n";
        } else {
            std::cerr << "[HATA]: Surucu degistirilemedi: " << cmd << "\n";
        }
        return true;
    }

    // cd / chdir : Dizin değiştirme
    if (cmd == "cd" || cmd == "chdir") {
        if (args.size() < 2) {
            std::cout << "Mevcut Dizin: " << getCurrentWorkingDirectory() << "\n";
            return true;
        }

        std::string target;
        size_t startIdx = 1;
        if ((args[1] == "/d" || args[1] == "/D" || args[1] == "-d") && args.size() >= 3) {
            startIdx = 2;
        }

        if (args[startIdx] == "~") {
            char home[MAX_PATH];
            DWORD len = GetEnvironmentVariableA("USERPROFILE", home, MAX_PATH);
            target = (len > 0 && len < MAX_PATH) ? std::string(home) : "C:\\";
        } else {
            target = args[startIdx];
        }

        // 1. Doğrudan hedef ile dene
        if (SetCurrentDirectoryA(target.c_str())) {
            return true;
        }

        // 2. Tırnaksız boşluklu yol yazılmışsa birleştirip dene (örn: cd Custom Visualizer Shell)
        if (args.size() > startIdx + 1) {
            std::string combined = args[startIdx];
            for (size_t i = startIdx + 1; i < args.size(); ++i) {
                combined += " " + args[i];
            }
            if (SetCurrentDirectoryA(combined.c_str())) {
                return true;
            }
        }

        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            std::cerr << "[cd HATA]: Dizin bulunamadi: " << target << "\n";
            if (args.size() > 2) {
                std::cerr << "  Ipucu: Yol bosluk iceriyorsa tirnak kullanabilirsiniz: cd \"Klasor Adi\"\n";
            }
        } else {
            std::cerr << "[cd HATA]: Dizin degistirilemedi! Hata Kodu: " << err << "\n";
        }
        return true;
    }

    if (cmd == "cls" || cmd == "clear") {
        clearConsole();
        return true;
    }

    if (cmd == "help") {
        printHelp();
        return true;
    }

    // ─── Dosya Sistemi Komutlari (Win32 API ile dogrudan) ───────────────

    // mkdir / md : Klasor olusturma (CreateDirectoryA)
    if (cmd == "mkdir" || cmd == "md") {
        if (args.size() < 2) {
            std::cerr << "[mkdir HATA]: Klasor adi belirtilmedi.\n";
            std::cerr << "  Kullanim: mkdir <klasor_adi>\n";
        } else {
            std::string dirName = args[1];
            // Tırnaksız boşluklu isim yazıldıysa birleştir
            if (args.size() > 2) {
                for (size_t i = 2; i < args.size(); ++i) dirName += " " + args[i];
            }

            if (CreateDirectoryA(dirName.c_str(), NULL)) {
                std::cout << "  Klasor olusturuldu: " << dirName << "\n";
            } else {
                DWORD err = GetLastError();
                if (err == ERROR_ALREADY_EXISTS) {
                    std::cerr << "[mkdir HATA]: Klasor zaten mevcut: " << dirName << "\n";
                } else {
                    std::cerr << "[mkdir HATA]: Klasor olusturulamadi! Hata Kodu: " << err << "\n";
                }
            }
        }
        return true;
    }

    // rmdir / rd : Klasor silme (RemoveDirectoryA / recursive)
    if (cmd == "rmdir" || cmd == "rd") {
        if (args.size() < 2) {
            std::cerr << "[rmdir HATA]: Klasor adi belirtilmedi.\n";
            std::cerr << "  Kullanim: rmdir <klasor_adi>  veya  rmdir /s <klasor_adi>\n";
        } else {
            bool recursive = false;
            std::string targetDir;
            for (size_t i = 1; i < args.size(); ++i) {
                if (args[i] == "/s" || args[i] == "/S" || args[i] == "-r" || args[i] == "-rf") {
                    recursive = true;
                } else if (args[i] != "/q" && args[i] != "/Q") {
                    if (targetDir.empty()) targetDir = args[i];
                    else targetDir += " " + args[i];
                }
            }

            if (targetDir.empty()) {
                std::cerr << "[rmdir HATA]: Silinecek klasor adi belirtilmedi.\n";
            } else if (recursive) {
                if (deleteDirectoryRecursively(targetDir)) {
                    std::cout << "  Klasor ve icerigi silindi: " << targetDir << "\n";
                } else {
                    std::cerr << "[rmdir HATA]: Klasor silinemedi! Hata Kodu: " << GetLastError() << "\n";
                }
            } else {
                if (RemoveDirectoryA(targetDir.c_str())) {
                    std::cout << "  Klasor silindi: " << targetDir << "\n";
                } else {
                    DWORD err = GetLastError();
                    if (err == ERROR_DIR_NOT_EMPTY) {
                        std::cerr << "[rmdir HATA]: Klasor bos degil: " << targetDir << "\n";
                        std::cerr << "  Icerigiyle birlikte silmek icin: rmdir /s " << targetDir << "\n";
                    } else if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
                        std::cerr << "[rmdir HATA]: Klasor bulunamadi: " << targetDir << "\n";
                    } else {
                        std::cerr << "[rmdir HATA]: Klasor silinemedi! Hata Kodu: " << err << "\n";
                    }
                }
            }
        }
        return true;
    }

    // del / delete / rm : Dosya silme (DeleteFileA)
    if (cmd == "del" || cmd == "delete" || cmd == "erase" || cmd == "rm") {
        if (args.size() < 2) {
            std::cerr << "[del HATA]: Dosya adi belirtilmedi.\n";
            std::cerr << "  Kullanim: del <dosya_adi>\n";
        } else {
            for (size_t i = 1; i < args.size(); ++i) {
                if (DeleteFileA(args[i].c_str())) {
                    std::cout << "  Dosya silindi: " << args[i] << "\n";
                } else {
                    DWORD err = GetLastError();
                    if (err == ERROR_FILE_NOT_FOUND) {
                        std::cerr << "[del HATA]: Dosya bulunamadi: " << args[i] << "\n";
                    } else {
                        std::cerr << "[del HATA]: Dosya silinemedi! Hata Kodu: " << err << "\n";
                    }
                }
            }
        }
        return true;
    }

    // dir / ls : Klasor icerigini listeleme (FindFirstFileA / FindNextFileA)
    if (cmd == "dir" || cmd == "ls") {
        std::string searchPath;
        if (args.size() >= 2) {
            searchPath = args[1] + "\\*";
        } else {
            searchPath = getCurrentWorkingDirectory() + "\\*";
        }

        WIN32_FIND_DATAA findData;
        HANDLE hFind = FindFirstFileA(searchPath.c_str(), &findData);

        if (hFind == INVALID_HANDLE_VALUE) {
            std::cerr << "[dir HATA]: Dizin listelenemedi! Hata Kodu: " << GetLastError() << "\n";
        } else {
            std::cout << "\n  Dizin: " << (args.size() >= 2 ? args[1] : getCurrentWorkingDirectory()) << "\n";
            std::cout << "  " << std::string(55, '-') << "\n";

            DWORD fileCount = 0, dirCount = 0;
            ULONGLONG totalSize = 0;

            do {
                bool isDir = (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                ULONGLONG fileSize = (static_cast<ULONGLONG>(findData.nFileSizeHigh) << 32) | findData.nFileSizeLow;

                // Tarih bilgisi
                SYSTEMTIME stUTC, stLocal;
                FileTimeToSystemTime(&findData.ftLastWriteTime, &stUTC);
                SystemTimeToTzSpecificLocalTime(NULL, &stUTC, &stLocal);

                std::cout << "  " << std::setfill('0')
                          << std::setw(2) << stLocal.wDay << "."
                          << std::setw(2) << stLocal.wMonth << "."
                          << stLocal.wYear << "  "
                          << std::setw(2) << stLocal.wHour << ":"
                          << std::setw(2) << stLocal.wMinute << "  ";

                if (isDir) {
                    std::cout << "  <DIR>         ";
                    dirCount++;
                } else {
                    std::cout << std::setfill(' ') << std::setw(14) << fileSize << " ";
                    totalSize += fileSize;
                    fileCount++;
                }

                std::cout << findData.cFileName << "\n";

            } while (FindNextFileA(hFind, &findData));

            FindClose(hFind);
            std::cout << std::setfill(' '); // Global cout durumunu sonraki komutlar için geri al

            std::cout << "  " << std::string(55, '-') << "\n";
            std::cout << "  " << fileCount << " dosya, " << dirCount << " klasor";
            if (totalSize > 0) {
                if (totalSize > 1024 * 1024) {
                    std::cout << "  (Toplam: " << (totalSize / (1024 * 1024)) << " MB)";
                } else if (totalSize > 1024) {
                    std::cout << "  (Toplam: " << (totalSize / 1024) << " KB)";
                } else {
                    std::cout << "  (Toplam: " << totalSize << " Byte)";
                }
            }
            std::cout << "\n\n";
        }
        return true;
    }

    // echo : Ekrana metin yazma
    if (cmd == "echo") {
        for (size_t i = 1; i < args.size(); ++i) {
            if (i > 1) std::cout << " ";
            std::cout << args[i];
        }
        std::cout << "\n";
        return true;
    }

    // type / cat : Dosya icerigini ekrana yazma (CreateFileA / ReadFile)
    if (cmd == "type" || cmd == "cat") {
        if (args.size() < 2) {
            std::cerr << "[type HATA]: Dosya adi belirtilmedi.\n";
            std::cerr << "  Kullanim: type <dosya_adi>\n";
        } else {
            HANDLE hFile = CreateFileA(
                args[1].c_str(), GENERIC_READ, FILE_SHARE_READ,
                NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL
            );
            if (hFile == INVALID_HANDLE_VALUE) {
                DWORD err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND) {
                    std::cerr << "[type HATA]: Dosya bulunamadi: " << args[1] << "\n";
                } else {
                    std::cerr << "[type HATA]: Dosya acilamadi! Hata Kodu: " << err << "\n";
                }
            } else {
                char buffer[4096];
                DWORD bytesRead;
                std::cout << "\n";
                while (ReadFile(hFile, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) {
                    buffer[bytesRead] = '\0';
                    std::cout << buffer;
                }
                std::cout << "\n";
                CloseHandle(hFile);
            }
        }
        return true;
    }

    // copy / cp : Dosya kopyalama (CopyFileA)
    if (cmd == "copy" || cmd == "cp") {
        if (args.size() < 3) {
            std::cerr << "[copy HATA]: Kaynak ve hedef belirtilmedi.\n";
            std::cerr << "  Kullanim: copy <kaynak> <hedef>\n";
        } else {
            if (CopyFileA(args[1].c_str(), args[2].c_str(), FALSE)) {
                std::cout << "  Dosya kopyalandi: " << args[1] << " -> " << args[2] << "\n";
            } else {
                DWORD err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND) {
                    std::cerr << "[copy HATA]: Kaynak dosya bulunamadi: " << args[1] << "\n";
                } else {
                    std::cerr << "[copy HATA]: Kopyalama basarisiz! Hata Kodu: " << err << "\n";
                }
            }
        }
        return true;
    }

    // move / mv / rename / ren : Dosya tasima veya yeniden adlandirma (MoveFileA)
    if (cmd == "move" || cmd == "mv" || cmd == "rename" || cmd == "ren") {
        if (args.size() < 3) {
            std::cerr << "[move HATA]: Kaynak ve hedef belirtilmedi.\n";
            std::cerr << "  Kullanim: move <kaynak> <hedef>\n";
        } else {
            if (MoveFileA(args[1].c_str(), args[2].c_str())) {
                std::cout << "  Dosya tasindi: " << args[1] << " -> " << args[2] << "\n";
            } else {
                DWORD err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND) {
                    std::cerr << "[move HATA]: Kaynak bulunamadi: " << args[1] << "\n";
                } else {
                    std::cerr << "[move HATA]: Tasima basarisiz! Hata Kodu: " << err << "\n";
                }
            }
        }
        return true;
    }

    // touch : Bos dosya olusturma (CreateFileA)
    if (cmd == "touch") {
        if (args.size() < 2) {
            std::cerr << "[touch HATA]: Dosya adi belirtilmedi.\n";
            std::cerr << "  Kullanim: touch <dosya_adi>\n";
        } else {
            HANDLE hFile = CreateFileA(
                args[1].c_str(), GENERIC_WRITE, 0,
                NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL
            );
            if (hFile == INVALID_HANDLE_VALUE) {
                DWORD err = GetLastError();
                if (err == ERROR_FILE_EXISTS) {
                    std::cout << "  Dosya zaten mevcut: " << args[1] << "\n";
                } else {
                    std::cerr << "[touch HATA]: Dosya olusturulamadi! Hata Kodu: " << err << "\n";
                }
            } else {
                std::cout << "  Dosya olusturuldu: " << args[1] << "\n";
                CloseHandle(hFile);
            }
        }
        return true;
    }

    // JobManager komut yönlendirmesi (2. Üye)
    if (cmd == "sandbox" || cmd == "job") {
        if (m_onJobCommand) {
            return m_onJobCommand(args);
        }
    }

    return false;
}

ProcessInfo ShellCore::launchProcess(const std::string& commandLine, bool startSuspended) {
    ProcessInfo info;

    // Win32 Anonymous Pipe Security Attributes
    SECURITY_ATTRIBUTES saAttr;
    saAttr.nLength = sizeof(SECURITY_ATTRIBUTES);
    saAttr.bInheritHandle = TRUE; // Alt surec handle'i miras alabilsin
    saAttr.lpSecurityDescriptor = NULL;

    HANDLE hChildStdOutRead = NULL;
    HANDLE hChildStdOutWrite = NULL;
    HANDLE hChildStdErrRead = NULL;
    HANDLE hChildStdErrWrite = NULL;

    // STDOUT Pipe Olusturma
    if (!CreatePipe(&hChildStdOutRead, &hChildStdOutWrite, &saAttr, 0)) {
        info.stdError = "STDOUT Pipe olusturulamadi.";
        return info;
    }
    SetHandleInformation(hChildStdOutRead, HANDLE_FLAG_INHERIT, 0); // Okuma ucu miras alinmasin

    // STDERR Pipe Olusturma
    if (!CreatePipe(&hChildStdErrRead, &hChildStdErrWrite, &saAttr, 0)) {
        info.stdError = "STDERR Pipe olusturulamadi.";
        CloseHandle(hChildStdOutRead);
        CloseHandle(hChildStdOutWrite);
        return info;
    }
    SetHandleInformation(hChildStdErrRead, HANDLE_FLAG_INHERIT, 0);

    // Win32 STARTUPINFO yapisi
    STARTUPINFOA si;
    ZeroMemory(&si, sizeof(STARTUPINFOA));
    si.cb = sizeof(STARTUPINFOA);
    si.hStdOutput = hChildStdOutWrite;
    si.hStdError = hChildStdErrWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.dwFlags |= STARTF_USESTDHANDLES;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(PROCESS_INFORMATION));

    // Win32 CreateProcessA icin komut satiri tamponu (Mutable olmali)
    std::vector<char> cmdBuffer(commandLine.begin(), commandLine.end());
    cmdBuffer.push_back('\0');

    DWORD dwCreationFlags = startSuspended ? CREATE_SUSPENDED : 0;

    // Native Win32 CreateProcessA cagrisi
    BOOL bSuccess = CreateProcessA(
        NULL,                   // Modul adi (NULL -> komut satirindan al)
        cmdBuffer.data(),       // Komut satiri stringi
        NULL,                   // Process Security Attributes
        NULL,                   // Thread Security Attributes
        TRUE,                   // Handle Inheritance (Pipe'lar icin TRUE)
        dwCreationFlags,        // Creation Flags (CREATE_SUSPENDED vb.)
        NULL,                   // Environment Variables (Mevcut ortami kullan)
        NULL,                   // Current Directory (Mevcut dizini kullan)
        &si,                    // Startup Info
        &pi                     // Process Information
    );

    // Ebeveyn süreçteki yazma uçlarını kapatıyoruz ki pipe EOF alabilsin
    CloseHandle(hChildStdOutWrite);
    CloseHandle(hChildStdErrWrite);

    if (!bSuccess) {
        DWORD dwErr = GetLastError();
        LPSTR messageBuffer = nullptr;
        FormatMessageA(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            NULL, dwErr, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPSTR)&messageBuffer, 0, NULL
        );

        info.success = false;
        info.stdError = messageBuffer ? std::string(messageBuffer) : "Bilinmeyen Win32 hatasi.";
        if (messageBuffer) LocalFree(messageBuffer);

        CloseHandle(hChildStdOutRead);
        CloseHandle(hChildStdErrRead);
        return info;
    }

    // ProcessInfo doldurma
    info.success = true;
    info.hProcess = pi.hProcess;
    info.hThread = pi.hThread;
    info.dwProcessId = pi.dwProcessId;
    info.dwThreadId = pi.dwThreadId;
    {
        auto parsed = parseCommand(commandLine);
        info.processName = parsed.empty() ? "process" : parsed[0];
    }

    // JobManager & Profiler Hook tetikleme
    if (m_onProcessCreated) {
        m_onProcessCreated(info);
    }

    // Eger askida (suspended) baslatildiysa ve hook tamamlandiysa thread'i devam ettir
    if (startSuspended) {
        ResumeThread(pi.hThread);
    }

    // Pipe'lardan STDOUT ve STDERR okuma
    info.stdOutput = readFromPipe(hChildStdOutRead);
    info.stdError = readFromPipe(hChildStdErrRead);

    // Sürecin tamamlanmasını bekle
    WaitForSingleObject(pi.hProcess, INFINITE);

    // Çıkış kodunu al
    GetExitCodeProcess(pi.hProcess, &info.exitCode);

    // Read Pipe handle'larini kapat
    CloseHandle(hChildStdOutRead);
    CloseHandle(hChildStdErrRead);

    return info;
}

std::string ShellCore::readFromPipe(HANDLE hReadPipe) {
    std::string output;
    char buffer[4096];
    DWORD bytesRead = 0;

    while (ReadFile(hReadPipe, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) {
        buffer[bytesRead] = '\0';
        output.append(buffer, bytesRead);
    }

    return output;
}

void ShellCore::setProcessCreatedHook(ProcessCreatedCallback callback) {
    m_onProcessCreated = callback;
}

void ShellCore::setJobCommandHook(JobCommandCallback callback) {
    m_onJobCommand = callback;
}

void ShellCore::setAttachProcessHook(AttachProcessCallback attachCb, DetachProcessCallback detachCb) {
    m_onAttachProcess = attachCb;
    m_onDetachProcess = detachCb;
}

void ShellCore::setReportExtraProvider(ReportExtraProvider provider) {
    m_reportExtraProvider = provider;
}

void ShellCore::setStartSuspended(bool suspended) {
    m_startSuspended = suspended;
}

std::string ShellCore::getCurrentWorkingDirectory() const {
    char buffer[MAX_PATH];
    if (GetCurrentDirectoryA(MAX_PATH, buffer)) {
        return std::string(buffer);
    }
    return std::string(".");
}

void ShellCore::clearConsole() {
    HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hConsole == INVALID_HANDLE_VALUE) return;

    CONSOLE_SCREEN_BUFFER_INFO csbi;
    DWORD count;
    DWORD cellCount;
    COORD homeCoords = { 0, 0 };

    if (!GetConsoleScreenBufferInfo(hConsole, &csbi)) return;
    cellCount = csbi.dwSize.X * csbi.dwSize.Y;

    if (!FillConsoleOutputCharacterA(hConsole, (CHAR)' ', cellCount, homeCoords, &count)) return;
    if (!FillConsoleOutputAttribute(hConsole, csbi.wAttributes, cellCount, homeCoords, &count)) return;
    SetConsoleCursorPosition(hConsole, homeCoords);
}

void ShellCore::printHelp() const {
    std::cout << "\n=======================================================================\n";
    std::cout << "                         SpecTer - YARDIM                              \n";
    std::cout << "=======================================================================\n";
    std::cout << "  Dahili Komutlar (Built-in Commands):\n";
    std::cout << "    cd <path>        : Çalışma dizinini değiştirir (sürücü için: c:, d:).\n";
    std::cout << "    cls / clear      : Ekranı temizler.\n";
    std::cout << "    help             : Bu yardım menüsünü gösterir.\n";
    std::cout << "    exit / quit      : Terminalden çıkış yapar.\n\n";
    std::cout << "  Sistem & Süreç Yönetim Komutları:\n";
    std::cout << "    sysinfo          : Sistem RAM, CPU çekirdek ve donanım özetini gösterir.\n";
    std::cout << "    ps [filtre]      : Çalışmakta olan süreçleri ve PID'leri listeler (örn: ps notepad).\n";
    std::cout << "    attach <PID|ad>  : Çalışan herhangi bir Windows sürecini canlı dashboard'a bağlar.\n";
    std::cout << "    detach           : Canlı izlenen süreçten ayrılır.\n";
    std::cout << "    kill <PID>       : PID belirtilen süreci sonlandırır.\n";
    std::cout << "    time <komut>     : Komutun çalışma süresini milisaniye cinsinden ölçer.\n";
    std::cout << "    history          : Komut geçmişini listeler.\n";
    std::cout << "    report / export  : Oturum denetim, sandbox ve sistem özet raporunu dışa aktarır.\n";
    std::cout << "    [TAB] Tuşu       : Komut, parametre ve dosya adlarını otomatik tamamlama.\n\n";
    std::cout << "  Dosya Sistemi Komutları (Win32 API ile):\n";
    std::cout << "    dir / ls         : Klasör içeriğini listeler.\n";
    std::cout << "    mkdir / md <ad>  : Yeni klasör oluşturur.\n";
    std::cout << "    rmdir / rd <ad>  : Klasör siler (içeriğiyle silmek için: rmdir /s <ad>).\n";
    std::cout << "    touch <ad>       : Boş dosya oluşturur.\n";
    std::cout << "    del / rm <dosya> : Dosya siler.\n";
    std::cout << "    type <dosya>     : Dosya içeriğini gösterir.\n";
    std::cout << "    copy <src> <dst> : Dosya kopyalar.\n";
    std::cout << "    move <src> <dst> : Dosya taşır / yeniden adlandırır.\n";
    std::cout << "    echo <metin>     : Ekrana metin yazar.\n\n";
    std::cout << "  Sandbox Komutları (2. Üye - JobManager):\n";
    std::cout << "    sandbox on/off       : Sandbox modunu aç/kapat.\n";
    std::cout << "    sandbox set ram <MB> : RAM limitini ayarlar.\n";
    std::cout << "    sandbox set cpu <%>  : CPU limitini ayarlar.\n";
    std::cout << "    sandbox status       : Sandbox durumunu gösterir.\n\n";
    std::cout << "  Canlı Telemetri, Erişilebilirlik & Sunum Testi:\n";
    std::cout << "    stress               : Grafiği izlemek için 250 MB RAM + %75 CPU yükü başlatır (20 sn).\n";
    std::cout << "    stress <MB> <sn> <%> : Özel RAM, süre ve CPU yükü ile test başlatır (örn: stress 300 15 90).\n";
    std::cout << "    tema [normal|protan|deutan|tritan] : Renk körlüğü erişilebilirlik temasını değiştirir.\n";
    std::cout << "    test                 : Entegre sistem doğrulama otomasyon test paketini çalıştırır.\n\n";
    std::cout << "  Harici Komutlar (External Process):\n";
    std::cout << "    ping, ipconfig, stress gibi uygulamaları\n";
    std::cout << "    CreateProcessA ile alt süreç olarak çalıştırır.\n\n";
    std::cout << "  Modüler Mimari (4 Üye Yapısı):\n";

    std::cout << "    [1] ShellCore   : REPL, Tokenizer, Process & Pipe (Aktif)\n";
    std::cout << "    [2] JobManager  : Job Objects ile RAM/CPU Limitleri (Aktif)\n";
    std::cout << "    [3] Profiler    : Canlı CPU/RAM & Handle Analizi (Aktif)\n";
    std::cout << "    [4] UIEngine    : GUI Dashboard & Gömülü Terminal (Aktif)\n\n";
    std::cout << "  Terminal Kısayolları:\n";
    std::cout << "    TAB              : Komut, parametre veya dosya adını otomatik tamamlar.\n";
    std::cout << "    ↑ / ↓            : Komut geçmişinde gezinir.\n";
    std::cout << "    F2 / Ctrl+T      : Renk körlüğü erişilebilirlik temaları arasında geçiş yapar.\n";
    std::cout << "    Ctrl+C           : Çalışan harici süreci sonlandırır (seçim varsa kopyalar).\n";
    std::cout << "    Ctrl+L           : Ekranı temizler.\n";
    std::cout << "=======================================================================\n\n";
}

void ShellCore::initConsoleWindow() {
    // Türkçe karakter desteği için UTF-8 (CP 65001) aktif et
    SetConsoleOutputCP(65001);
    SetConsoleCP(65001);

    HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hConsole == INVALID_HANDLE_VALUE) return;

    // --- 1. Pencere Başlığı ---
    SetConsoleTitleA("SpecTer v1.0 | İşletim Sistemleri Projesi");

    // --- 2. Renk Paleti (Koyu Mavi Arkaplan + Beyaz Yazı) ---
    SetConsoleTextAttribute(hConsole, 0x1F);

    // --- 3. Font Ayarları (Consolas, 18pt) ---
    CONSOLE_FONT_INFOEX fontInfo;
    ZeroMemory(&fontInfo, sizeof(CONSOLE_FONT_INFOEX));
    fontInfo.cbSize = sizeof(CONSOLE_FONT_INFOEX);
    fontInfo.dwFontSize.Y = 18;
    fontInfo.FontWeight = FW_NORMAL;
    wcscpy_s(fontInfo.FaceName, L"Consolas");
    SetCurrentConsoleFontEx(hConsole, FALSE, &fontInfo);

    // --- 4. Pencere Boyutu (140 sütun x 35 satır) ---
    SMALL_RECT windowSize = { 0, 0, 139, 34 };
    COORD bufferSize = { 140, 9000 };

    SMALL_RECT minWindow = { 0, 0, 1, 1 };
    SetConsoleWindowInfo(hConsole, TRUE, &minWindow);
    SetConsoleScreenBufferSize(hConsole, bufferSize);
    SetConsoleWindowInfo(hConsole, TRUE, &windowSize);

    // --- 5. Arkaplan rengini tüm pencereye uygula ---
    DWORD cellCount = bufferSize.X * bufferSize.Y;
    DWORD charsWritten;
    COORD origin = { 0, 0 };
    FillConsoleOutputAttribute(hConsole, 0x1F, cellCount, origin, &charsWritten);

    SetConsoleCursorPosition(hConsole, origin);
}

void ShellCore::printSysInfo() const {
    SYSTEM_INFO sysInfo;
    GetSystemInfo(&sysInfo);

    MEMORYSTATUSEX memStatus;
    memStatus.dwLength = sizeof(memStatus);
    GlobalMemoryStatusEx(&memStatus);

    char computerName[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD nameLen = MAX_COMPUTERNAME_LENGTH + 1;
    GetComputerNameA(computerName, &nameLen);

    std::cout << "\n  +--------------------------------------------------+\n";
    std::cout << "  |             SİSTEM VE DONANIM ÖZETİ              |\n";
    std::cout << "  +--------------------------------------------------+\n";
    std::cout << "  |  Bilgisayar Adı  : " << computerName << "\n";
    std::cout << "  |  CPU Mimarisi    : " << (sysInfo.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x64 (64-bit)" : "x86 (32-bit)") << "\n";
    std::cout << "  |  CPU Çekirdek    : " << sysInfo.dwNumberOfProcessors << " Çekirdek\n";
    std::cout << "  |  Sayfa Boyutu    : " << sysInfo.dwPageSize << " Byte\n";
    std::cout << "  |  Toplam RAM      : " << (memStatus.ullTotalPhys / (1024 * 1024 * 1024)) << " GB (" << (memStatus.ullTotalPhys / (1024 * 1024)) << " MB)\n";
    std::cout << "  |  Kullanılabilir : " << (memStatus.ullAvailPhys / (1024 * 1024 * 1024)) << " GB (" << (memStatus.ullAvailPhys / (1024 * 1024)) << " MB)\n";
    std::cout << "  |  Bellek Yükü     : %" << memStatus.dwMemoryLoad << "\n";
    std::cout << "  +--------------------------------------------------+\n\n";
}

void ShellCore::printProcessList(const std::string& filter) const {
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE) {
        std::cerr << "[ps HATA]: Sistem süreç görüntüsü alınamadı.\n";
        return;
    }

    PROCESSENTRY32 pe32;
    ZeroMemory(&pe32, sizeof(pe32));
    pe32.dwSize = sizeof(PROCESSENTRY32);

    if (!Process32First(hSnapshot, &pe32)) {
        CloseHandle(hSnapshot);
        std::cerr << "[ps HATA]: Süreç listesi okunamadı.\n";
        return;
    }

    std::string filterLow = filter;
    std::transform(filterLow.begin(), filterLow.end(), filterLow.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    std::cout << "\n  +-----------------------------------------------------------------+\n";
    std::cout << "  |   PID    |  THREAD  |  SÜREÇ ADI                                |\n";
    std::cout << "  +-----------------------------------------------------------------+\n";

    int count = 0;
    int totalMatched = 0;
    do {
        std::string exeName = pe32.szExeFile;
        if (!filterLow.empty()) {
            std::string exeLow = exeName;
            std::transform(exeLow.begin(), exeLow.end(), exeLow.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (exeLow.find(filterLow) == std::string::npos) {
                continue;
            }
        }
        totalMatched++;
        if (count < 35) {
            std::cout << "  | " << std::setw(8) << pe32.th32ProcessID
                      << " | " << std::setw(8) << pe32.cntThreads
                      << " | " << exeName << "\n";
            count++;
        }
    } while (Process32Next(hSnapshot, &pe32));

    std::cout << "  +-----------------------------------------------------------------+\n";
    std::cout << "  | Listelenen Süreç: " << count;
    if (totalMatched > count) {
        std::cout << " / Toplam: " << totalMatched << " (Filtre için: ps <isim>)";
    }
    std::cout << "\n";
    std::cout << "  +-----------------------------------------------------------------+\n\n";

    CloseHandle(hSnapshot);
}

void ShellCore::killProcessByPID(DWORD pid) const {
    HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (hProcess == NULL) {
        DWORD err = GetLastError();
        std::cerr << "[kill HATA]: PID " << pid << " için süreç açılamadı! (Hata Kodu: " << err << ")\n";
        return;
    }

    if (TerminateProcess(hProcess, 1)) {
        std::cout << "  [BAŞARILI]: PID " << pid << " olan süreç başarıyla sonlandırıldı.\n";
        writeAuditLog("KILL PROCESS PID: " + std::to_string(pid));
    } else {
        DWORD err = GetLastError();
        std::cerr << "[kill HATA]: Süreç sonlandırılamadı! (Hata Kodu: " << err << ")\n";
    }

    CloseHandle(hProcess);
}

void ShellCore::attachToProcess(const std::string& target) const {
    DWORD targetPid = 0;
    std::string resolvedName;

    std::string lowTarget = target;
    std::transform(lowTarget.begin(), lowTarget.end(), lowTarget.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    bool isNumeric = !target.empty() && std::all_of(target.begin(), target.end(),
                                                    [](unsigned char c) { return std::isdigit(c) != 0; });

    if (lowTarget == "self" || lowTarget == "specter") {
        targetPid = GetCurrentProcessId();
        resolvedName = "SpecTer.exe";
    } else if (isNumeric) {
        try {
            targetPid = static_cast<DWORD>(std::stoul(target));
        } catch (...) {
            std::cerr << "[attach HATA]: Geçersiz PID: " << target << "\n";
            return;
        }
    }

    // Süreç adını çöz (PID verildiyse adını bul, isim verildiyse ilk eşleşen PID'yi bul)
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32 pe32;
        ZeroMemory(&pe32, sizeof(pe32));
        pe32.dwSize = sizeof(PROCESSENTRY32);
        if (Process32First(hSnapshot, &pe32)) {
            do {
                if (targetPid != 0) {
                    if (pe32.th32ProcessID == targetPid) {
                        resolvedName = pe32.szExeFile;
                        break;
                    }
                } else {
                    std::string exeLow = pe32.szExeFile;
                    std::transform(exeLow.begin(), exeLow.end(), exeLow.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (exeLow.find(lowTarget) != std::string::npos) {
                        targetPid = pe32.th32ProcessID;
                        resolvedName = pe32.szExeFile;
                        break;
                    }
                }
            } while (Process32Next(hSnapshot, &pe32));
        }
        CloseHandle(hSnapshot);
    }

    if (targetPid == 0) {
        std::cerr << "[attach HATA]: '" << target << "' ile eşleşen çalışan süreç bulunamadı.\n";
        std::cerr << "  İpucu: Çalışan süreçleri görmek için 'ps' veya 'ps <isim>' yazabilirsiniz.\n";
        return;
    }

    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, targetPid);
    if (hProcess == NULL) {
        // Korumalı süreçler için sınırlı sorgu yetkisi ile tekrar dene
        hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, targetPid);
    }
    if (hProcess == NULL) {
        DWORD err = GetLastError();
        std::cerr << "[attach HATA]: PID " << targetPid << " açılamadı! (Hata Kodu: " << err
                  << " — Yönetici yetkisi gerekebilir veya süreç kapandı)\n";
        return;
    }

    if (resolvedName.empty()) {
        char imgPath[MAX_PATH] = { 0 };
        DWORD imgLen = MAX_PATH;
        if (QueryFullProcessImageNameA(hProcess, 0, imgPath, &imgLen)) {
            std::string full(imgPath);
            size_t slash = full.find_last_of("\\/");
            resolvedName = (slash != std::string::npos) ? full.substr(slash + 1) : full;
        } else {
            resolvedName = "PID_" + std::to_string(targetPid);
        }
    }

    if (m_onAttachProcess) {
        m_onAttachProcess(hProcess, targetPid, resolvedName);
    }

    CloseHandle(hProcess);
    writeAuditLog("ATTACH PROCESS: " + resolvedName + " (PID: " + std::to_string(targetPid) + ")");

    std::cout << "\n  +----------------------------------------------------------+\n";
    std::cout << "  |          🔗 CANLI SÜREÇ BAĞLANTISI (ATTACHED)            |\n";
    std::cout << "  +----------------------------------------------------------+\n";
    std::cout << "  |  Süreç Adı : " << resolvedName << "\n";
    std::cout << "  |  PID       : " << targetPid << "\n";
    std::cout << "  |  Durum     : Sağ panelde canlı CPU/RAM/Handle izleniyor.\n";
    std::cout << "  |  Ayrılma   : İzlemeyi durdurmak için 'detach' yazın.\n";
    std::cout << "  +----------------------------------------------------------+\n\n";
}

void ShellCore::detachFromProcess() const {
    if (m_onDetachProcess) {
        m_onDetachProcess();
    }
    writeAuditLog("DETACH PROCESS");
    std::cout << "\n  [SpecTer] Canlı süreç bağlantısı sonlandırıldı (Detached).\n\n";
}

void ShellCore::printHistory() const {
    std::cout << "\n  +--------------------------------------------------+\n";
    std::cout << "  |               KOMUT GEÇMİŞİ (HISTORY)            |\n";
    std::cout << "  +--------------------------------------------------+\n";
    for (size_t i = 0; i < m_history.size(); ++i) {
        std::cout << "  | " << std::setw(3) << (i + 1) << ". " << m_history[i] << "\n";
    }
    std::cout << "  +--------------------------------------------------+\n\n";
}

bool ShellCore::exportReport(const std::string& filename) const {
    std::ofstream ofs(filename);
    if (!ofs.is_open()) {
        std::cerr << "[HATA]: Rapor dosyası oluşturulamadı: " << filename << "\n";
        return false;
    }

    SYSTEM_INFO sysInfo;
    GetSystemInfo(&sysInfo);

    MEMORYSTATUSEX memStatus;
    memStatus.dwLength = sizeof(memStatus);
    GlobalMemoryStatusEx(&memStatus);

    char computerName[MAX_COMPUTERNAME_LENGTH + 1] = { 0 };
    DWORD nameLen = sizeof(computerName);
    GetComputerNameA(computerName, &nameLen);

    char userName[256] = { 0 };
    DWORD uLen = sizeof(userName);
    GetUserNameA(userName, &uLen);

    SYSTEMTIME st;
    GetLocalTime(&st);

    char timeBuf[64];
    snprintf(timeBuf, sizeof(timeBuf), "%04d-%02d-%02d %02d:%02d:%02d",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    ofs << "================================================================================\n";
    ofs << "                 SpecTer - OTURUM & GÜVENLİK DENETİM RAPORU\n";
    ofs << "================================================================================\n";
    ofs << "Oluşturulma Zamanı : " << timeBuf << "\n";
    ofs << "Rapor Dosyası      : " << filename << "\n";
    ofs << "Kullanıcı / PC     : " << userName << " @ " << computerName << "\n";
    ofs << "Çalışma Dizini     : " << getCurrentWorkingDirectory() << "\n\n";

    ofs << "--------------------------------------------------------------------------------\n";
    ofs << "1. SİSTEM VE DONANIM BİLGİSİ\n";
    ofs << "--------------------------------------------------------------------------------\n";
    ofs << "İşletim Sistemi    : Windows (x64 / Win32 Native Kernel)\n";
    ofs << "CPU Mimarisi       : " << (sysInfo.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x64 (64-bit)" : "x86 (32-bit)") << "\n";
    ofs << "Mantıksal Çekirdek : " << sysInfo.dwNumberOfProcessors << " Çekirdek\n";
    ofs << "Sayfa Boyutu       : " << sysInfo.dwPageSize << " Byte\n";
    ofs << "Toplam Fiziksel RAM: " << (memStatus.ullTotalPhys / (1024 * 1024)) << " MB (" << (memStatus.ullTotalPhys / (1024 * 1024 * 1024)) << " GB)\n";
    ofs << "Kullanılabilir RAM : " << (memStatus.ullAvailPhys / (1024 * 1024)) << " MB\n";
    ofs << "Sistem Bellek Yükü : %" << memStatus.dwMemoryLoad << "\n\n";

    ofs << "--------------------------------------------------------------------------------\n";
    ofs << "2. SANDBOX & GÜVENLİK YAPILANDIRMASI (JobManager)\n";
    ofs << "--------------------------------------------------------------------------------\n";
    if (m_reportExtraProvider) {
        ofs << m_reportExtraProvider();
    } else {
        ofs << "Sandbox Modu       : " << (m_startSuspended.load() ? "AKTİF (CREATE_SUSPENDED + Job Object)" : "KAPALI") << "\n";
    }
    ofs << "\n";

    ofs << "--------------------------------------------------------------------------------\n";
    ofs << "3. OTURUM KOMUT GEÇMİŞİ (" << m_history.size() << " Komut Kaydedildi)\n";
    ofs << "--------------------------------------------------------------------------------\n";
    if (m_history.empty()) {
        ofs << "  (Bu oturumda henüz komut çalıştırılmadı)\n";
    } else {
        for (size_t i = 0; i < m_history.size(); ++i) {
            ofs << "  [" << std::setw(3) << (i + 1) << "] " << m_history[i] << "\n";
        }
    }
    ofs << "\n";

    ofs << "================================================================================\n";
    ofs << "            SpecTer Observability & Sandboxed CLI/GUI Terminal Platform          \n";
    ofs << "================================================================================\n";
    ofs.close();

    char fullPath[MAX_PATH];
    GetFullPathNameA(filename.c_str(), MAX_PATH, fullPath, NULL);
    std::cout << "\n  [✓] SpecTer oturum raporu başarıyla kaydedildi:\n";
    std::cout << "      -> " << fullPath << "\n\n";
    return true;
}

void ShellCore::writeAuditLog(const std::string& entry) const {
    std::ofstream logFile("specter_audit.log", std::ios::app);
    if (logFile.is_open()) {
        auto now = std::chrono::system_clock::now();
        auto in_time_t = std::chrono::system_clock::to_time_t(now);
        struct tm buf;
        localtime_s(&buf, &in_time_t);
        logFile << "[" << std::put_time(&buf, "%Y-%m-%d %H:%M:%S") << "] " << entry << "\n";
    }
}

static std::string OemToUtf8(const std::string& oemStr) {
    if (oemStr.empty()) return "";
    int wlen = MultiByteToWideChar(CP_OEMCP, 0, oemStr.c_str(), static_cast<int>(oemStr.length()), NULL, 0);
    if (wlen <= 0) return oemStr;
    std::vector<wchar_t> wbuf(wlen);
    MultiByteToWideChar(CP_OEMCP, 0, oemStr.c_str(), static_cast<int>(oemStr.length()), wbuf.data(), wlen);

    int ulen = WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), wlen, NULL, 0, NULL, NULL);
    if (ulen <= 0) return oemStr;
    std::string utf8Str(ulen, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wbuf.data(), wlen, &utf8Str[0], ulen, NULL, NULL);
    return utf8Str;
}

std::string ShellCore::normalizeOutputToUtf8(const std::string& rawStr) {
    if (rawStr.empty()) return "";
    // Önce verinin zaten geçerli UTF-8 olup olmadığını kontrol et (örn. stress, test, modern UTF-8 araçlar)
    int wlen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, rawStr.c_str(), static_cast<int>(rawStr.length()), NULL, 0);
    if (wlen > 0) {
        return rawStr;
    }
    // Geçerli UTF-8 değilse Windows OEM kod sayfasından (CP857/CP437) UTF-8'e çevir (ping, ipconfig vb.)
    return OemToUtf8(rawStr);
}

void ShellCore::executeLineStream(const std::string& inputLine, OutputCallback outputCb) {
    if (inputLine.empty() || !outputCb) return;

    m_history.push_back(inputLine);
    writeAuditLog("CMD: " + inputLine);

    std::vector<std::string> args = parseCommand(inputLine);
    if (args.empty()) return;

    // 1. Benchmark süresi ölçümü (time komutu)
    if (args[0] == "time" && args.size() > 1) {
        LARGE_INTEGER freq, start, end;
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&start);

        std::string subCmdLine = inputLine.substr(5);
        executeLineStream(subCmdLine, outputCb);

        QueryPerformanceCounter(&end);
        double elapsedMs = static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 / freq.QuadPart;
        std::stringstream ss;
        ss << "\r\n[⏱️ Süreç Çalışma Süresi (Benchmark): " << std::fixed << std::setprecision(2) << elapsedMs << " ms]\r\n\r\n";
        outputCb(ss.str());
        return;
    }

    // 2. Clear ekran temizleme
    std::string cmdLow = args[0];
    std::transform(cmdLow.begin(), cmdLow.end(), cmdLow.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (cmdLow == "cls" || cmdLow == "clear") {
        outputCb("\x1B[CLEAR]");
        return;
    }

    // 3. exit/quit komutu: REPL döngüsünü durdurup GUI'yi kapatır
    if (cmdLow == "exit" || cmdLow == "quit") {
        m_running = false;
        outputCb("SpecTer kapatılıyor...\r\n");
        outputCb(kExitMarker);
        return;
    }

    // 4. Dahili (Built-in) Komutlar için std::cout yakalama
    //    (sandbox/job komutları da executeBuiltIn içinden m_onJobCommand hook'una yönlendirilir)
    std::stringstream buffer;
    std::streambuf* oldCout = std::cout.rdbuf(buffer.rdbuf());
    std::streambuf* oldCerr = std::cerr.rdbuf(buffer.rdbuf());

    bool isBuiltIn = executeBuiltIn(args);

    std::cout.rdbuf(oldCout);
    std::cerr.rdbuf(oldCerr);

    if (isBuiltIn) {
        std::string res = buffer.str();
        std::string formatted;
        for (char c : res) {
            if (c == '\n' && (formatted.empty() || formatted.back() != '\r')) {
                formatted += "\r\n";
            } else {
                formatted += c;
            }
        }
        outputCb(formatted);
        return;
    }

    // 5. Harici Uygulama Başlatma (CreateProcessA + Live Anonymous Pipe Streaming)
    SECURITY_ATTRIBUTES saAttr;
    saAttr.nLength = sizeof(SECURITY_ATTRIBUTES);
    saAttr.bInheritHandle = TRUE;
    saAttr.lpSecurityDescriptor = NULL;

    HANDLE hChildStdOutRead = NULL, hChildStdOutWrite = NULL;
    HANDLE hChildStdErrRead = NULL, hChildStdErrWrite = NULL;

    if (!CreatePipe(&hChildStdOutRead, &hChildStdOutWrite, &saAttr, 0) ||
        !CreatePipe(&hChildStdErrRead, &hChildStdErrWrite, &saAttr, 0)) {
        outputCb("[ShellCore HATA]: STDOUT/STDERR Borusu (Pipe) olusturulamadi.\r\n");
        return;
    }
    SetHandleInformation(hChildStdOutRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hChildStdErrRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.hStdOutput = hChildStdOutWrite;
    si.hStdError = hChildStdErrWrite;
    si.dwFlags |= STARTF_USESTDHANDLES;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    std::string runCmd = inputLine;
    if (cmdLow == "stress") {
        char selfPath[MAX_PATH] = { 0 };
        GetModuleFileNameA(NULL, selfPath, MAX_PATH);
        runCmd = "\"" + std::string(selfPath) + "\" --stress";
        for (size_t i = 1; i < args.size(); ++i) {
            runCmd += " " + args[i];
        }
    } else if (cmdLow == "test" || cmdLow == "tests") {
        char selfPath[MAX_PATH] = { 0 };
        GetModuleFileNameA(NULL, selfPath, MAX_PATH);
        runCmd = "\"" + std::string(selfPath) + "\" --test";
    }

    std::vector<char> cmdBuf(runCmd.begin(), runCmd.end());
    cmdBuf.push_back('\0');

    // CREATE_NO_WINDOW: SpecTer bir GUI uygulaması olduğu için konsol uygulamaları
    // (ping, ipconfig...) aksi halde boş bir konsol penceresi açar. Çıktı zaten pipe'tan okunur.
    DWORD flags = CREATE_NO_WINDOW | (m_startSuspended ? CREATE_SUSPENDED : 0);
    BOOL bCreated = CreateProcessA(NULL, cmdBuf.data(), NULL, NULL, TRUE, flags, NULL, NULL, &si, &pi);

    if (!bCreated) {
        // Doğrudan çalıştırma başarısız olduysa CMD yerleşik komutu olarak dene (ver, set vb.)
        std::string fallbackCmd = "cmd.exe /c " + runCmd;
        std::vector<char> fallbackBuf(fallbackCmd.begin(), fallbackCmd.end());
        fallbackBuf.push_back('\0');
        bCreated = CreateProcessA(NULL, fallbackBuf.data(), NULL, NULL, TRUE, flags, NULL, NULL, &si, &pi);
    }

    CloseHandle(hChildStdOutWrite);
    CloseHandle(hChildStdErrWrite);

    if (!bCreated) {
        CloseHandle(hChildStdOutRead);
        CloseHandle(hChildStdErrRead);
        outputCb("[ShellCore HATA]: Komut veya çalıştırılabilir dosya bulunamadı: " + inputLine + "\r\n\r\n");
        return;
    }

    ProcessInfo info;
    info.success = true;
    info.hProcess = pi.hProcess;
    info.hThread = pi.hThread;
    info.dwProcessId = pi.dwProcessId;
    info.dwThreadId = pi.dwThreadId;
    info.processName = args[0];

    if (m_onProcessCreated) {
        m_onProcessCreated(info);
    }

    if (flags & CREATE_SUSPENDED) {
        ResumeThread(pi.hThread);
    }

    // Canlı Çıktı Okuma Döngüsü (Real-time Pipe Streaming + Akıllı UTF-8 / OEM Türkçe dönüşümü)
    // Pipe'ta bekleyen tüm veriyi bloklamadan okur (PeekNamedPipe ile).
    auto drainPipe = [&outputCb](HANDLE hPipe, const char* prefix) {
        char buf[4096];
        for (;;) {
            DWORD dwAvail = 0;
            if (!PeekNamedPipe(hPipe, NULL, 0, NULL, &dwAvail, NULL) || dwAvail == 0) break;
            DWORD dwRead = 0;
            DWORD toRead = (dwAvail < sizeof(buf)) ? dwAvail : static_cast<DWORD>(sizeof(buf));
            if (!ReadFile(hPipe, buf, toRead, &dwRead, NULL) || dwRead == 0) break;
            outputCb(std::string(prefix) + ShellCore::normalizeOutputToUtf8(std::string(buf, dwRead)));
        }
    };

    m_hCurrentProcess.store(pi.hProcess);

    for (;;) {
        drainPipe(hChildStdOutRead, "");
        drainPipe(hChildStdErrRead, "[STDERR]: ");

        if (WaitForSingleObject(pi.hProcess, 25) == WAIT_OBJECT_0) {
            // Süreç bitti: kalan veriyi bloklamadan topla. (Bloklayan ReadFile kullanılmaz;
            // pipe'ı miras alan torun süreçler varsa shell sonsuza kadar kilitlenebilirdi.)
            drainPipe(hChildStdOutRead, "");
            drainPipe(hChildStdErrRead, "[STDERR]: ");
            break;
        }
    }

    m_hCurrentProcess.store(NULL);

    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(hChildStdOutRead);
    CloseHandle(hChildStdErrRead);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    std::stringstream exitMsg;
    exitMsg << "\r\n[Process Exited with Code: " << exitCode << " | PID: " << pi.dwProcessId << "]\r\n\r\n";
    outputCb(exitMsg.str());
}

void ShellCore::interruptCurrentProcess() {
    HANDLE h = m_hCurrentProcess.load();
    if (h != NULL && h != INVALID_HANDLE_VALUE) {
        TerminateProcess(h, 1);
    }
}

