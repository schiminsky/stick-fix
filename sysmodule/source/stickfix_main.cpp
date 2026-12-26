/*
 * stick-fix - sysmodule que filtra o analogico esquerdo do Switch Lite.
 *
 * Intercepta o servico "hid" (so para jogos e, se quiser, homebrew), entrega
 * ao app uma copia da shared memory do hid e, nessa copia, corrige as quedas
 * de contato do analogico esquerdo e o drift perto do centro.
 */
#include <stratosphere.hpp>
#include "hid_mitm_service.hpp"
#include "shmem_relay.hpp"
#include "stickfix_config.hpp"

namespace ams {

    namespace {

        constexpr size_t MallocBufferSize = 1_MB;
        alignas(os::MemoryPageSize) constinit u8 g_malloc_buffer[MallocBufferSize];

        enum PortIndex {
            PortIndex_HidMitm,
            PortIndex_Count,
        };

        constexpr sm::ServiceName HidServiceName = sm::ServiceName::Encode("hid");
        constexpr size_t MaxSessions = 32;

        struct ServerOptions {
            static constexpr size_t PointerBufferSize   = 0x1000;
            static constexpr size_t MaxDomains          = 32;
            static constexpr size_t MaxDomainObjects    = 256;
            static constexpr bool CanDeferInvokeRequest = false;
            static constexpr bool CanManageMitmServers  = true;
        };

        class ServerManager final : public sf::hipc::ServerManager<PortIndex_Count, ServerOptions, MaxSessions> {
            private:
                virtual Result OnNeedsToAccept(int port_index, Server *server) override;
        };

        ServerManager g_server_manager;

        Result ServerManager::OnNeedsToAccept(int port_index, Server *server) {
            std::shared_ptr<::Service> fsrv;
            sm::MitmProcessInfo client_info;
            server->AcknowledgeMitmSession(std::addressof(fsrv), std::addressof(client_info));

            switch (port_index) {
                case PortIndex_HidMitm:
                    R_RETURN(this->AcceptMitmImpl(server, sf::CreateSharedObjectEmplaced<stickfix::IHidMitmInterface, stickfix::HidMitmService>(decltype(fsrv)(fsrv), client_info), fsrv));
                AMS_UNREACHABLE_DEFAULT_CASE();
            }
        }

        void MountSdCardWithRetry() {
            /* No boot o cartao pode demorar um pouco para ficar pronto. */
            for (int i = 0; i < 100; i++) {
                if (R_SUCCEEDED(fs::MountSdCard("sdmc"))) return;
                os::SleepThread(TimeSpan::FromMilliSeconds(100));
            }
        }

    }

    namespace init {

        void InitializeSystemModule() {
            R_ABORT_UNLESS(sm::Initialize());

            fs::InitializeForSystem();
            fs::SetEnabledAutoAbort(false);
        }

        void FinalizeSystemModule() { /* ... */ }

        void Startup() {
            init::InitializeAllocator(g_malloc_buffer, sizeof(g_malloc_buffer));
        }

    }

    void Main() {
        os::SetThreadNamePointer(os::GetCurrentThread(), "stickfix.Main");

        /* Atmosphere mais antigo do que o usado no build: nao arrisca, so nao intercepta. */
        /* (O CheckApiVersion padrao derrubaria o Switch num erro fatal.) */
        if (exosphere::GetApiInfo().GetVersion() < exosphere::GetVersion(ATMOSPHERE_RELEASE_VERSION)) {
            return;
        }

        MountSdCardWithRetry();
        stickfix::LoadConfig();

        if (!stickfix::GetConfig().filter.enabled) {
            /* Desligado no config.ini: nao intercepta nada. */
            return;
        }

        stickfix::StartRelayThread();
        if (stickfix::GetConfig().write_stats) {
            stickfix::StartStatsThread();
        }

        R_ABORT_UNLESS((g_server_manager.RegisterMitmServer<stickfix::HidMitmService>(PortIndex_HidMitm, HidServiceName)));
        g_server_manager.LoopProcess();
    }

}
