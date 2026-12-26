#include "shmem_relay.hpp"
#include "stickfix_config.hpp"

namespace ams::stickfix {

    namespace {

        constexpr int HandheldIndex = 8;      /* HidNpadIdType_Handheld */
        constexpr s32 StickButtonThreshold = 16384;
        constexpr u64 StickLMask = HidNpadButton_StickLLeft | HidNpadButton_StickLUp | HidNpadButton_StickLRight | HidNpadButton_StickLDown;

        static_assert(sizeof(HidSharedMemory) == ShmemRelay::SharedMemorySize);

        constexpr size_t MaxRelays = 16;
        constinit os::SdkMutex g_lock;
        constinit ShmemRelay *g_relays[MaxRelays] = {};
        constinit Stats g_stats = {};

        alignas(os::ThreadStackAlignment) constinit u8 g_relay_stack[0x4000];
        constinit os::ThreadType g_relay_thread;
        alignas(os::ThreadStackAlignment) constinit u8 g_stats_stack[0x3000];
        constinit os::ThreadType g_stats_thread;

        template<typename Lifo>
        void CopyRawLifo(Lifo *dst, const Lifo *src) {
            /* Copia as entradas antes do cabecalho, para o app nunca ver um "tail" apontando para lixo. */
            const HidCommonLifoHeader header = src->header;
            std::memcpy(dst->storage, src->storage, sizeof(src->storage));
            std::atomic_thread_fence(std::memory_order_release);
            dst->header = header;
        }

        template<typename Lifo>
        u64 NewestSampling(const Lifo *lifo) {
            const u64 tail = lifo->header.tail;
            if (tail >= std::size(lifo->storage)) return 0;
            return lifo->storage[tail].sampling_number;
        }

        void CopyRange(void *dst_base, const void *src_base, size_t start, size_t end) {
            std::memcpy(static_cast<u8 *>(dst_base) + start, static_cast<const u8 *>(src_base) + start, end - start);
        }

        void RelayThreadFunction(void *) {
            while (true) {
                {
                    std::scoped_lock lk(g_lock);
                    for (auto *relay : g_relays) {
                        if (relay != nullptr) relay->Sync();
                    }
                }
                os::SleepThread(TimeSpan::FromMilliSeconds(1));
            }
        }

        void StatsThreadFunction(void *) {
            Stats last = {};
            bool first = true;
            while (true) {
                os::SleepThread(TimeSpan::FromSeconds(5));
                const Stats cur = GetStats();
                if (!first && std::memcmp(&cur, &last, sizeof(cur)) == 0) continue;
                first = false;
                last = cur;

                char text[512];
                const auto &f = GetConfig().filter;
                const int len = util::SNPrintf(text, sizeof(text),
                    "stick-fix ativo\n"
                    "apps interceptados agora: %u\n"
                    "quedas detectadas: %u\n"
                    "quedas corrigidas (contato voltou): %u\n"
                    "soltas depois do tempo maximo: %u\n"
                    "leituras corrigidas: %u (%u ms)\n"
                    "config: bridge_ms=%d hold_min=%d drop_jump=%d return_min=%d angle_tol=%d inner_deadzone=%d\n",
                    cur.active_apps, cur.bridges_started, cur.bridges_recovered, cur.bridges_expired,
                    cur.samples_bridged, cur.samples_bridged * 5,
                    f.bridge_samples * 5, f.hold_min, f.drop_jump, f.return_min, f.angle_tol_deg, f.inner_deadzone);

                static_cast<void>(fs::DeleteFile(StatsPath));
                if (R_FAILED(fs::CreateFile(StatsPath, 0))) continue;
                fs::FileHandle file;
                if (R_FAILED(fs::OpenFile(std::addressof(file), StatsPath, fs::OpenMode_Write | fs::OpenMode_AllowAppend))) continue;
                static_cast<void>(fs::WriteFile(file, 0, text, len, fs::WriteOption::Flush));
                fs::CloseFile(file);
            }
        }

    }

