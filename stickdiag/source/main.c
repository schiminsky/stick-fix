// stickdiag - diagnostico do analogico esquerdo (feito para o Switch Lite)
//
// Le TODAS as amostras do hid (historico de 17 estados por frame, por sampling_number),
// mostra alcance por direcao, detecta "quedas" (stick pra baixo que cai pro centro e volta)
// e grava CSV no SD.
//
// Controles:
//   A  - iniciar/parar gravacao (sdmc:/stickdiag/log_NN.csv)
//   X  - zerar estatisticas
//   Y  - teste de override HDLS (segure o analogico PRA CIMA durante 3s)
//   +  - sair

#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>

#define MAX_SAMPLES   (60 * 1000)   // ~60s+ de amostras
#define ACTIVE_THR    16000         // |y| acima disso = "segurando"
#define DEADZONE      8000          // magnitude abaixo disso = centro
#define GAP_MAX_NS    300000000ULL  // queda que volta em ate 300ms = mau contato

typedef struct {
    u64 sampling;
    u64 t_ns;
    s32 x, y;
    u8  mode;      // 0 = normal, 1 = durante override HDLS
} Sample;

static Sample g_log[MAX_SAMPLES];
static int    g_log_n = 0;
static bool   g_recording = false;

// estatisticas
static s32 g_min_x, g_max_x, g_min_y, g_max_y;
static u64 g_samples_total, g_missed_samples;
static u64 g_dt_min_ns, g_dt_max_ns, g_dt_sum_ns, g_dt_n;
static int g_drop_down, g_drop_other;
static u64 g_gap_max_ns, g_gap_sum_ns;
static int g_weak_down;       // segurando pra baixo mas magnitude entre DEADZONE e ACTIVE_THR
static s32 g_hold_down_min;   // menor |y| observado durante segurada pra baixo (fora quedas)

// detector de queda
static int  g_dir = 0;        // 0 nada, 1 baixo, 2 outra direcao
static bool g_in_gap = false;
static u64  g_gap_start = 0;
static int  g_gap_dir = 0;

static void reset_stats(void) {
    g_min_x = g_min_y = 0; g_max_x = g_max_y = 0;
    g_samples_total = g_missed_samples = 0;
    g_dt_min_ns = ~0ULL; g_dt_max_ns = 0; g_dt_sum_ns = 0; g_dt_n = 0;
    g_drop_down = g_drop_other = 0;
    g_gap_max_ns = g_gap_sum_ns = 0;
    g_weak_down = 0;
    g_hold_down_min = 32767;
    g_dir = 0; g_in_gap = false;
}

static int classify(s32 x, s32 y) {
    // y negativo = baixo na libnx
    if (y < -ACTIVE_THR && -y >= abs(x)) return 1;
    if (abs(x) > ACTIVE_THR || y > ACTIVE_THR) return 2;
    return 0;
}

static void process_sample(s32 x, s32 y, u64 t_ns) {
    if (x < g_min_x) g_min_x = x;
    if (x > g_max_x) g_max_x = x;
    if (y < g_min_y) g_min_y = y;
    if (y > g_max_y) g_max_y = y;

    double mag = sqrt((double)x * x + (double)y * y);
    int d = classify(x, y);

    if (g_in_gap) {
        if (d == g_gap_dir && d != 0) {
            u64 gap = t_ns - g_gap_start;
            if (gap <= GAP_MAX_NS) {
                if (d == 1) g_drop_down++; else g_drop_other++;
                g_gap_sum_ns += gap;
                if (gap > g_gap_max_ns) g_gap_max_ns = gap;
            }
            g_in_gap = false;
            g_dir = d;
        } else if (t_ns - g_gap_start > GAP_MAX_NS) {
            g_in_gap = false;   // soltou de verdade
            g_dir = d;
        }
        return;
    }

    if (g_dir != 0 && mag < DEADZONE) {
        g_in_gap = true;
        g_gap_start = t_ns;
        g_gap_dir = g_dir;
        return;
    }

    if (g_dir == 1 && d != 1 && mag >= DEADZONE && y < 0 && -y >= abs(x)) g_weak_down++;
    if (d == 1 && -y < g_hold_down_min) g_hold_down_min = -y;
    if (d != 0) g_dir = d;
    else if (mag < DEADZONE) g_dir = 0;
}

