#ifndef UI_ENGINE_H
#define UI_ENGINE_H

#include <windows.h>
#include <string>
#include <vector>
#include <deque>
#include <thread>
#include <mutex>
#include <atomic>
#include <functional>
#include "Profiler.h"
#include "JobManager.h"

namespace SpecTer {

using OSVisualizer::ProcessMetrics;
using OSVisualizer::SandboxConfig;

/**
 * @struct DashboardState
 * @brief 4. Üye: Canlı GUI paneli için gerekli tüm metrik ve durum verilerini tutan yapı.
 */
struct DashboardState {
    ProcessMetrics metrics;            ///< 3. Üye'den gelen canlı RAM, CPU, Handle ve Thread verileri
    SandboxConfig sandboxConfig;       ///< 2. Üye'den gelen RAM/CPU limit ayarları
    bool sandboxEnabled = false;       ///< Sandbox modu açık mı?
    size_t activeJobCount = 0;         ///< JobManager'da aktif olan Job Object sayısı
    DWORD activePID = 0;               ///< Çalışmakta olan aktif sürecin PID'si
    std::string processName;           ///< Çalıştırılan uygulamanın adı (örn. stress, ping.exe)
    bool isAttached = false;           ///< 'attach' komutuyla harici bir Windows sürecine bağlı mı?
};

/**
 * @struct MetricSample
 * @brief Zaman serisi grafiği için anlık örnek veri yapısı.
 */
struct MetricSample {
    double cpuUsagePercent = 0.0;
    size_t ramMB = 0;
};

using SandboxUpdateCallback = std::function<void(const SandboxConfig&, bool)>;

/**
 * @enum ColorBlindTheme
 * @brief Erişilebilirlik temaları: Varsayılan + 3 temel renk körlüğü tipi.
 *
 *  - Protanopia   : Kırmızı (L-koni) körlüğü  → Mavi / Sarı ekseni kullanılır.
 *  - Deuteranopia : Yeşil (M-koni) körlüğü    → Mavi / Turuncu ekseni kullanılır.
 *  - Tritanopia   : Mavi (S-koni) körlüğü     → Kırmızı / Camgöbeği ekseni kullanılır.
 */
enum class ColorBlindTheme : int {
    Normal = 0,
    Protanopia,
    Deuteranopia,
    Tritanopia,
    Count
};

/**
 * @struct ThemePalette
 * @brief Dashboard'un tüm renklerini barındıran, çalışma anında özelleştirilebilir palet.
 *
 * Türetilmiş tonlar (ışıma, dolgu, koyu toggle zemini vb.) bu temel renklerden
 * otomatik harmanlanarak üretilir; böylece bir rengi değiştirmek tüm arayüze yansır.
 */
struct ThemePalette {
    COLORREF bgMain;          ///< Ana pencere zemini
    COLORREF cardBg;          ///< Kart paneli zemini
    COLORREF cardBorder;      ///< Kart çerçevesi
    COLORREF textPrimary;     ///< Birincil (parlak) metin
    COLORREF textMuted;       ///< Soluk açıklama metni
    COLORREF textLabel;       ///< Kart başlık metni
    COLORREF accentPrimary;   ///< CPU göstergesi / grafiği
    COLORREF accentSecondary; ///< RAM göstergesi / grafiği & "aktif" durumu
    COLORREF accentWarning;   ///< Uyarı vurgusu
    COLORREF accentDanger;    ///< Kritik / "kapalı" durumu
    COLORREF gridColor;       ///< Grafik ızgarası & gösterge izi
    COLORREF terminalBg;      ///< Gömülü terminal zemini
    COLORREF terminalText;    ///< Gömülü terminal metni
    bool     shapeMarkers;    ///< Grafikte renge ek olarak şekil işaretçileri (●/■) çiz
};


/**
 * @class UIEngine
 * @brief 4. Üye Sorumluluğu: Profesyonel Grafiksel Arayüz (GUI Visual Dashboard).
 * 
 * 4. ÜYE İÇİN UYGULAMA REHBERİ:
 * -----------------------------------------------------------------------------
 * Bu sınıf, basit konsol yazısı yerine grafiksel, yüksek kaliteli canlı bir
 * izleme ve denetim paneli (Dashboard GUI) sunmaktan sorumludur.
 * 
 * Geliştirilecek Görsel Bileşenler:
 *  1. [RAM & CPU Gauges] : Anlık bellek ve CPU kullanımını gösteren dairesel/çubuk grafikler.
 *  2. [Handle Tree View] : İşletim sistemi Kernel Handle'larını (File, Pipe, Thread) hiyerarşik gösterim.
 *  3. [Sandbox Panel]   : RAM/CPU limitlerini ayarlamak için interaktif sürgüler/butonlar.
 *  4. [Real-time Graph] : Zaman serisi grafik çizimi (Direct2D / GDI+ / Win32 GUI / Custom Window).
 */
class UIEngine {
public:
    UIEngine();
    ~UIEngine();

