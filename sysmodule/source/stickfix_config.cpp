#include "stickfix_config.hpp"

namespace ams::stickfix {

    namespace {

        constinit Config g_config = {};

        constexpr const char DefaultIni[] =
            "; stick-fix - camada de leitura do analogico esquerdo\n"
            "; Valores do analogico vao de 0 (centro) a 32767 (encostado na borda).\n"
            "; Mudancas valem depois de reiniciar o Switch.\n"
            "[stick-fix]\n"
            "; 0 desliga tudo (o hid passa direto, sem intercepcao)\n"
            "enabled=1\n"
            "; tempo maximo segurando o ultimo valor bom quando o contato cai (ms)\n"
            "bridge_ms=60\n"
            "; so corrige quedas a partir dessa forca (analogico firme)\n"
            "hold_min=20000\n"
            "; queda de forca numa unica leitura (5 ms) que conta como falha de contato\n"
            "drop_jump=14000\n"
            "; forca que conta como 'foi para outra direcao' durante a correcao\n"
            "return_min=12000\n"
            "; tolerancia de angulo (graus) para 'mesma direcao'\n"
            "angle_tol=35\n"
            "; zona morta interna contra drift (0 = desligada), com reescala ate a borda\n"
            "inner_deadzone=2000\n"
            "; 1 = aplicar tambem em homebrew aberto pelo hbmenu (ex.: stickdiag)\n"
            "homebrew=1\n"
            "; 1 = gravar contadores em sdmc:/config/stick-fix/stats.txt\n"
            "stats=1\n";

        s32 ParseInt(const char *s, s32 def) {
            bool neg = false; s32 v = 0; bool any = false;
            while (*s == ' ' || *s == '\t') s++;
            if (*s == '-') { neg = true; s++; }
            while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; any = true; if (v > 1000000) break; }
            return any ? (neg ? -v : v) : def;
        }

        void ApplyKey(const char *key, const char *val) {
            auto &f = g_config.filter;
            if      (!std::strcmp(key, "enabled"))        f.enabled        = ParseInt(val, 1) != 0;
            else if (!std::strcmp(key, "bridge_ms"))      f.bridge_samples = std::clamp<s32>(ParseInt(val, 60), 0, 500) / 5;
            else if (!std::strcmp(key, "hold_min"))       f.hold_min       = std::clamp<s32>(ParseInt(val, f.hold_min), 1000, 32767);
            else if (!std::strcmp(key, "drop_jump"))      f.drop_jump      = std::clamp<s32>(ParseInt(val, f.drop_jump), 1000, 32767);
            else if (!std::strcmp(key, "return_min"))     f.return_min     = std::clamp<s32>(ParseInt(val, f.return_min), 1000, 32767);
            else if (!std::strcmp(key, "angle_tol"))      f.angle_tol_deg  = std::clamp<s32>(ParseInt(val, f.angle_tol_deg), 1, 90);
            else if (!std::strcmp(key, "inner_deadzone")) f.inner_deadzone = std::clamp<s32>(ParseInt(val, f.inner_deadzone), 0, 16000);
            else if (!std::strcmp(key, "homebrew"))       g_config.mitm_homebrew = ParseInt(val, 1) != 0;
            else if (!std::strcmp(key, "stats"))          g_config.write_stats   = ParseInt(val, 1) != 0;
        }

        void ParseIni(char *text) {
            char *line = text;
            while (line && *line) {
                char *next = std::strchr(line, '\n');
                if (next) *next++ = '\0';
                char *cr = std::strchr(line, '\r'); if (cr) *cr = '\0';
                while (*line == ' ' || *line == '\t') line++;
                if (*line && *line != ';' && *line != '#' && *line != '[') {
                    char *eq = std::strchr(line, '=');
                    if (eq) {
                        *eq = '\0';
                        char *end = eq - 1;
                        while (end >= line && (*end == ' ' || *end == '\t')) *end-- = '\0';
                        ApplyKey(line, eq + 1);
                    }
                }
                line = next;
            }
        }

        void WriteDefault() {
            static_cast<void>(fs::CreateDirectory(ConfigDirectory));
            if (R_FAILED(fs::CreateFile(ConfigPath, 0))) return;
            fs::FileHandle file;
            if (R_FAILED(fs::OpenFile(std::addressof(file), ConfigPath, fs::OpenMode_Write | fs::OpenMode_AllowAppend))) return;
            static_cast<void>(fs::WriteFile(file, 0, DefaultIni, sizeof(DefaultIni) - 1, fs::WriteOption::Flush));
            fs::CloseFile(file);
        }

    }

    void LoadConfig() {
        stick_filter_default_config(std::addressof(g_config.filter));
        g_config.mitm_homebrew = true;
        g_config.write_stats   = true;

        fs::FileHandle file;
        if (R_FAILED(fs::OpenFile(std::addressof(file), ConfigPath, fs::OpenMode_Read))) {
            WriteDefault();
            return;
        }

        static char buf[4096];
        s64 size = 0;
        if (R_SUCCEEDED(fs::GetFileSize(std::addressof(size), file))) {
            size = std::min<s64>(size, sizeof(buf) - 1);
            if (R_FAILED(fs::ReadFile(file, 0, buf, size))) size = 0;
        } else {
            size = 0;
        }
        fs::CloseFile(file);
        buf[size] = '\0';
        ParseIni(buf);
    }

    const Config &GetConfig() { return g_config; }

}
