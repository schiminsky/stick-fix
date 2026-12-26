#pragma once
#include <stratosphere.hpp>
#include "stick_filter.h"

namespace ams::stickfix {

    /*
     * Para cada app interceptado guardamos:
     *  - a shared memory de verdade do hid (so leitura);
     *  - uma copia nossa, que e a que o app recebe.
     * Uma thread copia de uma para a outra a cada 1 ms e, no caminho,
     * passa o analogico esquerdo do modo portatil pelo filtro.
     */
    class ShmemRelay {
        public:
            static constexpr size_t SharedMemorySize = 0x40000;
            static constexpr int    NumCommonLifos   = 7;
            static constexpr int    RingSize         = 64;
            static constexpr int    NpadCount        = 10;
        private:
            struct FilteredSample {
                u64 sampling_number;
                s32 x, y;
                bool changed;
            };
            struct LifoFilter {
                StickFilterState state;
                u64 last_sampling;
                u64 last_tail_sampling;
                FilteredSample ring[RingSize];
            };
        private:
            os::SharedMemoryType m_real;
            os::SharedMemoryType m_fake;
            const HidSharedMemory *m_src;
            HidSharedMemory *m_dst;
            bool m_ok;
            u32 m_tick;
            u64 m_last_tail_sampling[NpadCount][NumCommonLifos + 6];
            LifoFilter m_filters[NumCommonLifos];
        public:
            explicit ShmemRelay(os::NativeHandle real_handle);
            ~ShmemRelay();

            bool IsValid() const { return m_ok; }
            os::NativeHandle GetFakeHandle() const { return os::GetSharedMemoryHandle(std::addressof(m_fake)); }

            void Sync();
        private:
            void CopyNpadEntry(int index, bool full);
            void CopyCommonLifo(HidNpadCommonLifo *dst, const HidNpadCommonLifo *src, LifoFilter *filter);
    };

    /* Thread de copia (registra/remove relays). */
    void StartRelayThread();
    void RegisterRelay(ShmemRelay *relay);
    void UnregisterRelay(ShmemRelay *relay);

    struct Stats {
        u32 bridges_started;
        u32 bridges_recovered;
        u32 bridges_expired;
        u32 samples_bridged;
        u32 active_apps;
    };
    Stats GetStats();
    void StartStatsThread();

}
