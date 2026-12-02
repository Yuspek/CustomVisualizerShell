#ifndef SHELL_CORE_H
#define SHELL_CORE_H

#include <windows.h>
#include <string>
#include <vector>
#include <functional>
#include <iostream>
#include <atomic>

// ============================================================================
// ProcessInfo Yapısı
// Süreç başlatıldığında oluşan Win32 Handle'larını, PID ve çıktıları tutar.
// ShellCore bu yapıyı doldurur; JobManager ve Profiler modülleri bu veriyi kullanır.
// ============================================================================
struct ProcessInfo {
    HANDLE hProcess = NULL;         // Süreç (Process) Handle'ı
    HANDLE hThread = NULL;          // Ana İş Parçacığı (Thread) Handle'ı
    DWORD dwProcessId = 0;          // Süreç Kimliği (PID)
    DWORD dwThreadId = 0;           // Thread Kimliği (TID)
    DWORD exitCode = 0;             // Sürecin çıkış kodu
    bool success = false;           // Süreç başarıyla başlatıldı mı?
    std::string processName;        // Çalıştırılan süreç/komut adı (örn. stress, ping.exe)
    std::string stdOutput;          // Win32 Anonymous Pipe ile yakalanan ana çıktı (STDOUT)
    std::string stdError;           // Win32 Anonymous Pipe ile yakalanan hata çıktısı (STDERR)
};

// ============================================================================
// ShellCore Sınıfı (1. Üye Görevi)
// REPL döngüsü, komut ayrıştırma, dahili komutlar ve CreateProcessA yönetimi.
// ============================================================================
class ShellCore {
public:
    // executeLineStream çıktı akışında GUI'ye gönderilen özel kontrol işaretleri
    static constexpr const char* kClearMarker = "\x1B[CLEAR]"; // cls/clear: terminali temizle
    static constexpr const char* kExitMarker  = "\x1B[EXIT]";  // exit/quit: uygulamayı kapat

    // Süreç oluşturulduğunda diğer modüllerin tetiklenmesi için callback tanımı
    using ProcessCreatedCallback = std::function<void(ProcessInfo&)>;

    ShellCore();
    ~ShellCore();

    // REPL (Read-Eval-Print Loop) ana döngüsünü çalıştırır
    void run();

    // Kullanıcıdan gelen komut satırını tırnaklara ve boşluklara göre kelimelere ayırır
    static std::vector<std::string> parseCommand(const std::string& input);

    // Dahili komutları (cd, cls, help, sysinfo, ps, kill, history vb.) çalıştırır
    bool executeBuiltIn(const std::vector<std::string>& args);

    // Win32 CreateProcessA ve Pipe boruları ile harici uygulamaları alt süreç olarak başlatır
    ProcessInfo launchProcess(const std::string& commandLine, bool startSuspended = false);

    // JobManager ve Profiler için süreç başlatma callback'ini atar
    void setProcessCreatedHook(ProcessCreatedCallback callback);

    // JobManager modülünün sandbox komutlarını işlemesi için callback atar
    using JobCommandCallback = std::function<bool(const std::vector<std::string>&)>;
    void setJobCommandHook(JobCommandCallback callback);

    // Canlı süreç bağlama (attach <PID|isim>) ve ayırma (detach) callback'leri
    using AttachProcessCallback = std::function<void(HANDLE hProcess, DWORD pid, const std::string& name)>;
    using DetachProcessCallback = std::function<void()>;
    void setAttachProcessHook(AttachProcessCallback attachCb, DetachProcessCallback detachCb);

    // Harici süreçlerin askıda (CREATE_SUSPENDED) başlatılıp başlatılmayacağını ayarlar
    void setStartSuspended(bool suspended);

    // Mevcut çalışma dizinini döndürür
    std::string getCurrentWorkingDirectory() const;

    // REPL döngüsü durumu
    bool isRunning() const { return m_running; }

    // Çalışmakta olan harici alt süreci sonlandırır (Ctrl+C için)
    void interruptCurrentProcess();

    // Tek bir komut satırını çalıştırır ve çıktıları canlı akış olarak outputCb callback'ine gönderir
    using OutputCallback = std::function<void(const std::string&)>;
    void executeLineStream(const std::string& inputLine, OutputCallback outputCb);

    // Oturum denetim ve sistem özet raporunu dosyaya kaydeder (report / export)
    bool exportReport(const std::string& filename = "specter_report.txt") const;

    // Rapor dosyasına Sandbox / Profiler özet bilgilerini eklemek için sağlayıcı callback
    using ReportExtraProvider = std::function<std::string()>;
    void setReportExtraProvider(ReportExtraProvider provider);

    // Harici süreç çıktısının (UTF-8 veya OEM) bozulmadan UTF-8'e çevrilmesi
    static std::string normalizeOutputToUtf8(const std::string& rawStr);

private:
    bool m_running;                         // REPL döngüsü çalışıyor mu?
    std::atomic<HANDLE> m_hCurrentProcess{NULL}; // Çalışan alt sürecin handle'ı (Ctrl+C için)
    ProcessCreatedCallback m_onProcessCreated; // Süreç oluşturma tetikleyicisi

    JobCommandCallback m_onJobCommand;      // Sandbox komut tetikleyicisi
    AttachProcessCallback m_onAttachProcess; // attach <PID|isim> tetikleyicisi
    DetachProcessCallback m_onDetachProcess; // detach tetikleyicisi
    ReportExtraProvider m_reportExtraProvider; // Rapor için ek Sandbox/sistem bilgisi sağlayıcısı
    std::atomic<bool> m_startSuspended;     // Süreç askıda başlatılsın mı? (GUI thread'i de yazar)
    HANDLE m_hConsole;                      // Konsol pencere handle'ı
    std::vector<std::string> m_history;     // Komut geçmişi listesi

    // Pipe borusundan gelen veriyi string olarak okur
    std::string readFromPipe(HANDLE hReadPipe);

    // Konsol ekranını temizler
    void clearConsole();

    // Yardım menüsünü ekrana basar
    void printHelp() const;

    // Konsol penceresini (renk, boyut, font, UTF-8) yapılandırır
    void initConsoleWindow();

    // Sistem donanım ve bellek özetini gösterir (sysinfo)
    void printSysInfo() const;

    // Çalışan süreçleri ve PID'leri listeler (ps [filtre])
    void printProcessList(const std::string& filter = "") const;

    // Belirtilen PID'li süreci sonlandırır (kill)
    void killProcessByPID(DWORD pid) const;

    // Çalışan bir Windows sürecine (PID veya isim ile) canlı izleme için bağlanır (attach)
    void attachToProcess(const std::string& target) const;

    // Canlı izlenen süreçten ayrılır (detach)
    void detachFromProcess() const;

    // Komut geçmişini listeler (history)
    void printHistory() const;

    // Çalıştırılan komutları specter_audit.log dosyasına kaydeder
    void writeAuditLog(const std::string& entry) const;
};

#endif // SHELL_CORE_H