// ---------- leitura de amostras ----------
static u64 g_last_sampling = 0;
static u64 g_last_t_ns = 0;

static void read_samples(u8 mode) {
    HidNpadHandheldState st[17];
    size_t n = hidGetNpadStatesHandheld(HidNpadIdType_Handheld, st, 17);
    // st[0] e o mais recente; processa do mais antigo pro mais novo
    for (int i = (int)n - 1; i >= 0; i--) {
        if (!(st[i].attributes & HidNpadAttribute_IsConnected)) continue;
        u64 s = st[i].sampling_number;
        if (s <= g_last_sampling && g_last_sampling != 0) continue;
        u64 t = armTicksToNs(armGetSystemTick());
        if (g_last_sampling != 0 && s > g_last_sampling + 1) g_missed_samples += s - g_last_sampling - 1;
        g_last_sampling = s;
        g_samples_total++;

        // intervalo entre frames de leitura (aprox; amostras do mesmo lote tem o mesmo t)
        if (g_last_t_ns && t > g_last_t_ns) {
            u64 dt = t - g_last_t_ns;
            if (dt < g_dt_min_ns) g_dt_min_ns = dt;
            if (dt > g_dt_max_ns) g_dt_max_ns = dt;
            g_dt_sum_ns += dt; g_dt_n++;
        }
        g_last_t_ns = t;

        s32 x = st[i].analog_stick_l.x, y = st[i].analog_stick_l.y;
        process_sample(x, y, t);

        if (g_recording && g_log_n < MAX_SAMPLES) {
            g_log[g_log_n++] = (Sample){ s, t, x, y, mode };
            if (g_log_n >= MAX_SAMPLES) g_recording = false;
        }
    }
}

static char g_msg[160] = "";

static void save_log(void) {
    mkdir("sdmc:/stickdiag", 0777);
    char path[64];
    for (int i = 0; i < 100; i++) {
        snprintf(path, sizeof(path), "sdmc:/stickdiag/log_%02d.csv", i);
        FILE *f = fopen(path, "r");
        if (f) { fclose(f); continue; }
        f = fopen(path, "w");
        if (!f) { snprintf(g_msg, sizeof(g_msg), "ERRO ao criar %s", path); return; }
        fprintf(f, "sampling,t_ms,x,y,mode\n");
        u64 t0 = g_log_n ? g_log[0].t_ns : 0;
        for (int k = 0; k < g_log_n; k++)
            fprintf(f, "%lu,%.3f,%d,%d,%u\n", g_log[k].sampling,
                    (g_log[k].t_ns - t0) / 1e6, g_log[k].x, g_log[k].y, g_log[k].mode);
        fclose(f);
        snprintf(g_msg, sizeof(g_msg), "Salvo %s (%d amostras)", path, g_log_n);
        return;
    }
    snprintf(g_msg, sizeof(g_msg), "ERRO: ja existem 100 logs");
}

// ---------- teste HDLS ----------
static HiddbgHdlsSessionId g_hdls_session;
static bool g_hdls_ok = false;
alignas(0x1000) static u8 g_hdls_buf[0x1000];
static HiddbgHdlsStateList g_hdls_list;
static char g_hdls_info[400] = "";

static void hdls_init(void) {
    if (R_FAILED(hiddbgInitialize())) { snprintf(g_hdls_info, sizeof(g_hdls_info), "hiddbgInitialize falhou"); return; }
    Result rc = hiddbgAttachHdlsWorkBuffer(&g_hdls_session, g_hdls_buf, sizeof(g_hdls_buf));
    if (R_FAILED(rc)) { snprintf(g_hdls_info, sizeof(g_hdls_info), "AttachHdlsWorkBuffer falhou 0x%x", rc); return; }
    g_hdls_ok = true;
}

