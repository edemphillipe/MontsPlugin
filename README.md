# Guitar Studio Pro

Estúdio de guitarra **standalone** (não precisa de DAW) para **macOS** e **Windows**, com uma única base de código em C++.
A pedaleira também vem como **plugin VST3** (Windows e Mac) e **AU** (Mac) para usar dentro da DAW.

## Status (Fase 1: núcleo tocável)

| Recurso | Status | Como foi verificado |
| --- | --- | --- |
| Áudio: Core Audio (Mac), WASAPI e ASIO (Windows), escolha de interface, entrada, sample rate e buffer | Pronto | Compila; precisa do seu teste com interface real |
| Leitura de capturas **NAM** (.nam): WaveNet, LSTM, A2/Slimmable | Pronto | Saída idêntica (diferença 0) à biblioteca oficial NeuralAmpModelerCore |
| Leitura de capturas **AIDA-X** (.json): LSTM/GRU, modelos com 1 ou 2 knobs | Pronto | Igual ao RTNeural (2.6e-7) e a uma reimplementação independente em numpy (`tools/verify_aidax.py`, 2.4e-7) |
| Conversão de taxa (ex.: interface em 44,1 kHz com captura de 48 kHz) | Pronto | Ida e volta com SNR de 92,7 dB, ganho 0,000 dB |
| Troca de captura sem parar o áudio (fade de 15 ms) | Pronto | Teste automático sem cliques nem NaN |
| Normalização de volume das capturas NAM (-18 dB, mesmo padrão do plugin NAM) | Pronto | |
| IR de gabinete (WAV/AIFF) | Pronto | Usa a convolução do JUCE; precisa do seu teste de ouvido |
| Noise gate no estilo redutor de ruído (expansor suave): enquanto você toca nada é cortado; abaixo do LIMIAR o volume desce aos poucos (cada dB abaixo tira 4 dB), com detector RMS, hold de 150 ms e abertura em 0,5 ms. Sem liga-desliga seco, sem picotar o fim das notas | Pronto | Testes: chiado reduzido mais de 40 dB, nota e ataque passam inteiros, nota grave morrendo sem o gate tremular, chiado com o limiar logo acima dele sem estourar; EQ precisa de teste de ouvido |
| Biblioteca: pasta, organização por fabricante/modelo (subpastas), busca, favoritos, anterior/próxima | Pronto | |
| Lembrar configurações (interface, captura, IR, knobs, favoritos) | Pronto | |
| Pedaleira com 11 pedais (o distortion CRUNCH tem GAIN, BASS, MIDDLE, TREBLE e LEVEL, no estilo amp britânico): compressor, boost, overdrive, distortion, fuzz, chorus, flanger, phaser, tremolo, delay (com modo Dual), reverb | Pronto | 15 testes automáticos (knob de ganho aumenta a distorção, aliasing abaixo de -30 dB, bypass transparente, troca liga/desliga sem clique, sem NaN); precisa do seu teste de ouvido |
| Delay estéreo (ECHOES), um pedal com todos os modos: Digital, Analógico, Fita, Reverso, Ping-pong, Modulado e **Dual**. WIDTH abre o estéreo nos modos comuns (o lado direito repete um pouco depois e oscila fora de fase) | Pronto | Posição do eco medida em teste, livre e sincronizado ao TAP (erro até 3 amostras); com guitarra mono na entrada, as repetições de L e R saem diferentes (correlação perto de 0) |
| Modo **Dual** do delay: dois delays, cada um com seu tempo (TIME / DIVISAO e TIME 2 / DIVISAO 2, em ms ou no TAP), com REPEATS, TONE, MOD e MIX em comum. LIGAÇÃO: Paralelo ou Série. ESTÉREO: Ping-pong (cada repetição troca de lado no tempo da sua figura: o delay 1 começa na esquerda, o delay 2 na direita) ou L / R (delay 1 só na esquerda, delay 2 só na direita). Pedaleiras salvas com o antigo pedal GEMINI viram o delay em modo Dual | Pronto | Testes: posição de cada eco, livre e no TAP; no ping-pong cada repetição só aparece no lado certo; série encadeia os dois tempos; estável no máximo em todas as ligações; conversão das pedaleiras antigas |
| Reverb estéreo de verdade (entrada e saída L/R): Hall, Plate, Room, Spring, Ambient, Cloud, Shimmer, com HI DAMP, LOW DAMP, TONE e TEXTURA. Cada linha do tanque tem um difusor interno; Cloud, Ambient e Shimmer passam antes por difusores longos e modulados, que transformam o ataque numa onda que cresce devagar e deixam a cauda densa e larga. TEXTURA: densidade no Cloud/Ambient, quantidade no Shimmer, gotejar no Spring | Pronto | T60 medido acompanha o knob Decay; cauda L/R sem correlação (larga e firme em mono). Cloud: cresce até o pico em ~300 ms, cauda densa como ruído (curtose ~3), 4 dB mais cheia que o Hall; HI DAMP, LOW DAMP e TONE com efeito forte (testes) |
| Tap tempo (botão TAP ou tecla T) e subdivisões (1/4, 1/8, pontuadas, tercinas) | Pronto | Teste do cálculo de BPM e do reset após pausa |
| Pedaleira inteira na tela (uma fileira, ou duas se não couber) e "Escolher pedais..." para tirar da tela os pedais que você não usa (saem desligados; fica salvo nos presets) | Pronto | Teste de salvar/restaurar; conferido em capturas de tela |
| Janela redimensionável: abre do tamanho da tela (com a barra de título e os botões de fechar/minimizar visíveis), lembra o tamanho e a posição, e em telas pequenas tudo é reduzido proporcionalmente para caber | Pronto | Conferido em captura de tela numa tela de 1366x768; precisa do seu teste no Windows |
| Arrastar pedais para mudar a ordem, inclusive antes/depois do amp | Pronto | Mudar, salvar e restaurar a ordem: teste automático. A pedaleira foi conferida em captura de tela; o arrastar com o mouse precisa do seu teste |
| Uso de CPU com todos os pedais ligados | Medido | 4,9% de um núcleo nesta máquina de testes (48 kHz, buffer 64) |
| Uso de CPU do amp mais pesado + gabinete | Medido | 5,5% de um núcleo nesta máquina de testes (48 kHz, buffer 64) |
| 6 amplificadores próprios (Americano Limpo, Brit Crunch, Chime Classe A, Brit Espesso, Lead Hot-Rod, Moderno Alto Ganho) com GAIN, VOLUME, BASS, MIDDLE, TREBLE, PRESENCE, MASTER | Pronto | Tone stack: equações do circuito conferidas com uma solução numérica independente (diferença 0,0001 dB) e o filtro digital com as equações (0,05 dB). GAIN aumenta a distorção em todos; volumes calibrados para -18 dBFS RMS com knobs em 5. Precisa do seu teste de ouvido |
| Simulação de gabinete (5 caixas) e microfone (dinâmico, fita, condensador) com posição e distância | Pronto | Modelo por filtros (não é IR medido). Testes: corte de agudos do alto-falante, posição escurece o som na borda, distância reduz o grave de proximidade. Para um gabinete real específico, use um IR |
| Troca de amp/gabinete sem estalo | Pronto | Teste automático trocando o amp com o som tocando |
| Visual realista: pedais com carcaça, knobs, footswitch, LED e cabos; amp como cabeçote; gabinete com tela | Pronto | Conferido em capturas de tela |
| Clicar no pedal abre um editor com todos os controles (tipo, subdivisão, knobs) | Pronto | Conferido no app; precisa do seu teste com o mouse |
| Presets de pedaleira: salvar, carregar e excluir a pedaleira inteira com amp, captura, IR e ajustes, em Documentos/Guitar Studio Pro/Pedaleiras | Pronto | Testes de salvar, ler, listar e excluir; salvar pela tela conferido (arquivo gerado com todos os ajustes) |
| Afinador cromático (corta a saída enquanto está ligado) | Pronto | Testes com as 6 cordas (erro máximo 0,13 cent), cordas desafinadas (dentro de 1 cent), silêncio e ruído não mostram nota, saída mutada |
| Gravação multipista (até 8 faixas): cada take guarda a guitarra limpa (DI) e o som com amp e pedais, em WAV 24 bits | Pronto | Testes: DI igual à entrada, som igual à saída do amp, nenhuma amostra perdida. Precisa do seu teste com interface real |
| Compensação de latência: a faixa gravada fica alinhada com o que você ouvia | Pronto | Teste com latência de 100 amostras: o take toca exatamente na amostra certa. Usa a latência que o driver informa |
| Mixer por faixa: volume, pan, mudo, solo; armar faixa para regravar por cima (o take antigo continua salvo) | Pronto | Testes de volume (-6 dB), pan, solo, mudo e regravação |
| Reamp: a gravação limpa passa pelo amp e pedais atuais e vira o novo som da faixa (com 3 s a mais para a cauda de delay e reverb) | Pronto | Teste: novo som na posição exata, sem vazar a guitarra ao vivo; reamp cancelado no meio não altera a faixa |
| Música de referência para tocar junto (WAV, AIFF, FLAC, MP3, OGG), com volume e mudo | Pronto | Teste com arquivo em 44,1 kHz tocando numa sessão de 48 kHz: posição certa (erro de até 2 amostras) |
| Metrônomo no BPM do TAP (só no fone, não entra no mix) | Pronto | Teste: clique em cada tempo, tempo 1 mais forte, fora do mix exportado |
| Exportar mix em WAV estéreo 24 bits | Pronto | Teste comparando o arquivo com a reprodução; exportado também pela tela |
| Projetos de gravação em Documentos/Guitar Studio Pro/Gravações (abre o último ao iniciar) | Pronto | Teste: fechar e reabrir o projeto mantém as faixas |
| Tela de gravação: formas de onda, régua de tempo, clique para posicionar, barra de espaço toca/pausa, R grava | Pronto | Conferida em capturas de tela com um projeto de exemplo. Tocar e gravar com áudio de verdade precisa do seu teste (esta máquina não tem interface de áudio) |
| Histórico de takes: regravar por cima ou fazer reamp guarda o take anterior; o botão **Takes** da faixa volta para qualquer take anterior (nenhum arquivo é apagado) | Pronto | Teste: gravar, regravar, reamp, voltar ao primeiro take (toca na posição e no volume certos), fechar e reabrir mantém tudo |
| Cada take guarda o timbre completo usado (pedais, amp, gabinete, captura, IR, EQ); **Takes → Carregar o timbre** põe esse som de volta na pedaleira | Pronto | Teste: o timbre salvo em cada take é o que estava em uso ao gravar ou fazer o reamp, e sobrevive ao reabrir. Carregar pela tela precisa do seu teste |
| Renomear projeto e apagar projeto (vai para a lixeira, dá para recuperar) | Pronto | Teste: renomear com o projeto tocando, nome repetido recusado, apagar move a pasta para a lixeira |
| Instaladores: **.dmg** no Mac e **Setup.exe** no Windows (menu Iniciar, atalho, desinstalador), mais versão portátil .zip | Pronto, sem assinatura | Gerados pelo CI. Ainda sem assinatura: o macOS pede "Abrir mesmo assim" e o Windows mostra o SmartScreen. O CI já assina sozinho quando os certificados forem cadastrados ([docs/ASSINATURA.md](docs/ASSINATURA.md)). Instalar no seu Mac e Windows precisa do seu teste |
| Controle por **MIDI**: botão direito em qualquer knob, pedal ou LED de módulo → "Aprender MIDI"; janela **MIDI** com entradas, canal, comandos (TAP, afinador, próxima/anterior pedaleira, tocar/parar, gravar) e lista de mapeamentos | Pronto | Testes: Learn, knob de 0 a 127 seguindo a faixa do parâmetro (inclusive logarítmica e seletores), footswitch momentâneo (liga/desliga a cada pisada) e de trava (127 liga, 0 desliga) detectados sozinhos, comandos, notas, filtro de canal, Program Change e salvar. Conferido no app com mensagens MIDI simuladas. Precisa do seu teste com um controlador real |
| **Program Change** troca de pedaleira: PC 1 carrega a 1ª pedaleira salva (ordem alfabética), PC 2 a 2ª... | Pronto | Teste automático e conferido no app |
| Janela **Latência** (aba Gravação): mostra o atraso entre tocar e ouvir, com dicas (ASIO, buffer); **Medir com cabo** mede o atraso real da interface para alinhar as gravações; ajuste fino em ms | Pronto | Testes: medição exata com atrasos de 556 a 16256 amostras, com polaridade invertida, sinal fraco e passando por filtro; sem cabo, clipando ou com ruído dá erro claro. A cadeia de pedais e amp soma só 0,3 a 0,5 ms (teste). Precisa do seu teste com a interface |
| Edição tipo DAW na aba Gravação: **cortar** no cursor (tecla S ou botão direito → "Cortar aqui"), **arrastar** trechos, **aparar** pelas bordas, **apagar trecho**, **Desfazer / Refazer** (Ctrl+Z / Ctrl+Shift+Z), zoom (+ / −, Ctrl + roda) com barra de rolagem | Pronto | Testes: cortar não muda o som, mover e aparar tocam no lugar certo amostra por amostra, trecho movido por cima corta o de baixo, aparar não passa do fim da gravação, desfazer/refazer, fechar e reabrir mantém tudo. Projetos antigos (0.6) abrem normalmente. Conferido no app |
| **Gravar a partir de onde errou** (punch-in): arme a faixa (●), clique no ponto e aperte Gravar. A música começa antes (**pré-roll** de 1, 2 ou 4 s) e só o trecho a partir do ponto é substituído; a versão anterior fica em **Takes** | Pronto | Testes: o take antigo toca durante o pré-roll, a nota nova entra exatamente no ponto (com compensação de latência), o resto da faixa fica intacto, parar no pré-roll não muda nada, reamp de faixa editada mantém cada trecho no lugar. Precisa do seu teste com a interface |
| **Tom da música de referência** (transpose): de −12 a +12 semitons, sem mudar o andamento. A versão no tom novo é preparada uma vez (alguns segundos) e fica salva no projeto | Pronto | Testes: com +2, −1, +7, −12 e +12 semitons o tom sai com erro abaixo de 5 cents, as notas ficam no mesmo lugar (menos de 1 ms), volume e estéreo iguais; MP3 também; cancelar não deixa arquivo pela metade; reabrir o projeto mantém o tom. Conferido no app |
| **Arrastar e soltar** uma música (WAV, MP3, FLAC, AIFF, OGG; M4A no Mac e no Windows) em qualquer lugar da aba Gravação para usá-la como referência | Pronto | MP3 agora é aceito em todos os sistemas (teste). Soltar o arquivo precisa do seu teste no Mac e no Windows |
| **Masterização automática ao exportar** (caixa **Masterizar**, ligada por padrão): EQ de limpeza (corte abaixo de 30 Hz, menos embolado em 250 Hz, mais brilho em 10 kHz), compressão suave que se ajusta à música e limitador. Entrega no volume das plataformas: **−14 LUFS** com pico abaixo de **−1 dBTP**. Não é "IA": são regras fixas de masterização, medidas como o padrão EBU R128 | Pronto | Testes: medidor confere com os sinais oficiais da EBU (erro abaixo de 0,1 LU em 44,1, 48 e 96 kHz); mixagens a −28, −18 e −9 LUFS saem a −14,0 LUFS com pico −1,3 dBTP, e a introdução baixa continua mais baixa; mixagem só de batidas não é esmagada (para no limite e avisa); silêncio fica como está. Conferido no app e medido com o ffmpeg: −14,1 LUFS, pico −1,3 dBTP |
| **Plugin VST3 / AU** com a pedaleira (sem a aba de gravação): todos os controles como parâmetros de automação (97), estado salvo no projeto da DAW, BPM da DAW para delays e modulações, as mesmas pedaleiras do app, MIDI Learn e Program Change pela trilha, afinador, biblioteca de capturas, janela redimensionável. Vem nos mesmos instaladores (Setup.exe e .dmg) | Pronto, sem assinatura | Testes automáticos: parâmetros, áudio mono/estéreo e blocos maiores que o anunciado, automação nos dois sentidos, salvar/restaurar o projeto (inclusive com a DAW parada), BPM da DAW, MIDI pela trilha, pedaleiras do app. O VST3 foi carregado num host de teste (áudio, estado e tela conferidos). O AU passa pelo `auval` da Apple no CI. Precisa do seu teste na sua DAW |