    ShmemRelay::ShmemRelay(os::NativeHandle real_handle) : m_src(nullptr), m_dst(nullptr), m_ok(false), m_tick(0) {
        std::memset(m_last_tail_sampling, 0xFF, sizeof(m_last_tail_sampling));
        for (auto &f : m_filters) {
            stick_filter_reset(std::addressof(f.state));
            f.last_sampling = 0;
            f.last_tail_sampling = 0;
            std::memset(f.ring, 0, sizeof(f.ring));
        }

        os::AttachSharedMemory(std::addressof(m_real), SharedMemorySize, real_handle, true);
        m_src = static_cast<const HidSharedMemory *>(os::MapSharedMemory(std::addressof(m_real), os::MemoryPermission_ReadOnly));
        if (m_src == nullptr) return;

        if (R_FAILED(os::CreateSharedMemory(std::addressof(m_fake), SharedMemorySize, os::MemoryPermission_ReadWrite, os::MemoryPermission_ReadOnly))) {
            os::UnmapSharedMemory(std::addressof(m_real));
            m_src = nullptr;
            return;
        }
        m_dst = static_cast<HidSharedMemory *>(os::MapSharedMemory(std::addressof(m_fake), os::MemoryPermission_ReadWrite));
        if (m_dst == nullptr) {
            os::DestroySharedMemory(std::addressof(m_fake));
            os::UnmapSharedMemory(std::addressof(m_real));
            m_src = nullptr;
            return;
        }

        /* Copia inicial completa. */
        std::memcpy(m_dst, m_src, SharedMemorySize);
        m_ok = true;
    }

    ShmemRelay::~ShmemRelay() {
        if (m_dst != nullptr) {
            os::UnmapSharedMemory(std::addressof(m_fake));
            os::DestroySharedMemory(std::addressof(m_fake));
        }
        if (m_src != nullptr) {
            os::UnmapSharedMemory(std::addressof(m_real));
        }
        os::DestroySharedMemory(std::addressof(m_real));
    }

    void ShmemRelay::CopyCommonLifo(HidNpadCommonLifo *dst, const HidNpadCommonLifo *src, LifoFilter *filter) {
        const HidCommonLifoHeader header = src->header;
        HidNpadCommonStateAtomicStorage storage[17];
        std::memcpy(storage, src->storage, sizeof(storage));

        if (filter != nullptr && header.tail < 17) {
            const auto &cfg = GetConfig().filter;
            const int count = static_cast<int>(std::min<u64>(header.count, 17));

            /* Passa pelo filtro as amostras novas, da mais antiga para a mais nova. */
            for (int k = count - 1; k >= 0; k--) {
                const auto &e = storage[(header.tail + 17 - k) % 17];
                const u64 sn = e.state.sampling_number;
                if (e.sampling_number != sn) continue;              /* entrada sendo escrita */
                if (sn <= filter->last_sampling && filter->last_sampling != 0) continue;
                if (filter->last_sampling != 0 && sn > filter->last_sampling + 32) stick_filter_reset(std::addressof(filter->state)); /* pulou muito: recomeca */

                const auto before = filter->state;
                s32 fx, fy;
                const bool changed = stick_filter_process(std::addressof(cfg), std::addressof(filter->state), e.state.analog_stick_l.x, e.state.analog_stick_l.y, std::addressof(fx), std::addressof(fy));
                filter->ring[sn % RingSize] = FilteredSample{ sn, fx, fy, changed };
                filter->last_sampling = sn;

                if (filter == std::addressof(m_filters[1])) { /* estatisticas so do lifo do modo portatil */
                    g_stats.bridges_started   += filter->state.bridges_started   - before.bridges_started;
                    g_stats.bridges_recovered += filter->state.bridges_recovered - before.bridges_recovered;
                    g_stats.bridges_expired   += filter->state.bridges_expired   - before.bridges_expired;
                    g_stats.samples_bridged   += filter->state.samples_bridged   - before.samples_bridged;
                }
            }

            /* Aplica o valor filtrado em todas as entradas que ja passaram pelo filtro. */
            for (auto &e : storage) {
                const u64 sn = e.state.sampling_number;
                const auto &smp = filter->ring[sn % RingSize];
                if (smp.sampling_number != sn || !smp.changed || e.sampling_number != sn) continue;
                e.state.analog_stick_l.x = smp.x;
                e.state.analog_stick_l.y = smp.y;
                u64 b = e.state.buttons & ~StickLMask;
                if (smp.x < -StickButtonThreshold) b |= HidNpadButton_StickLLeft;
                if (smp.x >  StickButtonThreshold) b |= HidNpadButton_StickLRight;
                if (smp.y >  StickButtonThreshold) b |= HidNpadButton_StickLUp;
                if (smp.y < -StickButtonThreshold) b |= HidNpadButton_StickLDown;
                e.state.buttons = b;
            }
        }

        std::memcpy(dst->storage, storage, sizeof(storage));
        std::atomic_thread_fence(std::memory_order_release);
        dst->header = header;
    }

