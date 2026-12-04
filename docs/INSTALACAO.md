# Instalação do Guitar Studio Pro (versão de teste)

## Onde baixar

1. Abra o repositório no GitHub e clique na aba **Actions**.
2. Clique na execução mais recente com o ícone verde de sucesso.
3. Em **Artifacts**, baixe:
   - **GuitarStudioPro-macOS**: dentro do .zip está o instalador `GuitarStudioPro-<versão>-macOS.dmg`;
   - **GuitarStudioPro-Windows**: dentro do .zip está o instalador `GuitarStudioPro-<versão>-Windows-Setup.exe`
     (e uma versão portátil, `...-Windows-portatil.zip`, que roda sem instalar).

## macOS

1. Abra o .dmg e arraste **Guitar Studio Pro** para **Aplicativos**.
2. Esta versão ainda não é assinada pela Apple. Na primeira vez:
   clique com o botão direito no app → **Abrir** → **Abrir**.
   Se o macOS bloquear, vá em **Ajustes do Sistema → Privacidade e Segurança** e clique em **Abrir Mesmo Assim**.
   Isso só é preciso uma vez (e de novo a cada versão nova).
3. Permita o acesso ao **Microfone** quando o macOS pedir (é assim que o app recebe o sinal da interface de áudio).

Funciona em Macs com Apple Silicon (M1 a M4 e posteriores) e Intel, macOS 11 ou mais novo.
Para atualizar, arraste a versão nova para Aplicativos e escolha **Substituir**: pedaleiras, capturas e gravações ficam onde estão.

## Windows

1. Abra o **...-Windows-Setup.exe**. Se aparecer o aviso do SmartScreen, clique em **Mais informações → Executar assim mesmo**
   (esta versão ainda não tem certificado de assinatura).
2. Siga o instalador. Ele coloca o app em *Arquivos de Programas*, cria o atalho no menu Iniciar
   (e na área de trabalho, se você marcar) e aparece em **Configurações → Aplicativos** para desinstalar.
3. Para atualizar, rode o instalador da versão nova por cima. Pedaleiras, capturas e gravações não são apagadas.
4. Para a menor latência, use o driver **ASIO** da sua interface de áudio.

## Plugin VST3 / AU (usar a pedaleira dentro da DAW)

Os mesmos instaladores trazem a pedaleira como plugin: **VST3** no Windows e no Mac, e **AU** no Mac
(Logic e GarageBand). É a tela da pedaleira (entrada, noise gate, pedais, amp, gabinete, EQ, saída,
biblioteca de capturas, afinador e MIDI) sem a aba de gravação: quem grava é a DAW.

**Windows:** no instalador, deixe marcada a opção **Plugin VST3**. Ele vai para
`C:\Program Files\Common Files\VST3` (ou `%LOCALAPPDATA%\Programs\Common\VST3` se você instalar
só para o seu usuário), que é onde as DAWs procuram. Na versão portátil, a pasta `Plugin VST3` tem o
`Guitar Studio Pro.vst3`: copie-o para uma dessas pastas.

**Mac:** no .dmg, abra a pasta **Plugins** e dê duplo clique em **Instalar plugins.command**
(na primeira vez: botão direito → **Abrir**). Ele copia o VST3 e o AU para a sua pasta
`~/Library/Audio/Plug-Ins` e tira a marca de "baixado da internet", que faria a DAW recusar o plugin.
Também dá para arrastar cada um para os atalhos **Pasta VST3** e **Pasta AU** (pede a senha do Mac).

Depois abra (ou reinicie) a DAW, faça ela procurar plugins novos se for preciso e insira
**Guitar Studio Pro** (fabricante MontsPlugin, categoria efeito/distorção) numa trilha com a guitarra.

Na DAW:

- **Automação:** todos os knobs, chaves e liga/desliga dos pedais aparecem como parâmetros
  ("Delay · TIME", "Amp · GAIN", "Reverb · Liga"...), para automatizar ou controlar pela DAW.
- **Projeto salvo:** o projeto da DAW guarda tudo: pedais, ordem, amp, captura, IR, EQ e mapeamentos MIDI.
  A captura e o IR são guardados pelo caminho do arquivo: se mudar o arquivo de lugar, carregue de novo.
- **BPM:** com **BPM da DAW** ligado (padrão), delays e modulações em TAP seguem o andamento do projeto.
  Desligue para usar o TAP ou digitar o BPM.
- **Pedaleiras:** são as mesmas do aplicativo (Documentos/Guitar Studio Pro/Pedaleiras): o que você salva num
  aparece no outro.
- **MIDI:** envie o controlador para a trilha do plugin (na DAW, a entrada MIDI da trilha). Botão direito num knob,
  pedal ou LED → **Aprender MIDI** funciona como no app, e Program Change troca de pedaleira.
  Na primeira vez o plugin copia os mapeamentos e a pasta de capturas do aplicativo.
- A janela pode ser redimensionada pelo canto de baixo; o tamanho fica lembrado.
- O afinador corta o som enquanto está ligado (e desliga sozinho ao fechar a janela do plugin).

## Primeiro uso

1. Clique em **Configurar áudio**, escolha sua interface, a taxa (48 kHz recomendado) e o buffer (64 ou 128).
2. No seletor ao lado, escolha a **entrada** onde a guitarra está ligada.
3. Clique em **Pasta...** na biblioteca e escolha a pasta onde estão suas capturas `.nam` e AIDA-X `.json`.
   Organize em subpastas, por exemplo `Capturas/Marshall/JCM800/`, e o app mostra "Marshall / JCM800".
4. Dê duplo clique em uma captura para carregá-la. Clique na estrela para favoritar.
5. Em **Gabinete IR**, carregue um IR (.wav) se a captura for só do amplificador (sem gabinete).

Dica: capturas de amplificador "full rig" já incluem o gabinete; nesse caso desligue o IR (LED verde do painel).

## Controlador MIDI

1. Conecte o controlador (USB ou interface MIDI) antes de abrir o app. Ele é reconhecido sozinho; o botão **MIDI** pisca quando chega uma mensagem.
2. Para mapear um knob, um pedal (liga/desliga) ou o LED de um módulo (gate, amp, gabinete): clique nele com o **botão direito** → **Aprender MIDI...** e mexa no knob, pedal de expressão ou footswitch do controlador.
3. Na janela **MIDI** você escolhe as entradas e o canal, mapeia comandos (TAP, afinador, próxima/anterior pedaleira, tocar/parar e gravar) e vê ou remove os mapeamentos.
4. **Program Change** troca de pedaleira: PC 1 = 1ª pedaleira salva em ordem alfabética, PC 2 = 2ª... Dica: dê nomes como "01 Base", "02 Solo".
5. Footswitches momentâneos (mandam 127 ao pisar e 0 ao soltar) e de trava (mandam 127 numa pisada e 0 na outra) funcionam: o app descobre o tipo quando você aprende.