## Baixar e instalar

Cada alteração no código gera automaticamente as versões para Mac e Windows. Veja [docs/INSTALACAO.md](docs/INSTALACAO.md).

## Compilar no MacBook

```bash
xcode-select --install          # ferramentas da Apple (uma vez)
brew install cmake               # se ainda não tiver
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j 8
ctest --test-dir build -C Release --output-on-failure
open "build/src/app/GuitarStudioPro_artefacts/Release/Guitar Studio Pro.app"
```

A primeira configuração baixa JUCE, NeuralAmpModelerCore e RTNeural (alguns minutos).

## Estrutura

```
src/core/      motor compartilhado Mac/Windows (sem código específico de plataforma)
  captures/    leitura de NAM e AIDA-X
  dsp/         gate, EQ, conversor de taxa
  engine/      cadeia de sinal e troca de capturas em tempo real
src/app/       aplicativo (interface JUCE)
src/plugin/    plugin VST3 / AU (reaproveita o motor e a pedaleira do app)
tests/         testes automáticos (rodam no Mac e no Windows a cada build)
tools/         verificações independentes
docs/          instalação, arquitetura e licenças
```

Mais detalhes em [docs/ARQUITETURA.md](docs/ARQUITETURA.md) e [docs/LICENCAS.md](docs/LICENCAS.md).
