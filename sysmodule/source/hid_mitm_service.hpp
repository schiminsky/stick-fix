#pragma once
#include <stratosphere.hpp>

/* IAppletResource: so precisamos do comando 0 (GetSharedMemoryHandle). */
#define STICKFIX_APPLET_RESOURCE_INTERFACE_INFO(C, H) \
    AMS_SF_METHOD_INFO(C, H, 0, Result, GetSharedMemoryHandle, (ams::sf::OutCopyHandle out), (out))

AMS_SF_DEFINE_INTERFACE(ams::stickfix, IAppletResource, STICKFIX_APPLET_RESOURCE_INTERFACE_INFO, 0x51C7F1A0)

/* hid: interceptamos so CreateAppletResource; o resto vai direto para o hid de verdade. */
#define STICKFIX_HID_MITM_INTERFACE_INFO(C, H) \
    AMS_SF_METHOD_INFO(C, H, 0, Result, CreateAppletResource, (ams::sf::Out<ams::sf::SharedPointer<ams::stickfix::IAppletResource>> out, const ams::sf::ClientAppletResourceUserId &aruid), (out, aruid))

AMS_SF_DEFINE_MITM_INTERFACE(ams::stickfix, IHidMitmInterface, STICKFIX_HID_MITM_INTERFACE_INFO, 0x51C7F1A1)

namespace ams::stickfix {

    class HidMitmService : public sf::MitmServiceImplBase {
        public:
            using MitmServiceImplBase::MitmServiceImplBase;
        public:
            static bool ShouldMitm(const sm::MitmProcessInfo &client_info);
        public:
            Result CreateAppletResource(sf::Out<sf::SharedPointer<IAppletResource>> out, const sf::ClientAppletResourceUserId &aruid);
    };
    static_assert(IsIHidMitmInterface<HidMitmService>);

}