    /**
     * @brief Grafiksel GUI penceresini oluşturur ve başlatır.
     * @param hInstance Win32 uygulama örneği handle'ı.
     * @return Başarılı ise true.
     */
    bool initDashboardWindow(HINSTANCE hInstance = NULL);

    /**
     * @brief Canlı metrik ve sandbox durum verilerini GUI arayüzüne gönderir ve paneli günceller.
     * @param state Anlık metrikler ve sandbox durumunu içeren yapı.
     */
    void updateDashboard(const DashboardState& state);

    /**
     * @brief Terminalden değişen Sandbox ayarlarını GUI slider ve toggle butonuna senkronize eder.
     *        Mevcut canlı metrikleri ve aktif PID'yi sıfırlamaz.
     */
    void syncSandboxState(const SandboxConfig& cfg, bool enabled, size_t activeJobs = 0);

    /**
     * @brief GUI penceresinin açık ve çalışır durumda olup olmadığını sorgular.
     */
    bool isWindowOpen() const;

    /**
     * @brief GUI penceresini belirtilen boyutlara yeniden boyutlandırır.
     */
    void resizeDashboard(int width, int height);

    /**
     * @brief Güncel görünüm ölçekleme faktörünü (1400:800 oranına göre) döndürür.
     */
    double getScale() const { return m_scale; }

    /**
     * @brief GUI penceresini kapatır ve kaynakları serbest bırakır.
     */
    void closeDashboard();

    /**
     * @brief Sandbox ayarları değiştiğinde çağrılacak callback fonksiyonunu ayarlar.
     */
    void setSandboxUpdateCallback(SandboxUpdateCallback callback);

    /**
     * @brief Aktif çalışmakta olan alt süreci veya harici Windows sürecini canlı profilleme için ayarlar.
     */
    void setActiveProcess(HANDLE hProcess, DWORD pid, const std::string& name, bool isAttached = false);

    /**
     * @brief Canlı izlenen süreçten ayrılır (detach) ve göstergeleri bekleme durumuna döndürür.
     */
    void detachActiveProcess();

    // Gömülü Terminal (Left Pane) Komut ve Metin Yönetimi
    using CommandHandler = std::function<void(const std::string&)>;
    using InterruptHandler = std::function<void()>;
    void setCommandHandler(CommandHandler handler);
    void setInterruptHandler(InterruptHandler handler);
    void printTerminalText(const std::string& text);
    void clearTerminal(bool showPrompt = false);
    void printPrompt();

    // ── Renk Körlüğü Erişilebilirlik Temaları ──
    /** @brief Aktif temayı değiştirir ve arayüzü yeniden çizer. */
    void setTheme(ColorBlindTheme theme);
    /** @brief Aktif temayı döndürür. */
    ColorBlindTheme getTheme() const;
    /** @brief Sıradaki temaya geçer (Normal → Protan → Deutan → Tritan → Normal). */
    void cycleTheme();
    /** @brief Bir temanın paletini tamamen değiştirir (özelleştirme). */
    void setThemePalette(ColorBlindTheme theme, const ThemePalette& palette);
    /** @brief Bir temanın güncel paletini döndürür. */
    ThemePalette getThemePalette(ColorBlindTheme theme) const;
    /** @brief Paletteki tek bir rengi anahtar adıyla değiştirir (örn. "accentPrimary"). */
    bool setThemeColor(ColorBlindTheme theme, const std::string& key, COLORREF color);
    /** @brief Bir temayı fabrika ayarlarına döndürür. */
    void resetThemePalette(ColorBlindTheme theme);
    /** @brief Temaları INI dosyasından yükler (boş yol = exe yanındaki specter_themes.ini). */
    bool loadThemesFromFile(const std::string& path = "");
    /** @brief Temaları INI dosyasına kaydeder (boş yol = exe yanındaki specter_themes.ini). */
    bool saveThemesToFile(const std::string& path = "") const;
    /** @brief Fabrika çıkışı varsayılan paleti döndürür. */
    static ThemePalette defaultPalette(ColorBlindTheme theme);
    /** @brief Tema için okunabilir Türkçe ad. */
    static const char* themeDisplayName(ColorBlindTheme theme);

private:
    void guiThreadFunc(HINSTANCE hInstance);
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK TerminalEditProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void setupControls(HWND hWnd);
    void handleHScroll(HWND hWnd, WPARAM wParam, LPARAM lParam);
    void handleCommand(HWND hWnd, WPARAM wParam, LPARAM lParam);
    void onPaint(HWND hWnd);
    void onDrawItem(LPDRAWITEMSTRUCT pDIS);
    void replaceCurrentInput(const std::string& input);
    void flushTerminalQueue();
    void updateLayout(int clientWidth, int clientHeight);
    void handleTabCompletion();
    void resetTabCompletion();
    ThemePalette activePalette() const;
    void applyThemeChange();
    void handleThemeCommand(const std::string& cmd);
    std::string themeFilePath(const std::string& path) const;

private:
    HWND m_hWnd = NULL;                          ///< Win32 GUI Pencere Handle'ı
    DWORD m_guiThreadId = 0;                     ///< GUI mesaj döngüsü thread ID'si
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_windowReady{false};
    std::thread m_guiThread;
    std::mutex m_stateMutex;

