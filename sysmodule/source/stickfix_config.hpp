#pragma once
#include <stratosphere.hpp>
#include "stick_filter.h"

namespace ams::stickfix {

    constexpr inline const char ConfigDirectory[] = "sdmc:/config/stick-fix";
    constexpr inline const char ConfigPath[]      = "sdmc:/config/stick-fix/config.ini";
    constexpr inline const char StatsPath[]       = "sdmc:/config/stick-fix/stats.txt";

    struct Config {
        StickFilterConfig filter;
        bool mitm_homebrew;   /* aplicar tambem em homebrew aberto pelo hbmenu (para testar com o stickdiag) */
        bool write_stats;
    };

    /* Le o config.ini do SD (cria um com os valores padrao se nao existir). */
    void LoadConfig();
    const Config &GetConfig();

}
