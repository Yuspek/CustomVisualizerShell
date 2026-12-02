#ifndef PROFILER_H
#define PROFILER_H

#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <vector>
#include "ShellCore.h"

namespace OSVisualizer {

/**
 * @struct ProcessMetrics
 * @brief 3. Üye Sorumluluğu: Anlık CPU, RAM, Thread ve Handle sayımlarını tutan metrik yapısı.
 */
struct ProcessMetrics {
    size_t workingSetSizeMB = 0;
    size_t peakWorkingSetSizeMB = 0;
    size_t privateBytesMB = 0;
    double cpuUsagePercent = 0.0;
    DWORD openHandleCount = 0;
    DWORD gdiObjectCount = 0;      ///< GetGuiResources(GR_GDIOBJECTS)
    DWORD userObjectCount = 0;     ///< GetGuiResources(GR_USEROBJECTS)
    DWORD pageFaultCount = 0;      ///< PSAPI PageFaultCount
    ULONGLONG ioReadKB = 0;        ///< GetProcessIoCounters ReadTransferCount (KB)
    ULONGLONG ioWriteKB = 0;       ///< GetProcessIoCounters WriteTransferCount (KB)
    DWORD threadCount = 0;
    std::vector<DWORD> threadIds;  ///< Toolhelp32Snapshot ile alınan canlı Thread ID (TID) listesi
};

/**
 * @class Profiler
 * @brief 3. Üye Sorumluluğu: GetProcessMemoryInfo, GetProcessTimes ve Toolhelp32 API ile izleme motoru.
 */
class Profiler {
public:
    Profiler()
        : m_prevKernelTime(0)
        , m_prevUserTime(0)
        , m_prevWallTime(0)
        , m_prevPid(0) {}
    ~Profiler() = default;

    /**
     * @brief CPU delta hesabı için tutulan önceki ölçüm değerlerini sıfırlar.
     *        Farklı bir sürece geçildiğinde otomatik olarak da çağrılır.
     */
    void reset() {
        m_prevKernelTime = 0;
        m_prevUserTime   = 0;
        m_prevWallTime   = 0;
        m_prevPid        = 0;
    }

    /**
     * @brief Sürecin anlık RAM ve CPU kullanımını hesaplar.
     *
     * Win32 API Çağrıları:
     *   - GetProcessMemoryInfo : RAM (WorkingSet) ölçümü
     *   - GetProcessTimes      : CPU zamanı hesaplaması
     *   - CreateToolhelp32Snapshot + Thread32First/Next : Thread sayımı
     *   - GetProcessHandleCount: Açık handle sayısı
     */
    ProcessMetrics sampleProcess(HANDLE hProcess);

private:
    /// @brief CPU delta hesabı için önceki ölçüm değerleri (100-nanosecond FILETIME birimleri)
    ULONGLONG m_prevKernelTime;  ///< Önceki Kernel zamanı
    ULONGLONG m_prevUserTime;    ///< Önceki User zamanı
    ULONGLONG m_prevWallTime;    ///< Önceki duvar saati (wall clock) zamanı
    DWORD     m_prevPid;         ///< Önceki ölçümün yapıldığı sürecin PID'si
};

} // namespace OSVisualizer

#endif // PROFILER_H
