<p align="center"><img src="FISTStutterFix_capa_github.png" alt="FISTStutterFix" width="100%"></p>

# FISTStutterFix 1.15.28

**F.I.S.T.: Forged In Shadow Torch (Steam, Unreal Engine 4.26) · Windows + Linux / Steam Deck**

## ⬇️ Download

- **[Download FISTStutterFix 1.15.28: DX12 without RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-SemRT.zip)** (recommended) · *DX12 sem RT (recomendado)*
- **[Download FISTStutterFix 1.15.28: DX12 with optimized RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-RTLeve.zip)** · *DX12 com RT otimizado*

Click to download the zip, then follow the installation steps: [Windows](#installation-windows) · [Linux / Steam Deck](#installation-linux--steam-deck)
<br>*Clique para baixar o zip e siga a instalação: [Windows](#instalação-windows) · [Linux / Steam Deck](#instalação-linux--steam-deck)*

[English](#english) · [Português](#português)

---

## English

### What it is

FISTStutterFix is a mod (`.asi` file) that reduces stutter in F.I.S.T.: the *traversal stutters* when you enter a new area, loading hitches and frametime spikes. **The image does not change.** It only changes how the game loads, cleans up memory and delivers frames. The only exceptions are three optional visual choices, explained below.

It comes in **two packages**, both DX12, for **Windows** and **Linux / Steam Deck** (Proton):

| Package | What it is | Pick it if |
|---|---|---|
| **`FISTStutterFix-1.15.28-DX12-SemRT.zip`** (DX12 without RT) | Ray Tracing off. The image is the game's normal non-RT image | You want the smoothest frametime and the most fps. **Recommended** |
| **`FISTStutterFix-1.15.28-DX12-RTLeve.zip`** (DX12 with optimized RT) | Ray Tracing **only in reflections** (water, glass, polished metal), in a lighter mode: half resolution, 1 sample, no shadows inside reflections, hybrid with screen-space reflections. RT shadows, AO, GI, sky light and translucency stay off | You want better water reflections and accept fewer fps. **Turn Ray Tracing on in the game's graphics menu** or nothing changes |

Measured on an RTX 5090 at 4K (gameplay, frame times on screen):

| | DX12 without RT | DX12 with optimized RT |
|---|---|---|
| Steady fps | ~190 | ~110 |
| Median | 5.2 ms | 9.0 ms |
| 99.9% of frames under | 8.3 ms | 15.4 ms |
| Frames above 20 ms per minute | ~3 | ~4 |
| Frametime std. deviation | 0.49 ms | 0.74 ms |

Optimized RT costs about 4 ms per frame on that card. On weaker GPUs the difference is bigger.

### Recommendations

| Setting | Recommended | Why |
|---|---|---|
| **API** | **DX12** (the fix forces it) | DX12 has the most stable frametime. See the table below |
| **Ray Tracing** | **Off** in the SemRT package (the fix turns it off). In the RTLeve package: **on in the game menu**, the fix keeps only light RT reflections | Full RT had ~3x more spikes, 17-42 ms, when entering new areas. Optimized RT keeps only the reflections |
| **Frame Generation (DLSS-G)** | **Off** | The limiter counts game frames, and FG would double the number on screen, leaving the VRR range. All tests were done without FG |
| **VRR (G-Sync / FreeSync)** | **On** in your GPU control panel | The fix caps fps at 95% of the monitor's refresh rate to always stay inside VRR |
| **Other limiters** | **Off** (RTSS, Special K, driver limit) | So they don't fight the fix's limiter |
| **In-game V-Sync** | Off | With VRR the fix's limiter already keeps the pace |
| **[SCSKiller](https://github.com/BlueHeisenberg/SCSKiller)** (separate, optional mod) | **Install it too** | Precompiles DX12 shaders and keeps them in a cache, removing shader compilation stutter. It works alongside this fix (it uses `d3d12.dll`, this fix uses `dsound.dll`). Get it from the author's page; it is not included in this package |

**Frame limit (`[Ritmo] LimiteHz` in the ini):**

| Value | Result |
|---|---|
| `0` (default) | Free up to 95% of the monitor's refresh rate, at most 200 fps (the game's max). E.g. 240 Hz → 200 fps |
| `144` | 136 fps (5% under 144, inside VRR) |
| `165` | 156 fps |
| any other number | 95% of that value, never above 95% of the monitor's refresh rate |

If your PC can't hold the limit in an area, the **adaptive limit** steps down 5% and stays steady until the next map instead of bouncing.

**Why there is no full Ray Tracing or DX11 version:**
- **Full Ray Tracing:** it was tested extensively and had many stutter spikes, about 3 times more than DX12 without RT, almost all when entering new areas (17-42 ms). They come from the game's own ray tracing, which builds RT structures, copies thousands of textures and waits on the GPU. Those spikes can't be removed without changing the image.
- **DX11:** it got the same tweaks, but in testing it had about 50 spikes per minute (up to 129 ms). Most of them come from the graphics driver: on DX11 it compiles shaders the moment they show up and waits on the GPU every frame with DLSS. That is out of the fix's reach.

### Installation (Windows)

1. Download **one** of the packages and extract the zip: [DX12 without RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-SemRT.zip) (recommended) or [DX12 with optimized RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-RTLeve.zip).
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

1. Download **one** of the packages and extract the zip: [DX12 without RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-SemRT.zip) (recommended) or [DX12 with optimized RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-RTLeve.zip).
2. In Steam, right-click F.I.S.T. > **Manage** > **Browse local files** and copy the package's `ZingangGame` folder there, like on Windows. Usual path: `~/.steam/steam/steamapps/common/FISTGame/` (Flatpak Steam: `~/.var/app/com.valvesoftware.Steam/.steam/steam/steamapps/common/FISTGame/`).
3. In **Properties** > **General** > **Launch options**, add:
   `WINEDLLOVERRIDES="dsound=n,b" %command%`
   This makes Proton use the package's `dsound.dll`, which loads the fix.
4. Use regular Proton (Experimental or 9/10). The game runs in DX12 through VKD3D-Proton.
5. **Steam Deck:** in Game Mode the fix's limit follows the screen's refresh rate (90 Hz OLED → 85 fps, 60 Hz LCD → 57 fps). If you'd rather use the Deck's own limiter, set `FpsFixo=0` in the ini.
6. **Lutris / Heroic:** add the environment variable `WINEDLLOVERRIDES` with the value `dsound=n,b` in the game's settings.

### What the fix does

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
- **Precision limiter** on par with RTSS and Special K: high-resolution timer plus a short spin, 0.1 µs average error. A late frame doesn't cause a "rush" in the following ones.
- **Automatic limit** at 95% of the monitor's refresh rate, recalculated every map, at most 200 fps.
- **Adaptive limit** that only steps down, so the line stays steady.
- Windows timer at 0.5 ms and precise `Sleep` for the game's waits.

**Other**
- **Monitor info cache:** the game re-read the monitor's EDID and mode list several times during play (up to 150 ms each time).
- Process and thread priority, no CPU power throttling (EcoQoS).
- **Reflection captures without repeated waits:** when a new area loads, the game uploaded each reflection capture face by face and waited for the RHI thread 96 times per capture (20-35 ms spikes). Now it waits once (the upload takes ~7 ms).
- **Grouped barriers:** during bursts of texture copies, the barriers recorded right after each copy are sent to the driver together in one call.
- **AI navigation off the game thread:** the engine gathers the geometry for the enemies' navigation mesh asynchronously (`bDoFullyAsyncNavDataGathering`, written to the game's user Engine.ini). The navigation spike on area transitions dropped from ~33 ms to ~18 ms.
- Animations updated in parallel, memory cleanup split into smaller tasks across the cores, a larger .pak read cache, and the game doesn't idle when it loses focus.
- D3D12 and streaming tweaks that don't change the image, like larger memory pools, async release and occlusion without HZB.
- Ray Tracing off, and the RT water caustics off (without RT it isn't visible and only cost time).
- Forces DX12, even with `-dx11` in the launch options.

**Visual choices (optional, in the ini):** `r.MotionBlur.Max=0` (no motion blur), `r.SceneColorFringeQuality=0` (no chromatic aberration) and `r.MaxAnisotropy=16` (16x anisotropic filtering). Delete those lines in the ini if you prefer the game's defaults.

### Main ini options

| Section / key | Default | What it does |
|---|---|---|
| `[Ritmo] LimiteHz` | `0` | `144` / `165` / ... = limit 5% under that value (see Recommendations) |
| `[Ritmo] FpsFixo` | `auto` | `auto` = PorcentoHz% of the monitor's refresh rate. A number = fixed limit. `0` = no limit |
| `[Ritmo] PorcentoHz` | `95` | Percentage of the refresh rate used as the ceiling |
| `[Ritmo] FpsMaximo` | `200` | Ceiling of the free mode (the game doesn't go above 200) |
| `[Ritmo] Adaptativo` | `1` | Steady limit that only steps down when the PC can't keep up |
| `[Carregamento] PreAquecer` | `1` | Turns the pre-warm on or off |
| `[Carregamento] PreAquecerMaxAntesDoMenuMs` | `2000` | Pre-warm time before the menu |
| `[Carregamento] ColetaDeLixoNoLoading` | `1` | Runs the memory cleanup behind the loading screen |
| `[Carregamento] PreAquecerSoDados` | `1` | Pre-warm only textures, materials, static meshes and lighting data (`0` = whole list, not recommended: it caused crashes) |
| `[Visual] ReflexoMelhor` | `0` (SemRT) / `1` (RTLeve) | Sharper screen-space reflections (SSR quality 4, full resolution). Costs ~0.3-0.8 ms |
| `[Carregamento] StreamingAdaptativo` | `1` | Loading time per frame follows the frame time (`0` = fixed) |
| `[Motor] NavegacaoAssincrona` | `1` | AI navigation data gathered off the game thread (`0` = like the game, removes the Engine.ini line) |
| `[Render] CubemapSemEspera` | `1` | Reflection captures uploaded with a single wait (`0` = like the game) |
| `[Render] AgruparBarreiras` | `1` | Groups the barriers of texture copy bursts (`0` = like the game) |

### Frametime: DX12 without RT vs DX11 (ms)

| Measure | DX12 without RT (this version) | DX11 (dropped) |
|---|---|---|
| Median (free fps) | 5.05 ms | 5.0-6.4 ms (limiter dropped from 200 to 150 fps) |
| 99% of frames under | 5.85 ms | ~15 ms (estimated) |
| 99.9% of frames under | 6.0-8.5 ms | ~25-45 ms (estimated) |
| Spikes above 20 ms in game | ~1 per minute, only on area transitions | ~50 per minute at the start of a level (up to 129 ms) |

Measured on an RTX 5090 at 4K. DX11 was measured in a short session (25 s of gameplay).

### What can still stutter

A few short spikes (about 18-25 ms) can still show up on some area transitions. They come from the game itself, and removing them would change the image or how the game behaves:
1. The last remaining wait when a new area's reflection captures are uploaded.
2. The AI building navigation for the new area (now about 18 ms, was ~33 ms).
3. Some of the game's own gameplay code and the first frames after a loading screen.

### Credits and licenses

- [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause license)
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (MIT license, included)
- Recommended alongside: [SCSKiller](https://github.com/BlueHeisenberg/SCSKiller) by BlueHeisenberg (not included)

---

## Português

### O que é

O FISTStutterFix é um mod (arquivo `.asi`) que reduz os engasgos do F.I.S.T.: os *traversal stutters* ao entrar numa área nova, os travamentos de carregamento e os picos de frametime. **A imagem não muda.** Ele só mexe em como o jogo carrega, limpa a memória e entrega os quadros. As únicas exceções são três escolhas visuais opcionais, explicadas abaixo.

Ele vem em **dois pacotes**, os dois em DX12, para **Windows** e **Linux / Steam Deck** (Proton):

| Pacote | O que é | Escolha se |
|---|---|---|
| **`FISTStutterFix-1.15.28-DX12-SemRT.zip`** (DX12 sem RT) | Ray Tracing desligado. A imagem é a normal do jogo sem RT | Você quer o frametime mais liso e o máximo de fps. **Recomendado** |
| **`FISTStutterFix-1.15.28-DX12-RTLeve.zip`** (DX12 com RT otimizado) | Ray Tracing **só nos reflexos** (água, vidro, metal polido), num modo mais leve: meia resolução, 1 amostra, sem sombra dentro do reflexo, híbrido com os reflexos de tela. Sombras, oclusão, iluminação global, luz do céu e translucidez por RT ficam desligadas | Você quer reflexos melhores na água e aceita menos fps. **Ligue o Ray Tracing no menu de gráficos do jogo**, senão nada muda |

Medido numa RTX 5090 em 4K (gameplay, tempo dos quadros na tela):

| | DX12 sem RT | DX12 com RT otimizado |
|---|---|---|
| Fps estável | ~190 | ~110 |
| Mediana | 5,2 ms | 9,0 ms |
| 99,9% dos quadros abaixo de | 8,3 ms | 15,4 ms |
| Quadros acima de 20 ms por minuto | ~3 | ~4 |
| Desvio padrão do frametime | 0,49 ms | 0,74 ms |

O RT otimizado custa uns 4 ms por quadro nessa placa. Em placas mais fracas a diferença é maior.

### Recomendações

| Ajuste | Recomendado | Por quê |
|---|---|---|
| **API** | **DX12** (o fix já força) | O DX12 tem o frametime mais estável. Veja a tabela abaixo |
| **Ray Tracing** | **Desligado** no pacote SemRT (o fix já desliga). No pacote RTLeve: **ligado no menu do jogo**, o fix deixa só os reflexos leves com RT | O RT completo teve ~3x mais picos, de 17 a 42 ms, ao entrar em áreas novas. O RT otimizado fica só nos reflexos |
| **Frame Generation (DLSS-G)** | **Desligado** | O limitador conta os quadros do jogo, e o FG dobraria o número na tela, saindo da faixa do VRR. Todos os testes foram feitos sem FG |
| **VRR (G-Sync / FreeSync)** | **Ligado** no painel da placa de vídeo | O fix limita o fps a 95% da taxa do monitor para ficar sempre dentro do VRR |
| **Outros limitadores** | **Desligados** (RTSS, Special K, limite do driver) | Para não brigarem com o limitador do fix |
| **V-Sync do jogo** | Desligado | Com VRR o limitador do fix já segura o ritmo |
| **[SCSKiller](https://github.com/BlueHeisenberg/SCSKiller)** (mod separado, opcional) | **Instalar junto** | Pré-compila os shaders do DX12 e guarda num cache, tirando os engasgos de compilação de shader. Funciona junto com este fix (ele usa `d3d12.dll`, e este fix usa `dsound.dll`). Baixe na página do autor; ele não vem neste pacote |

**Limite de fps (`[Ritmo] LimiteHz` no ini):**

| Valor | Resultado |
|---|---|
| `0` (padrão) | Livre até 95% da taxa do monitor, no máximo 200 fps (o máximo do jogo). Ex.: 240 Hz → 200 fps |
| `144` | 136 fps (5% abaixo de 144, dentro do VRR) |
| `165` | 156 fps |
| outro número | 95% desse valor, sem passar de 95% da taxa do monitor |

Se o PC não segura o limite numa área, o **limite adaptativo** desce 5% e fica estável até o próximo mapa, em vez de oscilar.

**Por que não tem versão com Ray Tracing completo nem DX11:**
- **Ray Tracing completo:** foi testado a fundo e teve muitos picos de engasgo, cerca de 3 vezes mais que o DX12 sem RT, quase todos ao entrar em áreas novas (17 a 42 ms). Eles vêm do próprio ray tracing do jogo, que constrói as estruturas de RT, copia milhares de texturas e espera a placa de vídeo. Não dá para tirar esses picos sem mudar a imagem.
- **DX11:** recebeu os mesmos ajustes, mas no teste deu cerca de 50 picos por minuto (até 129 ms). A maior parte vem do driver de vídeo: no DX11 ele compila shaders na hora em que aparecem e espera a placa de vídeo a cada quadro com o DLSS. Isso fica fora do alcance do fix.

### Instalação (Windows)

1. Baixe **um** dos pacotes e extraia o zip: [DX12 sem RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-SemRT.zip) (recomendado) ou [DX12 com RT otimizado](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-RTLeve.zip).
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

1. Baixe **um** dos pacotes e extraia o zip: [DX12 sem RT](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-SemRT.zip) (recomendado) ou [DX12 com RT otimizado](https://github.com/Vevo999/F.I.S.T---Traversal-Stutter-Fix/raw/main/release/FISTStutterFix-1.15.28-DX12-RTLeve.zip).
2. Na Steam, clique com o botão direito em F.I.S.T. > **Gerenciar** > **Procurar arquivos locais** e copie a pasta `ZingangGame` do pacote para lá, como no Windows. Caminho comum: `~/.steam/steam/steamapps/common/FISTGame/` (Steam em Flatpak: `~/.var/app/com.valvesoftware.Steam/.steam/steam/steamapps/common/FISTGame/`).
3. Em **Propriedades** > **Geral** > **Opções de inicialização**, coloque:
   `WINEDLLOVERRIDES="dsound=n,b" %command%`
   Isso faz o Proton usar o `dsound.dll` do pacote, que carrega o fix.
4. Use o Proton normal (Experimental ou 9/10). O jogo roda em DX12 pelo VKD3D-Proton.
5. **Steam Deck:** no Modo Jogo, o limite do fix segue a taxa da tela (90 Hz no OLED → 85 fps, 60 Hz no LCD → 57 fps). Se preferir usar o limitador do próprio Deck, coloque `FpsFixo=0` no ini.
6. **Lutris / Heroic:** crie a variável de ambiente `WINEDLLOVERRIDES` com o valor `dsound=n,b` nas configurações do jogo.

### O que o fix faz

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
- **Limitador de precisão** no nível do RTSS e do Special K: timer de alta resolução mais espera ativa, com erro médio de 0,1 µs. Um quadro atrasado não gera "correria" nos seguintes.
- **Limite automático** de 95% da taxa do monitor, recalculado a cada mapa, no máximo 200 fps.
- **Limite adaptativo** que só desce, para a linha ficar estável.
- Timer do Windows em 0,5 ms e `Sleep` preciso para as esperas do jogo.

**Outros**
- **Cache das informações do monitor:** o jogo relia o EDID e a lista de resoluções do monitor várias vezes durante o jogo (até 150 ms por vez).
- Prioridade de processo e de threads, sem limitação de energia (EcoQoS) na CPU.
- **Capturas de reflexo sem esperas repetidas:** ao carregar uma área nova, o jogo enviava cada captura de reflexo face por face e esperava a thread RHI 96 vezes por captura (picos de 20 a 35 ms). Agora espera uma vez só (o envio leva ~7 ms).
- **Barreiras agrupadas:** nas rajadas de cópias de textura, as barreiras logo depois de cada cópia vão juntas numa chamada só ao driver.
- **Navegação da IA fora da thread do jogo:** o motor junta a geometria da malha de navegação dos inimigos de forma assíncrona (`bDoFullyAsyncNavDataGathering`, gravado no Engine.ini do usuário). O pico da navegação nas travessias caiu de ~33 ms para ~18 ms.
- Animações atualizadas em paralelo, limpeza de memória dividida em tarefas menores entre os núcleos, cache de leitura do .pak maior, e o jogo não fica ocioso quando perde o foco.
- Ajustes do D3D12 e do streaming que não mudam a imagem, como pools de memória maiores, liberação assíncrona e oclusão sem HZB.
- Ray Tracing desligado e a cáustica da água feita com RT desligada (sem RT ela não aparece e só gastava tempo).
- Força o DX12, mesmo com `-dx11` nas opções de inicialização.

**Escolhas visuais (opcionais, no ini):** `r.MotionBlur.Max=0` (sem motion blur), `r.SceneColorFringeQuality=0` (sem aberração cromática) e `r.MaxAnisotropy=16` (filtro anisotrópico 16x). Apague as linhas no ini se preferir como o jogo vem.

### Opções principais do ini

| Seção / chave | Padrão | O que faz |
|---|---|---|
| `[Ritmo] LimiteHz` | `0` | `144` / `165` / ... = limite 5% abaixo desse valor (ver Recomendações) |
| `[Ritmo] FpsFixo` | `auto` | `auto` = PorcentoHz% da taxa do monitor. Um número = limite fixo. `0` = sem limite |
| `[Ritmo] PorcentoHz` | `95` | Porcentagem da taxa do monitor usada como teto |
| `[Ritmo] FpsMaximo` | `200` | Teto do modo livre (o jogo não passa de 200) |
| `[Ritmo] Adaptativo` | `1` | Limite estável que só desce quando o PC não acompanha |
| `[Carregamento] PreAquecer` | `1` | Liga ou desliga o pré-aquecimento |
| `[Carregamento] PreAquecerMaxAntesDoMenuMs` | `2000` | Tempo de pré-aquecimento antes do menu |
| `[Carregamento] ColetaDeLixoNoLoading` | `1` | Faz a limpeza de memória atrás da tela de carregamento |
| `[Carregamento] PreAquecerSoDados` | `1` | Pré-aquece só texturas, materiais, malhas estáticas e dados de iluminação (`0` = lista inteira, não recomendado: causava crashes) |
| `[Visual] ReflexoMelhor` | `0` (SemRT) / `1` (RTLeve) | Reflexos de tela mais nítidos (SSR qualidade 4, resolução cheia). Custa ~0,3 a 0,8 ms |
| `[Carregamento] StreamingAdaptativo` | `1` | Tempo de carregamento por quadro segue o tempo do quadro (`0` = fixo) |
| `[Motor] NavegacaoAssincrona` | `1` | Dados da navegação da IA juntados fora da thread do jogo (`0` = como o jogo, tira a linha do Engine.ini) |
| `[Render] CubemapSemEspera` | `1` | Capturas de reflexo enviadas com uma espera só (`0` = como o jogo) |
| `[Render] AgruparBarreiras` | `1` | Agrupa as barreiras das rajadas de cópias de textura (`0` = como o jogo) |

### Frametime: DX12 sem RT x DX11 (ms)

| Medida | DX12 sem RT (esta versão) | DX11 (descartado) |
|---|---|---|
| Mediana (fps livre) | 5,05 ms | 5,0 a 6,4 ms (o limitador caiu de 200 para 150 fps) |
| 99% dos quadros abaixo de | 5,85 ms | ~15 ms (estimado) |
| 99,9% dos quadros abaixo de | 6,0 a 8,5 ms | ~25 a 45 ms (estimado) |
| Picos acima de 20 ms em jogo | ~1 por minuto, só em travessias | ~50 por minuto no começo da fase (até 129 ms) |

Medido numa RTX 5090 em 4K. O DX11 foi medido numa sessão curta (25 s de jogo).

### O que ainda pode engasgar

Alguns picos curtos (cerca de 18 a 25 ms) ainda podem aparecer em algumas travessias. Eles vêm do próprio jogo, e removê-los mudaria a imagem ou o comportamento do jogo:
1. A última espera que sobrou no envio das capturas de reflexo da área nova.
2. A IA montando a navegação da área nova (agora ~18 ms, antes ~33 ms).
3. Parte do código de gameplay do próprio jogo e os primeiros quadros depois de uma tela de carregamento.

### Créditos e licenças

- [MinHook](https://github.com/TsudaKageyu/minhook) (licença BSD 2-Clause)
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (licença MIT, incluída)
- Recomendado junto: [SCSKiller](https://github.com/BlueHeisenberg/SCSKiller), de BlueHeisenberg (não incluído)