static void hdls_exit(void) {
    if (g_hdls_ok) hiddbgReleaseHdlsWorkBuffer(g_hdls_session);
    hiddbgExit();
}

static void hdls_list_devices(void) {
    if (!g_hdls_ok) return;
    memset(&g_hdls_list, 0, sizeof(g_hdls_list));
    Result rc = hiddbgDumpHdlsStates(g_hdls_session, &g_hdls_list);
    int off = snprintf(g_hdls_info, sizeof(g_hdls_info), "Dump rc=0x%x entradas=%d:", rc, g_hdls_list.total_entries);
    for (int i = 0; i < g_hdls_list.total_entries && off < (int)sizeof(g_hdls_info) - 32; i++)
        off += snprintf(g_hdls_info + off, sizeof(g_hdls_info) - off, " [type=%u if=%u]",
                        g_hdls_list.entries[i].device.deviceType, g_hdls_list.entries[i].device.npadInterfaceType);
}

// Override: escreve stick PRA BAIXO no(s) dispositivo(s) fisico(s) enquanto o usuario segura PRA CIMA.
// Se a leitura mostrar cima -> lemos o fisico. Se mostrar baixo -> lemos o injetado. Misturado -> brigam.
static int g_ov_up, g_ov_down, g_ov_other;

static void hdls_override_frame(bool active) {
    for (int i = 0; i < g_hdls_list.total_entries; i++) {
        HiddbgHdlsState s = g_hdls_list.entries[i].state;
        s.buttons = 0;
        s.analog_stick_l.x = 0;
        s.analog_stick_l.y = active ? -30000 : 0;
        s.analog_stick_r.x = 0; s.analog_stick_r.y = 0;
        hiddbgSetHdlsState(g_hdls_list.entries[i].handle, &s);
    }
}

static void run_override_test(PrintConsole *con) {
    if (!g_hdls_ok) { snprintf(g_msg, sizeof(g_msg), "HDLS indisponivel"); return; }
    hdls_list_devices();
    g_ov_up = g_ov_down = g_ov_other = 0;

    // contagem regressiva para o usuario segurar pra cima
    for (int c = 3; c > 0; c--) {
        consoleClear();
        printf("\n\n  TESTE HDLS: segure o analogico esquerdo PRA CIMA\n\n  comeca em %d...\n", c);
        consoleUpdate(con);
        svcSleepThread(1000000000ULL);
    }

    bool was_rec = g_recording;
    if (!was_rec) { g_log_n = 0; g_recording = true; }

    // 3 fases de 2s cada, com intervalos de injecao diferentes (mode 1, 2, 3 no CSV)
    static const u64 rates_ns[3] = { 4000000ULL, 1000000ULL, 250000ULL };
    for (int ph = 0; ph < 3; ph++) {
        u64 start = armGetSystemTick();
        u64 last_ui = 0;
        while (armTicksToNs(armGetSystemTick() - start) < 2000000000ULL) {
            hdls_override_frame(true);
            HidNpadHandheldState st;
            if (hidGetNpadStatesHandheld(HidNpadIdType_Handheld, &st, 1)) {
                s32 y = st.analog_stick_l.y;
                if (y > ACTIVE_THR) g_ov_up++;
                else if (y < -ACTIVE_THR) g_ov_down++;
                else g_ov_other++;
            }
            read_samples((u8)(ph + 1));
            u64 now = armTicksToNs(armGetSystemTick());
            if (now - last_ui > 100000000ULL) {   // atualiza a tela a cada 100ms
                last_ui = now;
                consoleClear();
                printf("\n\n  OVERRIDE ATIVO (fase %d/3, %.2f ms) - segure PRA CIMA\n\n  cima=%d  baixo=%d  outro=%d\n",
                       ph + 1, rates_ns[ph] / 1e6, g_ov_up, g_ov_down, g_ov_other);
                consoleUpdate(con);
            }
            svcSleepThread(rates_ns[ph]);
        }
    }
    // devolve ao neutro
    hdls_override_frame(false);
    svcSleepThread(50000000ULL);

    // checa se o stick volta a responder depois de soltar
    consoleClear();
    printf("\n\n  Pode SOLTAR o analogico.\n  Depois mexa pra baixo uma vez.\n");
    consoleUpdate(con);
    svcSleepThread(2000000000ULL);

    if (!was_rec) { g_recording = false; save_log(); }
    const char *res = (g_ov_up > g_ov_down * 4) ? "leitura = FISICO" :
                      (g_ov_down > g_ov_up * 4) ? "leitura = INJETADO" : "leitura = MISTURADA";
    snprintf(g_msg, sizeof(g_msg), "HDLS: cima=%d baixo=%d outro=%d -> %s", g_ov_up, g_ov_down, g_ov_other, res);
}

