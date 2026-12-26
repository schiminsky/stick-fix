# stick-fix

Sysmodule para Nintendo Switch (Atmosphère) que coloca uma camada de leitura
entre o analógico esquerdo e o jogo, para corrigir **quedas de contato** e
**drift** em analógicos gastos. Feito para um Switch Lite cujo analógico
esquerdo às vezes "solta" sozinho quando está pra baixo.

## Como funciona

O stick-fix intercepta o serviço `hid` (via mitm do Atmosphère), mas só para
jogos e, se você quiser, para homebrew aberto pelo hbmenu. O sistema
(menu HOME, configurações) continua falando direto com o `hid`.

Quando o jogo pede a shared memory do `hid`, ele recebe uma cópia mantida pelo
stick-fix. Uma thread atualiza essa cópia a cada 1 ms e, no caminho, passa o
analógico esquerdo do modo portátil por um filtro:

1. **Ponte de quedas.** Se o analógico estava firme numa direção (força ≥
   `hold_min`) e despencou mais de `drop_jump` numa única leitura (5 ms), isso
   não é o polegar soltando: é falha de contato. O filtro segura o último valor
   bom por até `bridge_ms`. Se o contato volta na mesma direção, a queda some.
   Se você for para outra direção, ele solta na hora. Se nada volta, ele solta
   depois de `bridge_ms` (era uma soltura de verdade, só que muito rápida).
   Uma soltura normal passa por valores intermediários (32000 → 15000 → 5000)
   e não é afetada.
2. **Zona morta interna contra drift.** Valores abaixo de `inner_deadzone`
   viram centro, e o resto é reescalado para você continuar alcançando a borda.

Os botões virtuais do analógico (`StickLDown` etc.) são recalculados quando o
filtro muda um valor, para os jogos que leem o analógico como direcional.

Os outros controles, touch, giroscópio e botões são copiados sem alteração.

## Instalação

Copie a pasta `atmosphere` de `dist/` (ou do zip da release) para a raiz do SD
e reinicie o Switch.

```
sdmc:/atmosphere/contents/4200000000005710/exefs.nsp
sdmc:/atmosphere/contents/4200000000005710/flags/boot2.flag
sdmc:/atmosphere/contents/4200000000005710/toolbox.json
```

No primeiro boot ele cria `sdmc:/config/stick-fix/config.ini` com os valores
padrão. Para desligar sem apagar nada, use `enabled=0` e reinicie (ou desligue
pelo ovl-sysmodules, se você usa Tesla).

## Configuração (`sdmc:/config/stick-fix/config.ini`)

| chave | padrão | o que faz |
|---|---|---|
| `enabled` | 1 | 0 desliga tudo: o `hid` passa direto |
| `bridge_ms` | 60 | tempo máximo segurando o último valor bom |
| `hold_min` | 20000 | força mínima para contar como "segurando firme" |
| `drop_jump` | 14000 | queda numa única leitura que conta como falha |
| `return_min` | 12000 | força que conta como "foi para outra direção" |
| `angle_tol` | 35 | tolerância de ângulo (graus) para "mesma direção" |
| `inner_deadzone` | 2000 | zona morta interna (0 desliga) |
| `homebrew` | 1 | aplicar também em homebrew do hbmenu |
| `stats` | 1 | gravar contadores em `sdmc:/config/stick-fix/stats.txt` |

Os valores do analógico vão de 0 (centro) a 32767 (borda). As mudanças valem
depois de reiniciar.

## Conferindo se está funcionando

- `sdmc:/config/stick-fix/stats.txt` mostra quantos apps estão interceptados e
  quantas quedas foram detectadas e corrigidas.
- O `stickdiag` (pasta `stickdiag/`) mostra o analógico como o app vê. Com
  `homebrew=1`, ele já recebe a leitura filtrada: as "quedas pro centro que
  voltaram" devem ficar em zero.

## Testando o filtro no PC

`tests/replay.c` roda o mesmo filtro sobre os CSVs gravados pelo stickdiag e
pode injetar quedas simuladas para comparar o resultado:

```sh
cd tests
gcc -O2 -I../sysmodule/source replay.c ../sysmodule/source/stick_filter.c -lm -o replay
./replay ../logs/log_00.csv        # gravação real
./replay ../logs/log_00.csv 40     # com 40 quedas de 10-60 ms simuladas
```

## Build

Precisa do devkitA64 com o libnx do master (o 4.12.0 não serve para o
Atmosphère 1.12.x) e de um clone do Atmosphère, porque o sysmodule usa a
libstratosphere. Testado com Atmosphère 1.12.3.

```sh
git clone --depth 1 --branch 1.12.3 https://github.com/Atmosphere-NX/Atmosphere.git ../Atmosphere
docker build -t stickfix-build docker
docker run --rm -v "$PWD/..:/src" -w /src/stick-fix/sysmodule stickfix-build \
    make -j$(nproc) ATMOSPHERE_DIR=/src/Atmosphere
sh package.sh    # monta dist/ e stick-fix.zip
```

O primeiro build compila a libstratosphere inteira e demora alguns minutos.

Se o Atmosphère do Switch for mais antigo do que o usado no build, o
sysmodule não intercepta nada e só encerra (em vez de travar o boot com erro
fatal).

## Limitações

- Uma soltura de verdade **muito** rápida (de quase 20000 direto para 0 em 5 ms)
  demora até `bridge_ms` para chegar ao jogo. Nos logs gravados isso aconteceu
  uma vez em 33 s. Se incomodar, diminua `bridge_ms`.
- Só o analógico esquerdo do modo portátil (o do próprio Switch Lite) é filtrado.
- Feito para a libstratosphere do Atmosphère 1.12.x. Em outras versões pode
  ser preciso recompilar.

## Estrutura

```
sysmodule/   o sysmodule (C++ com libstratosphere; o filtro é C puro)
docker/      imagem de build (devkitA64 + libnx do master)
stickdiag/   app de diagnóstico do analógico (grava CSV no SD)
tests/       replay do filtro sobre os CSVs, no PC
logs/        gravações do stickdiag
```

## Licença

GPL-2.0, por usar a libstratosphere do Atmosphère.