    // Arka plan komut yürütme thread'i (güvenli kapatma için detach yerine join edilir)
    std::mutex m_cmdThreadMutex;
    std::thread m_cmdThread;
    std::atomic<bool> m_commandRunning{false};

    // Thread-güvenli terminal metin kuyruğu (cross-thread SendMessage deadlock önleme)
    struct TermOp {
        bool clear = false;
        std::string text;
    };
    std::mutex m_termQueueMutex;
    std::deque<TermOp> m_termQueue;

    DashboardState m_state;
    static constexpr size_t MAX_HISTORY_POINTS = 60;
    std::deque<MetricSample> m_history;

    SandboxUpdateCallback m_sandboxCallback = nullptr;

    // Görünüm (Viewport), En-Boy Oranı ve Dinamik Ölçekleme
    int m_viewportX = 0;
    int m_viewportY = 0;
    int m_viewportW = 1400;
    int m_viewportH = 800;
    double m_scale = 1.0;

    // Görsel Sandbox Limit Aşım Takibi
    bool m_lastBreachState = false;

    // Sol Panel Gömülü Terminal Kontrolleri
    HWND m_hTerminalEdit = NULL;
    HFONT m_hTermFont = NULL;
    HBRUSH m_hTermBrush = NULL;
    WNDPROC m_pfnOldEditProc = nullptr;
    CommandHandler m_commandHandler = nullptr;
    InterruptHandler m_interruptHandler = nullptr;

    std::vector<std::string> m_termHistory;
    int m_termHistoryIndex = -1;

    // Terminal Otomatik Tamamlama (Tab Completion) Durumu
    std::string m_lastTabPrefix;
    std::string m_tabBase;
    std::vector<std::string> m_tabMatches;
    size_t m_tabMatchIndex = 0;

    // Sağ Panel Win32 Kontrol Handle'ları
    HWND m_hTrackRam = NULL;
    HWND m_hTrackCpu = NULL;
    HWND m_hBtnToggleSandbox = NULL;
    HWND m_hBtnApply = NULL;
    HWND m_hLblRamVal = NULL;
    HWND m_hLblCpuVal = NULL;
    HWND m_hBtnTheme = NULL;                     ///< Başlık barındaki tema seçici buton

    // Erişilebilirlik Tema Durumu
    mutable std::mutex m_themeMutex;
    ThemePalette m_palettes[static_cast<int>(ColorBlindTheme::Count)];
    std::atomic<int> m_activeTheme{0};

    // GDI Kaynakları
    HBRUSH m_hStaticBrush = NULL;               ///< WM_CTLCOLORSTATIC için kart arkaplan fırçası

    // Canlı profilleme için aktif süreç ve Profiler
    HANDLE m_hActiveProcess = NULL;
    OSVisualizer::Profiler m_internalProfiler;

    // Boşta iken (Idle) SpecTer.exe'nin kendi canlı kernel verilerini göstermek için
    OSVisualizer::Profiler m_selfProfiler;
    OSVisualizer::ProcessMetrics m_selfMetrics;
    ULONGLONG m_lastSelfSampleTick = 0;

    // İnteraktif (Tıklanabilir / Açılır-Kapanır) Kernel Handle Tree durumu
    struct TreeHitbox {
        RECT rc;
        int nodeIndex;
    };
    bool m_treeExpanded[5] = { true, false, true, false, false }; // 0:Threads, 1:Handles, 2:Memory, 3:I/O, 4:Job
    std::vector<TreeHitbox> m_treeHitboxes;
    int m_hoveredTreeNode = -1;
};

} // namespace SpecTer

#endif // UI_ENGINE_H