    void ShmemRelay::CopyNpadEntry(int index, bool full) {
        const auto &src = m_src->npad.entries[index].internal_state;
        auto &dst = m_dst->npad.entries[index].internal_state;

        if (full) {
            /* Partes que nao sao lifo (cores, propriedades, bateria, gc trigger...). */
            const size_t lifos_start = offsetof(HidNpadInternalState, full_key_lifo);
            const size_t lifos_end   = offsetof(HidNpadInternalState, joy_right_six_axis_sensor_lifo) + sizeof(src.joy_right_six_axis_sensor_lifo);
            CopyRange(std::addressof(dst), std::addressof(src), 0, lifos_start);
            CopyRange(std::addressof(dst), std::addressof(src), lifos_end, sizeof(HidNpadInternalState));
        } else if (src.style_set == 0) {
            return;   /* controle nao conectado */
        }

        const HidNpadCommonLifo *src_common[NumCommonLifos] = { &src.full_key_lifo, &src.handheld_lifo, &src.joy_dual_lifo, &src.joy_left_lifo, &src.joy_right_lifo, &src.palma_lifo, &src.system_ext_lifo };
        HidNpadCommonLifo *dst_common[NumCommonLifos]       = { &dst.full_key_lifo, &dst.handheld_lifo, &dst.joy_dual_lifo, &dst.joy_left_lifo, &dst.joy_right_lifo, &dst.palma_lifo, &dst.system_ext_lifo };

        for (int k = 0; k < NumCommonLifos; k++) {
            const u64 newest = NewestSampling(src_common[k]);
            if (!full && newest == m_last_tail_sampling[index][k]) continue;
            m_last_tail_sampling[index][k] = newest;
            LifoFilter *filter = (index == HandheldIndex && GetConfig().filter.enabled) ? std::addressof(m_filters[k]) : nullptr;
            CopyCommonLifo(dst_common[k], src_common[k], filter);
        }

        const HidNpadSixAxisSensorLifo *src_six[6] = { &src.full_key_six_axis_sensor_lifo, &src.handheld_six_axis_sensor_lifo, &src.joy_dual_left_six_axis_sensor_lifo, &src.joy_dual_right_six_axis_sensor_lifo, &src.joy_left_six_axis_sensor_lifo, &src.joy_right_six_axis_sensor_lifo };
        HidNpadSixAxisSensorLifo *dst_six[6]       = { &dst.full_key_six_axis_sensor_lifo, &dst.handheld_six_axis_sensor_lifo, &dst.joy_dual_left_six_axis_sensor_lifo, &dst.joy_dual_right_six_axis_sensor_lifo, &dst.joy_left_six_axis_sensor_lifo, &dst.joy_right_six_axis_sensor_lifo };

        for (int k = 0; k < 6; k++) {
            const u64 newest = NewestSampling(src_six[k]);
            if (!full && newest == m_last_tail_sampling[index][NumCommonLifos + k]) continue;
            m_last_tail_sampling[index][NumCommonLifos + k] = newest;
            CopyRawLifo(dst_six[k], src_six[k]);
        }
    }

    void ShmemRelay::Sync() {
        if (!m_ok) return;
        const bool full = (m_tick % 16) == 0;

        /* Tudo que nao e npad (touch, teclado, botoes HOME/captura, gestos...): a cada 4 ms. */
        if ((m_tick % 4) == 0) {
            CopyRange(m_dst, m_src, 0, offsetof(HidSharedMemory, npad));
            CopyRange(m_dst, m_src, offsetof(HidSharedMemory, gesture), SharedMemorySize);
        }

        for (int i = 0; i < NpadCount; i++) {
            CopyNpadEntry(i, full);
        }

        m_tick++;
    }

    void RegisterRelay(ShmemRelay *relay) {
        std::scoped_lock lk(g_lock);
        for (auto &slot : g_relays) {
            if (slot == nullptr) { slot = relay; g_stats.active_apps++; return; }
        }
    }

    void UnregisterRelay(ShmemRelay *relay) {
        std::scoped_lock lk(g_lock);
        for (auto &slot : g_relays) {
            if (slot == relay) { slot = nullptr; g_stats.active_apps--; return; }
        }
    }

    Stats GetStats() {
        std::scoped_lock lk(g_lock);
        return g_stats;
    }

    void StartRelayThread() {
        R_ABORT_UNLESS(os::CreateThread(std::addressof(g_relay_thread), RelayThreadFunction, nullptr, g_relay_stack, sizeof(g_relay_stack), 20));
        os::SetThreadNamePointer(std::addressof(g_relay_thread), "stickfix.Relay");
        os::StartThread(std::addressof(g_relay_thread));
    }

    void StartStatsThread() {
        R_ABORT_UNLESS(os::CreateThread(std::addressof(g_stats_thread), StatsThreadFunction, nullptr, g_stats_stack, sizeof(g_stats_stack), 50));
        os::SetThreadNamePointer(std::addressof(g_stats_thread), "stickfix.Stats");
        os::StartThread(std::addressof(g_stats_thread));
    }

}
