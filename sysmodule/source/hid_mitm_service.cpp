#include "hid_mitm_service.hpp"
#include "shmem_relay.hpp"
#include "stickfix_config.hpp"

namespace ams::stickfix {

    namespace {

        class AppletResource {
            private:
                ::Service m_real;
                std::unique_ptr<ShmemRelay> m_relay;
            public:
                AppletResource(::Service real, std::unique_ptr<ShmemRelay> relay) : m_real(real), m_relay(std::move(relay)) {
                    RegisterRelay(m_relay.get());
                }

                ~AppletResource() {
                    UnregisterRelay(m_relay.get());
                    m_relay.reset();
                    serviceClose(std::addressof(m_real));
                }

                Result GetSharedMemoryHandle(sf::OutCopyHandle out) {
                    /* O app recebe a nossa copia (filtrada) em vez da shared memory do hid. */
                    out.SetValue(m_relay->GetFakeHandle(), false);
                    R_SUCCEED();
                }
        };
        static_assert(IsIAppletResource<AppletResource>);

    }

    bool HidMitmService::ShouldMitm(const sm::MitmProcessInfo &client_info) {
        const auto &cfg = GetConfig();
        if (!cfg.filter.enabled) return false;
        if (ncm::IsApplicationId(client_info.program_id)) return true;
        if (cfg.mitm_homebrew && client_info.override_status.IsHbl()) return true;
        return false;
    }

    Result HidMitmService::CreateAppletResource(sf::Out<sf::SharedPointer<IAppletResource>> out, const sf::ClientAppletResourceUserId &aruid) {
        /* Cria o IAppletResource de verdade no hid, em nome do app. */
        const u64 aruid_value = static_cast<u64>(aruid.GetValue().value);
        ::Service real;
        R_TRY(serviceMitmDispatchIn(m_forward_service.get(), 0, aruid_value,
            .in_send_pid     = true,
            .out_num_objects = 1,
            .out_objects     = std::addressof(real),
            .override_pid    = m_client_info.process_id.value,
        ));
        const sf::cmif::DomainObjectId target_object_id{serviceGetObjectId(std::addressof(real))};

        /* Pega a shared memory de verdade. */
        ::Handle shmem_handle = INVALID_HANDLE;
        Result rc = serviceDispatch(std::addressof(real), 0,
            .out_handle_attrs = { SfOutHandleAttr_HipcCopy },
            .out_handles = std::addressof(shmem_handle),
        );
        if (R_FAILED(rc)) {
            serviceClose(std::addressof(real));
            R_THROW(sm::mitm::ResultShouldForwardToSession());
        }

        auto relay = std::make_unique<ShmemRelay>(shmem_handle);
        if (relay == nullptr || !relay->IsValid()) {
            /* Sem memoria para a copia: deixa o app falar direto com o hid. */
            relay.reset();
            serviceClose(std::addressof(real));
            R_THROW(sm::mitm::ResultShouldForwardToSession());
        }

        out.SetValue(sf::CreateSharedObjectEmplaced<IAppletResource, AppletResource>(real, std::move(relay)), target_object_id);
        R_SUCCEED();
    }

}