// ---------- UI ----------
static void bar(const char *label, s32 v) {
    // barra de -32767..32767 em 41 colunas
    int pos = (int)((v + 32768) * 40 / 65535);
    printf("  %s %6d [", label, v);
    for (int i = 0; i <= 40; i++) putchar(i == pos ? '#' : (i == 20 ? '|' : '-'));
    printf("]\n");
}

int main(int argc, char **argv) {
    PrintConsole *con = consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    hdls_init();
    reset_stats();

    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) break;
        if (down & HidNpadButton_X) { reset_stats(); snprintf(g_msg, sizeof(g_msg), "Estatisticas zeradas"); }
        if (down & HidNpadButton_A) {
            if (!g_recording) { g_log_n = 0; g_recording = true; snprintf(g_msg, sizeof(g_msg), "Gravando..."); }
            else { g_recording = false; save_log(); }
        }
        if (down & HidNpadButton_Y) run_override_test(con);

        read_samples(0);

        HidNpadHandheldState cur = {0};
        hidGetNpadStatesHandheld(HidNpadIdType_Handheld, &cur, 1);
        s32 x = cur.analog_stick_l.x, y = cur.analog_stick_l.y;
        double mag = sqrt((double)x * x + (double)y * y);
        double ang = atan2((double)y, (double)x) * 180.0 / M_PI;

        consoleClear();
        printf("stickdiag - analogico esquerdo (Switch Lite)\n");
        printf("A=gravar  X=zerar  Y=teste HDLS  +=sair\n\n");
        bar("X", x);
        bar("Y", y);
        printf("  magnitude %6.0f  angulo %7.1f\n\n", mag, ang);

        printf("Alcance maximo por direcao (ideal ~32000):\n");
        printf("  baixo %6d   cima %6d   esq %6d   dir %6d\n\n", -g_min_y, g_max_y, -g_min_x, g_max_x);

        printf("Segurando pra BAIXO:\n");
        printf("  quedas pro centro que voltaram: %d  (outras direcoes: %d)\n", g_drop_down, g_drop_other);
        int drops = g_drop_down + g_drop_other;
        printf("  duracao da queda: media %.1f ms  max %.1f ms\n",
               drops ? (g_gap_sum_ns / (double)drops) / 1e6 : 0.0, g_gap_max_ns / 1e6);
        printf("  amostras 'fracas' (entre zona morta e ativo): %d\n", g_weak_down);
        printf("  menor |y| enquanto segurava: %d\n\n", g_hold_down_min == 32767 ? 0 : g_hold_down_min);

        printf("Amostras: %lu  perdidas: %lu  intervalo leitura %.1f-%.1f ms\n",
               g_samples_total, g_missed_samples,
               g_dt_n ? g_dt_min_ns / 1e6 : 0.0, g_dt_max_ns / 1e6);
        printf("Gravacao: %s (%d amostras)\n\n", g_recording ? "LIGADA" : "desligada", g_log_n);
        if (g_hdls_info[0]) printf("%s\n", g_hdls_info);
        printf("%s\n", g_msg);

        consoleUpdate(con);
    }

    if (g_recording) save_log();
    hdls_exit();
    consoleExit(con);
    return 0;
}
