<p align="center"><img src="FISTStutterFix_capa_github.jpg" alt="FISTStutterFix" width="100%"></p>

# FISTStutterFix

**F.I.S.T.: Forged In Shadow Torch (Steam, Unreal Engine 4.26) · Windows + Linux / Steam Deck**

## ⬇️ Download

- **[Download: No Ray Tracing (1.19.0)](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.19.0-DX12-SemRT.zip)** · up to 200 fps, the smoothest · *Sem Ray Tracing, até 200 fps, a mais lisa*
- **[Download: Full Ray Tracing (1.25.0)](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.25.0-DX12-FullRT.zip)** · up to 165 fps, the game's complete ray tracing · *Ray Tracing completo, até 165 fps*

Click to download the zip, then follow the installation steps: [Windows](#installation-windows) · [Linux / Steam Deck](#installation-linux--steam-deck)
<br>*Clique para baixar o zip e siga a instalação: [Windows](#instalação-windows) · [Linux / Steam Deck](#instalação-linux--steam-deck)*

[English](#english) · [Português](#português)

---

## English

### What it is

FISTStutterFix is a mod (`.asi` file) that reduces and hides stutter in F.I.S.T.: the *traversal stutters* when you enter a new area, loading hitches and frametime spikes. It changes how the game loads, cleans up memory and delivers frames, not the art or the graphics quality. The few visual choices are optional and listed below.

It comes in **two packages**, both DX12, for **Windows** and **Linux / Steam Deck** (Proton):

| Package | What it is | Pick it if |
|---|---|---|
| **`FISTStutterFix-1.19.0-DX12-SemRT.zip`** (No Ray Tracing) | Ray Tracing off. Up to 200 fps | You want the smoothest frametime and the most fps |
| **`FISTStutterFix-1.25.0-DX12-FullRT.zip`** (Full Ray Tracing) | The game's complete ray tracing (reflections, shadows, ambient occlusion and lighting, as set in the game menu). Up to 165 fps | You have a powerful RT card and want the full image. **Turn Ray Tracing on in the game's graphics menu** |

The two packages have different version numbers because each one ships the exact build that was tested in that mode.

Measured on an RTX 5090 at 4K, frame times on screen, without the first second after loading:

| | No Ray Tracing (1.19.0) | Full Ray Tracing (1.25.0) |
|---|---|---|
| Steady fps | 200 | 165 |
| Median | 5.0 ms | 6.05 ms |
| Frames above 10 ms | 13 in ~5 min | 4 in ~2 min |
| Worst frame | 25.4 ms | 13.9 ms |

The Full Ray Tracing numbers come from one short session (about 2 minutes); 1.25.0 has not had a long test yet. In an earlier build (1.21.2) the heaviest area of the game gave one 28.9 ms frame. Results on other cards will differ.

### Recommendations

| Setting | Recommended | Why |
|---|---|---|
| **API** | **DX12** (the fix forces it) | DX12 has the most stable frametime. See the table below |
| **Ray Tracing** | **Off** in the No Ray Tracing package (the fix turns it off). **On in the game menu** in the Full Ray Tracing package | Each package is tuned for its mode |
| **Frame Generation (DLSS-G)** | **Off** | The limiter counts game frames, and FG would double the number on screen, leaving the VRR range. All tests were done without FG |
| **VRR (G-Sync / FreeSync)** | **On** in your GPU control panel | The fix never goes above 95% of the monitor's refresh rate, so it always stays inside VRR |
| **Other limiters** | **Off** (RTSS, Special K, driver limit) | So they don't fight the fix's limiter |
| **In-game V-Sync** | Off | With VRR the fix's limiter already keeps the pace |
| **[SCSKiller](https://github.com/BlueHeisenberg/SCSKiller)** (separate, optional mod) | **Install it too** | Precompiles DX12 shaders and keeps them in a cache, removing shader compilation stutter. It works alongside this fix (it uses `d3d12.dll`, this fix uses `dsound.dll`). Get it from the author's page; it is not included in this package |

**Frame limit (`[Colchao] FpsMaximo` in the ini):** the default is `200` without ray tracing and `165` with full ray tracing. The fix uses that number or 95% of the monitor's refresh rate, whichever is lower:

| Monitor | No Ray Tracing | Full Ray Tracing |
|---|---|---|
| 240 Hz | 200 fps | 165 fps |
| 165 Hz | 156 fps | 156 fps |
| 144 Hz | 136 fps | 136 fps |

For a lower limit, change **both** `FpsMaximo` and `FpsTravessia` in the `[Colchao]` section to the same number. If your PC can't hold the limit in an area, the fps steps down gradually and climbs back when there is room.

**Why there is no DX11 version:** it got the same tweaks, but in testing it had about 50 spikes per minute (up to 129 ms). Most of them come from the graphics driver, out of the fix's reach.

### Installation (Windows)

1. Download **one** of the packages and extract the zip: [No Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.19.0-DX12-SemRT.zip) or [Full Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.25.0-DX12-FullRT.zip).
2. Open the game folder: in Steam, right-click F.I.S.T. > **Manage** > **Browse local files**.
3. Copy the `ZingangGame` folder of **one** of the packages into the game folder and accept replacing the files. To switch packages later, just copy the other one over it.
4. The files end up in `ZingangGame\Binaries\Win64\`:
   - `FISTStutterFix.asi`: the fix
   - `FISTStutterFix.ini`: the settings (comments in Portuguese)
   - `FISTStutterFix_warm.txt`: the pre-warm list
   - `dsound.dll`: Ultimate ASI Loader, which loads the `.asi`
5. Start the game. `FISTStutterFix.log` appears in the same folder and shows what the fix did.

**Uninstall:** delete those 4 files.

### Installation (Linux / Steam Deck)

1. Download **one** of the packages and extract the zip: [No Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.19.0-DX12-SemRT.zip) or [Full Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.25.0-DX12-FullRT.zip).
2. In Steam, right-click F.I.S.T. > **Manage** > **Browse local files** and copy the package's `ZingangGame` folder there, like on Windows. Usual path: `~/.steam/steam/steamapps/common/FISTGame/` (Flatpak Steam: `~/.var/app/com.valvesoftware.Steam/.steam/steam/steamapps/common/FISTGame/`).
3. In **Properties** > **General** > **Launch options**, add:
   `WINEDLLOVERRIDES="dsound=n,b" %command%`
   This makes Proton use the package's `dsound.dll`, which loads the fix.
4. Use regular Proton (Experimental or 9/10). The game runs in DX12 through VKD3D-Proton.
5. **Steam Deck:** in Game Mode the fix's limit follows the screen's refresh rate (90 Hz OLED → 85 fps, 60 Hz LCD → 57 fps). If you'd rather use the Deck's own limiter, set `FpsFixo=0` in `[Ritmo]` and `Ativar=0` in `[Colchao]`. Use the No Ray Tracing package.
6. **Lutris / Heroic:** add the environment variable `WINEDLLOVERRIDES` with the value `dsound=n,b` in the game's settings.

These two builds were tested on Windows only. If something goes wrong on Linux, set `Ativar=0` in `[Colchao]` first.

### What the fix does

**Hiding stutter (new)**
- **Frame reserve:** while a new area loads, the game works a little ahead and finished frames go to the screen at a fixed interval. When loading stalls the game for a few ms, the screen uses the frames already finished, so the stall is smaller or not visible at all. The reserve exists only while an area loads, so there is no extra control delay the rest of the time.
- **Reflections of a new area arrive over several frames** (up to ~0.1 s), and the game's reflection list is created once instead of being rebuilt at every area.
- **Virtual textures the game has to wait for** are read from disk ahead of the rest (both packages).

**Full Ray Tracing package only**
- **Faster controls (new in 1.25.0):** outside of area loads, the game reads the controls as late as possible in each frame. Measured control delay went from 10.8 to 9.5 ms at 165 fps. The image and the fps don't change. The cost: a stall that nothing announced can show up to ~2.7 ms larger.
- **Ray tracing pieces of a new area are spread over frames.** The game used to finish ~200 of them in a single frame, keeping the GPU busy for ~30 ms.
- **New materials no longer stop the game:** the ray tracing keeps using the previous set until the new one is ready, then switches behind the frame reserve. A new material can show up in ray tracing up to 0.25 s later.
- **The enemies' path map** was built twice in the same frame on each new area. Now it is built once.

**Loading**
- **Async loading thread** (`-AsyncLoadingThread`): packages are read and built off the game thread. This removed the 100-500 ms hitches when loading areas.
- **Pre-warm:** loads the game's ~12k textures, materials, static meshes and lighting data once and keeps them in memory, so a new area doesn't have to create hundreds of resources in the same frame. Part of it loads up to 2 s before the menu and the rest finishes behind the first loading screen (~10 s in total).
- **Automatic levels** for weaker PCs: full with 30 GB RAM and 15 GB VRAM or more, basic with 15 GB and 10 GB, off below that. It also stops by itself if RAM or VRAM get tight.
- **Enemies, NPCs and music** (238 classes) loaded behind the first loading screen. Before, they froze the game for 17-45 ms when they showed up.
- **Adaptive streaming budget:** the time spent loading each frame follows the real frame time (45% of it, 1-8 ms) and drops to the minimum for 1 s right after a spike, so a slow frame isn't followed by more loading.

**Memory cleanup (Garbage Collection)**
- The cleanup the game did on the first frame after each load (40-52 ms) now happens behind the loading screen.
- No more cleanup every time an area unloads (~20 ms spikes every 5 s).
- Cleanup every 15 min instead of 2. For safety it becomes frequent again if free RAM drops below 8 GB.

**Frame pacing**
- **Precise pacing:** each frame goes to the screen at a fixed interval. A late frame doesn't cause a "rush" in the following ones.
- **Automatic limit** at 95% of the monitor's refresh rate, with a ceiling of 200 fps (165 with full ray tracing).
- **Adaptive fps** that steps down when an area is too heavy and climbs back later.
- Windows timer at 0.5 ms and precise `Sleep` for the game's waits.

**Other**
- **Monitor info cache:** the game re-read the monitor's EDID and mode list several times during play (up to 150 ms each time).
- Process and thread priority, no CPU power throttling (EcoQoS).
- **Reflection captures without repeated waits:** when a new area loads, the game uploaded each reflection capture face by face and waited for the RHI thread 96 times per capture (20-35 ms spikes). Now it waits once (the upload takes ~7 ms).
- **Grouped barriers:** during bursts of texture copies, the barriers recorded right after each copy are sent to the driver together in one call.
- **AI navigation off the game thread:** the engine gathers the geometry for the enemies' navigation mesh asynchronously (`bDoFullyAsyncNavDataGathering`, written to the game's user Engine.ini). The navigation spike on area transitions dropped from ~33 ms to ~18 ms.
- Animations updated in parallel, memory cleanup split into smaller tasks across the cores, a larger .pak read cache, and the game doesn't idle when it loses focus.
- D3D12 and streaming tweaks that don't change the image, like larger memory pools, async release and occlusion without HZB.
- No Ray Tracing package: Ray Tracing off, and the RT water caustics off (without RT it isn't visible and only cost time).
- Forces DX12, even with `-dx11` in the launch options.

**Visual choices (optional, in the ini):** `r.MotionBlur.Max=0` (no motion blur), `r.SceneColorFringeQuality=0` (no chromatic aberration) `r.MaxAnisotropy=16` (16x anisotropic filtering) and `[Visual] ReflexoMelhor=1` (sharper screen-space reflections). Set `ReflexoMelhor=0` or delete the other lines in the ini if you prefer the game's defaults.

### Main ini options

| Section / key | Default | What it does |
|---|---|---|
| `[Colchao] Ativar` | `1` | Frame reserve on or off (`0` = off; then the `[Ritmo]` limiter is used) |
| `[Colchao] FpsMaximo` / `FpsTravessia` | `200` (No RT) / `165` (Full RT) | Fps ceiling, normal and while an area loads. Keep both equal |
| `[Colchao] FpsMinimo` | `60` | The adaptive fps never goes below this |
| `[Colchao] ReservaSoNaTravessia` | `1` | Reserve only while an area loads (`0` = always: hides more, with more control delay) |
| `[Colchao] AtrasoMenor` | `1` (Full RT) | Faster controls outside of area loads (`0` = like 1.21.3) |
| `[Render] PecasPorQuadro` | `6` (Full RT) | Ray tracing pieces finished per frame (`0` = like the game) |
| `[Render] TrocaRtNaReserva` | `250` (Full RT) | Longest wait, in ms, before new materials enter the ray tracing (`0` = like the game) |
| `[Carregamento] PreAquecer` | `1` | Turns the pre-warm on or off |
| `[Carregamento] PreAquecerMaxAntesDoMenuMs` | `2000` | Pre-warm time before the menu |
| `[Carregamento] ColetaDeLixoNoLoading` | `1` | Runs the memory cleanup behind the loading screen |
| `[Carregamento] PreAquecerSoDados` | `1` | Pre-warm only textures, materials, static meshes and lighting data (`0` = whole list, not recommended: it caused crashes) |
| `[Visual] ReflexoMelhor` | `1` | Sharper screen-space reflections (SSR quality 4, full resolution). Costs ~0.3-0.8 ms |
| `[Carregamento] StreamingAdaptativo` | `1` | Loading time per frame follows the frame time (`0` = fixed) |
| `[Motor] NavegacaoAssincrona` | `1` | AI navigation data gathered off the game thread (`0` = like the game, removes the Engine.ini line) |
| `[Render] CubemapSemEspera` | `1` | Reflection captures uploaded with a single wait (`0` = like the game) |
| `[Render] AgruparBarreiras` | `1` | Groups the barriers of texture copy bursts (`0` = like the game) |

### What can still stutter

A few short spikes can still show up, mostly when entering a very heavy area for the first time, when a scripted scene starts, or in the first second after a loading screen. They come from the game itself. If the game closes or freezes with this version, set `Ativar=0` in `[Colchao]` and open an issue with `FISTStutterFix.log`.

### Credits and licenses

- [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause license)
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (MIT license, included)
- Recommended alongside: [SCSKiller](https://github.com/BlueHeisenberg/SCSKiller) by BlueHeisenberg (not included)

---

## Português

### O que é

O FISTStutterFix é um mod (arquivo `.asi`) que reduz e esconde os engasgos do F.I.S.T.: os *traversal stutters* ao entrar numa área nova, os travamentos de carregamento e os picos de frametime. Ele mexe em como o jogo carrega, limpa a memória e entrega os quadros, não na arte nem na qualidade gráfica. As poucas escolhas visuais são opcionais e estão listadas abaixo.

Ele vem em **dois pacotes**, os dois em DX12, para **Windows** e **Linux / Steam Deck** (Proton):

| Pacote | O que é | Escolha se |
|---|---|---|
| **`FISTStutterFix-1.19.0-DX12-SemRT.zip`** (Sem Ray Tracing) | Ray Tracing desligado. Até 200 fps | Você quer o frametime mais liso e o máximo de fps |
| **`FISTStutterFix-1.25.0-DX12-FullRT.zip`** (Full Ray Tracing) | O ray tracing completo do jogo (reflexos, sombras, oclusão e iluminação, como estiver no menu). Até 165 fps | Você tem uma placa forte em RT e quer a imagem completa. **Ligue o Ray Tracing no menu de gráficos do jogo** |

Os dois pacotes têm números de versão diferentes porque cada um leva exatamente a versão que foi testada naquele modo.

Medido numa RTX 5090 em 4K, tempo dos quadros na tela, sem contar o primeiro segundo depois do loading:

| | Sem Ray Tracing (1.19.0) | Full Ray Tracing (1.25.0) |
|---|---|---|
| Fps estável | 200 | 165 |
| Mediana | 5,0 ms | 6,05 ms |
| Quadros acima de 10 ms | 13 em ~5 min | 4 em ~2 min |
| Pior quadro | 25,4 ms | 13,9 ms |

Os números do Full Ray Tracing vêm de uma sessão curta (uns 2 minutos); a 1.25.0 ainda não passou por um teste longo. Numa versão anterior (1.21.2), a área mais pesada do jogo deu um quadro de 28,9 ms. Em outras placas o resultado vai ser diferente.

### Recomendações

| Ajuste | Recomendado | Por quê |
|---|---|---|
| **API** | **DX12** (o fix já força) | O DX12 tem o frametime mais estável. Veja a tabela abaixo |
| **Ray Tracing** | **Desligado** no pacote Sem Ray Tracing (o fix já desliga). **Ligado no menu do jogo** no pacote Full Ray Tracing | Cada pacote é ajustado para o seu modo |
| **Frame Generation (DLSS-G)** | **Desligado** | O limitador conta os quadros do jogo, e o FG dobraria o número na tela, saindo da faixa do VRR. Todos os testes foram feitos sem FG |
| **VRR (G-Sync / FreeSync)** | **Ligado** no painel da placa de vídeo | O fix nunca passa de 95% da taxa do monitor, então fica sempre dentro do VRR |
| **Outros limitadores** | **Desligados** (RTSS, Special K, limite do driver) | Para não brigarem com o limitador do fix |
| **V-Sync do jogo** | Desligado | Com VRR o limitador do fix já segura o ritmo |
| **[SCSKiller](https://github.com/BlueHeisenberg/SCSKiller)** (mod separado, opcional) | **Instalar junto** | Pré-compila os shaders do DX12 e guarda num cache, tirando os engasgos de compilação de shader. Funciona junto com este fix (ele usa `d3d12.dll`, e este fix usa `dsound.dll`). Baixe na página do autor; ele não vem neste pacote |

**Limite de fps (`[Colchao] FpsMaximo` no ini):** o padrão é `200` sem ray tracing e `165` com ray tracing completo. O fix usa esse número ou 95% da taxa do monitor, o que for menor:

| Monitor | Sem Ray Tracing | Full Ray Tracing |
|---|---|---|
| 240 Hz | 200 fps | 165 fps |
| 165 Hz | 156 fps | 156 fps |
| 144 Hz | 136 fps | 136 fps |

Para um limite menor, troque **os dois**, `FpsMaximo` e `FpsTravessia`, na seção `[Colchao]`, pelo mesmo número. Se o PC não segura o limite numa área, o fps desce aos poucos e volta a subir quando sobra folga.

**Por que não tem versão DX11:** ela recebeu os mesmos ajustes, mas no teste deu cerca de 50 picos por minuto (até 129 ms). A maior parte vem do driver de vídeo, fora do alcance do fix.

### Instalação (Windows)

1. Baixe **um** dos pacotes e extraia o zip: [Sem Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.19.0-DX12-SemRT.zip) ou [Full Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.25.0-DX12-FullRT.zip).
2. Abra a pasta do jogo: na Steam, clique com o botão direito em F.I.S.T. > **Gerenciar** > **Procurar arquivos locais**.
3. Copie a pasta `ZingangGame` de **um** dos pacotes para dentro da pasta do jogo e aceite substituir os arquivos. Para trocar de pacote depois, é só copiar o outro por cima.
4. Os arquivos vão parar em `ZingangGame\Binaries\Win64\`:
   - `FISTStutterFix.asi`: o fix
   - `FISTStutterFix.ini`: as configurações (em português, com comentários)
   - `FISTStutterFix_warm.txt`: a lista do pré-aquecimento
   - `dsound.dll`: o Ultimate ASI Loader, que carrega o `.asi`
5. Abra o jogo. O arquivo `FISTStutterFix.log` aparece na mesma pasta e mostra o que o fix fez.

**Desinstalar:** apague esses 4 arquivos.

### Instalação (Linux / Steam Deck)

1. Baixe **um** dos pacotes e extraia o zip: [Sem Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.19.0-DX12-SemRT.zip) ou [Full Ray Tracing](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.25.0-DX12-FullRT.zip).
2. Na Steam, clique com o botão direito em F.I.S.T. > **Gerenciar** > **Procurar arquivos locais** e copie a pasta `ZingangGame` do pacote para lá, como no Windows. Caminho comum: `~/.steam/steam/steamapps/common/FISTGame/` (Steam em Flatpak: `~/.var/app/com.valvesoftware.Steam/.steam/steam/steamapps/common/FISTGame/`).
3. Em **Propriedades** > **Geral** > **Opções de inicialização**, coloque:
   `WINEDLLOVERRIDES="dsound=n,b" %command%`
   Isso faz o Proton usar o `dsound.dll` do pacote, que carrega o fix.
4. Use o Proton normal (Experimental ou 9/10). O jogo roda em DX12 pelo VKD3D-Proton.
5. **Steam Deck:** no Modo Jogo, o limite do fix segue a taxa da tela (90 Hz no OLED → 85 fps, 60 Hz no LCD → 57 fps). Se preferir usar o limitador do próprio Deck, coloque `FpsFixo=0` em `[Ritmo]` e `Ativar=0` em `[Colchao]`. Use o pacote Sem Ray Tracing.
6. **Lutris / Heroic:** crie a variável de ambiente `WINEDLLOVERRIDES` com o valor `dsound=n,b` nas configurações do jogo.

Estas duas versões só foram testadas no Windows. Se algo der errado no Linux, comece colocando `Ativar=0` em `[Colchao]`.

### O que o fix faz

**Esconder os engasgos (novo)**
- **Reserva de quadros:** enquanto uma área nova carrega, o jogo trabalha um pouco adiantado e os quadros prontos vão para a tela num intervalo fixo. Quando o carregamento trava o jogo por alguns ms, a tela usa os quadros que já estavam prontos, e o engasgo fica menor ou nem aparece. A reserva só existe enquanto uma área carrega, então no resto do tempo não há atraso extra no controle.
- **Os reflexos de uma área nova chegam em vários quadros** (até ~0,1 s), e a lista de reflexos do jogo é criada uma vez só, em vez de ser refeita a cada área.
- **As texturas virtuais que o jogo é obrigado a esperar** são lidas do disco na frente do resto (nos dois pacotes).

**Só no pacote Full Ray Tracing**
- **Controles mais rápidos (novo na 1.25.0):** fora do carregamento de áreas, o jogo lê o controle o mais tarde possível em cada quadro. O atraso medido caiu de 10,8 para 9,5 ms a 165 fps. A imagem e o fps não mudam. O custo: uma travada sem aviso pode aparecer até ~2,7 ms maior.
- **As peças de ray tracing de uma área nova são divididas entre vários quadros.** O jogo terminava ~200 delas num quadro só, ocupando a placa de vídeo por ~30 ms.
- **Materiais novos não param mais o jogo:** o ray tracing continua com o conjunto anterior até o novo ficar pronto e troca escondido atrás da reserva de quadros. Um material novo pode aparecer no ray tracing até 0,25 s depois.
- **O mapa por onde os inimigos andam** era montado duas vezes no mesmo quadro em cada área nova. Agora é montado uma vez só.

**Carregamento**
- **Thread de carregamento assíncrona** (`-AsyncLoadingThread`): os pacotes são lidos e montados fora da thread do jogo. Isso tirou os travamentos de 100 a 500 ms ao carregar áreas.
- **Pré-aquecimento:** carrega uma vez as cerca de 12 mil texturas, materiais, malhas estáticas e dados de iluminação do jogo e os mantém na memória. Assim, numa área nova o jogo não precisa criar centenas de recursos no mesmo quadro. Uma parte é carregada até 2 s antes do menu e o resto termina atrás da primeira tela de carregamento (~10 s no total).
- **Níveis automáticos** para PCs mais fracos: completo com 30 GB de RAM e 15 GB de VRAM ou mais, básico com 15 GB e 10 GB, e desligado abaixo disso. Ele também para sozinho se a RAM ou a VRAM ficarem apertadas.
- **Inimigos, NPCs e músicas** (238 classes) carregados atrás da primeira tela de carregamento. Antes, eles travavam o jogo de 17 a 45 ms quando apareciam.
- **Streaming adaptativo:** o tempo de carregamento em cada quadro segue o tempo real do quadro (45% dele, de 1 a 8 ms) e cai para o mínimo por 1 s logo depois de um pico, para um quadro lento não ser seguido de mais carga.

**Limpeza de memória (Garbage Collection)**
- A limpeza que o jogo fazia no primeiro quadro depois de cada loading (40 a 52 ms) agora acontece ainda atrás da tela de carregamento.
- Fim da limpeza a cada área que sai (picos de ~20 ms a cada 5 s).
- Limpeza a cada 15 min em vez de 2. Por segurança, ela volta a ser frequente se a RAM livre cair abaixo de 8 GB.

**Ritmo dos quadros (frame pacing)**
- **Ritmo preciso:** cada quadro vai para a tela num intervalo fixo. Um quadro atrasado não gera "correria" nos seguintes.
- **Limite automático** de 95% da taxa do monitor, com teto de 200 fps (165 com ray tracing completo).
- **Fps adaptativo** que desce quando a área é pesada demais e volta a subir depois.
- Timer do Windows em 0,5 ms e `Sleep` preciso para as esperas do jogo.

**Outros**
- **Cache das informações do monitor:** o jogo relia o EDID e a lista de resoluções do monitor várias vezes durante o jogo (até 150 ms por vez).
- Prioridade de processo e de threads, sem limitação de energia (EcoQoS) na CPU.
- **Capturas de reflexo sem esperas repetidas:** ao carregar uma área nova, o jogo enviava cada captura de reflexo face por face e esperava a thread RHI 96 vezes por captura (picos de 20 a 35 ms). Agora espera uma vez só (o envio leva ~7 ms).
- **Barreiras agrupadas:** nas rajadas de cópias de textura, as barreiras logo depois de cada cópia vão juntas numa chamada só ao driver.
- **Navegação da IA fora da thread do jogo:** o motor junta a geometria da malha de navegação dos inimigos de forma assíncrona (`bDoFullyAsyncNavDataGathering`, gravado no Engine.ini do usuário). O pico da navegação nas travessias caiu de ~33 ms para ~18 ms.
- Animações atualizadas em paralelo, limpeza de memória dividida em tarefas menores entre os núcleos, cache de leitura do .pak maior, e o jogo não fica ocioso quando perde o foco.
- Ajustes do D3D12 e do streaming que não mudam a imagem, como pools de memória maiores, liberação assíncrona e oclusão sem HZB.
- Pacote Sem Ray Tracing: Ray Tracing desligado e a cáustica da água feita com RT desligada (sem RT ela não aparece e só gastava tempo).
- Força o DX12, mesmo com `-dx11` nas opções de inicialização.

**Escolhas visuais (opcionais, no ini):** `r.MotionBlur.Max=0` (sem motion blur), `r.SceneColorFringeQuality=0` (sem aberração cromática) `r.MaxAnisotropy=16` (filtro anisotrópico 16x) e `[Visual] ReflexoMelhor=1` (reflexos de tela mais nítidos). Coloque `ReflexoMelhor=0` ou apague as outras linhas no ini se preferir como o jogo vem.

### Opções principais do ini

| Seção / chave | Padrão | O que faz |
|---|---|---|
| `[Colchao] Ativar` | `1` | Liga ou desliga a reserva de quadros (`0` = desligada; aí vale o limitador do `[Ritmo]`) |
| `[Colchao] FpsMaximo` / `FpsTravessia` | `200` (Sem RT) / `165` (Full RT) | Teto de fps, normal e enquanto uma área carrega. Deixe os dois iguais |
| `[Colchao] FpsMinimo` | `60` | O fps adaptativo nunca desce abaixo disso |
| `[Colchao] ReservaSoNaTravessia` | `1` | Reserva só enquanto uma área carrega (`0` = sempre: esconde mais, com mais atraso no controle) |
| `[Colchao] AtrasoMenor` | `1` (Full RT) | Controles mais rápidos fora do carregamento de áreas (`0` = como na 1.21.3) |
| `[Render] PecasPorQuadro` | `6` (Full RT) | Peças de ray tracing terminadas por quadro (`0` = como o jogo) |
| `[Render] TrocaRtNaReserva` | `250` (Full RT) | Espera máxima, em ms, até os materiais novos entrarem no ray tracing (`0` = como o jogo) |
| `[Carregamento] PreAquecer` | `1` | Liga ou desliga o pré-aquecimento |
| `[Carregamento] PreAquecerMaxAntesDoMenuMs` | `2000` | Tempo de pré-aquecimento antes do menu |
| `[Carregamento] ColetaDeLixoNoLoading` | `1` | Faz a limpeza de memória atrás da tela de carregamento |
| `[Carregamento] PreAquecerSoDados` | `1` | Pré-aquece só texturas, materiais, malhas estáticas e dados de iluminação (`0` = lista inteira, não recomendado: causava crashes) |
| `[Visual] ReflexoMelhor` | `1` | Reflexos de tela mais nítidos (SSR qualidade 4, resolução cheia). Custa ~0,3 a 0,8 ms |
| `[Carregamento] StreamingAdaptativo` | `1` | Tempo de carregamento por quadro segue o tempo do quadro (`0` = fixo) |
| `[Motor] NavegacaoAssincrona` | `1` | Dados da navegação da IA juntados fora da thread do jogo (`0` = como o jogo, tira a linha do Engine.ini) |
| `[Render] CubemapSemEspera` | `1` | Capturas de reflexo enviadas com uma espera só (`0` = como o jogo) |
| `[Render] AgruparBarreiras` | `1` | Agrupa as barreiras das rajadas de cópias de textura (`0` = como o jogo) |

### O que ainda pode engasgar

Alguns picos curtos ainda podem aparecer, principalmente ao entrar pela primeira vez numa área muito pesada, quando começa uma cena do jogo ou no primeiro segundo depois de uma tela de carregamento. Eles vêm do próprio jogo. Se o jogo fechar ou travar com esta versão, coloque `Ativar=0` em `[Colchao]` e abra uma issue com o `FISTStutterFix.log`.

### Créditos e licenças

- [MinHook](https://github.com/TsudaKageyu/minhook) (licença BSD 2-Clause)
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (licença MIT, incluída)
- Recomendado junto: [SCSKiller](https://github.com/BlueHeisenberg/SCSKiller), de BlueHeisenberg (não incluído)
