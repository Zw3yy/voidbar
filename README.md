<p align="center">
  <img src="docs/icone.png" width="96" alt="Ícone do VoidBar">
</p>

<h1 align="center">VoidBar</h1>

<p align="center">
  Uma barra de tarefas para Windows 10 e 11 com widgets, escrita em C++ e Win32 puro.<br>
  Leve de verdade: cerca de 5 a 7 MB de RAM e nenhum framework.
</p>

<!-- Troque pelas imagens do site: docs/barra.png, docs/widgets.png ... -->
<p align="center">
  <img src="docs/barra.png" alt="A barra do VoidBar" width="100%">
</p>

## Recursos

- **Barra de tarefas completa:** programas fixados, janelas agrupadas por programa, prévia das janelas ao passar o mouse (com × para fechar) e arrastar para reorganizar.
- **Apps da Store e da web:** podem ser fixados, e cada app web instalado pelo navegador (Chrome, Edge, Brave...) tem o seu próprio botão.
- **Avisos nos botões:** o botão pisca em laranja quando o programa pede atenção e mostra o progresso de downloads e cópias.
- **Menu "mais":** com janelas demais, as que não cabem vão para um menu e nunca cobrem os widgets.
- **Vários monitores:** uma barra por monitor, cada uma com as janelas do seu monitor e com a escala (DPI) certa de cada tela.
- **Bandeja própria:** os ícones da bandeja do Windows num painel da barra.
- **Widgets:** CPU e RAM (com gráfico dos últimos 60 s e os programas que mais usam), volume, cronômetro, timer, alarme, bateria, rede (download e upload) e mídia.
- **Mídia:** Spotify, YouTube no navegador e qualquer player que use os controles de mídia do Windows, com anterior, tocar/pausar e próxima.
- **Letra da música:** clique no nome da música para ver a letra sincronizada, que acompanha a música. A letra vem do LRCLIB, que recebe o título, o artista, o álbum e a duração da música; dá para desligar em **Configurações › Geral**.
- **Idiomas:** português, inglês e espanhol. Segue o idioma do Windows, ou escolha em **Configurações › Geral**.
- **Aparência:** transparência com o papel de parede desfocado, cor, tamanho, posição (topo ou rodapé) e animações.

## Atalhos

| Ação | O que faz |
| --- | --- |
| `Ctrl+Alt+B` | Pausa ou liga a barra (devolve a barra do Windows) |
| Botão do meio num programa | Abre uma nova janela |
| Botão direito num programa | Tarefas e arquivos recentes do programa, fixar, desafixar ou fechar |
| Botão direito na barra | Configurações, Gerenciador de Tarefas e sair |
| Rolar sobre o volume | Ajusta o som |
| Clique no nome da música | Mostra a letra |

## Baixar

Baixe o `Voidbar.exe` mais recente na página de [Releases](https://github.com/Zw3yy/voidbar/releases/latest). Não precisa instalar: é só abrir.
Para iniciar com o Windows, ative a opção em **Configurações › Geral**.

## Compilar

Precisa do [MinGW-w64](https://www.mingw-w64.org/) (g++ e windres no `PATH`). Uma forma simples de instalar é pelo [MSYS2](https://www.msys2.org/):

```
pacman -S mingw-w64-ucrt-x86_64-gcc
```

Depois, baixe o código ([zip](https://github.com/Zw3yy/voidbar/archive/refs/heads/main.zip) ou `git clone https://github.com/Zw3yy/voidbar.git`) e, na pasta do projeto, rode:

```
compilar.bat
```

Ele compila o `Voidbar.exe`, fecha o VoidBar se estiver aberto e abre a versão nova. Se a compilação falhar, a barra aberta continua funcionando. O comando usado é:

```
windres voidbar.rc -o voidbar_res.o
g++ -c -x c++ nul -o default-manifest.o
g++ -B. -std=c++17 -Os -s -municode -mwindows -DUNICODE -D_UNICODE voidbar.cpp voidbar_res.o -o Voidbar.exe -static ^
    -ldwmapi -lcomdlg32 -lcomctl32 -lshell32 -lole32 -luuid -lpsapi -lgdi32 -ladvapi32 -lgdiplus
```

## Como o código está organizado

O projeto é compilado como um arquivo só (`voidbar.cpp` inclui os outros):

| Arquivo | Conteúdo |
| --- | --- |
| `voidbar.cpp` | A barra: janelas, fixados, prévia, calendário, menus, monitores e DPI |
| `widgets.h` | Widgets de CPU e RAM e o desenho de todos os widgets |
| `extras.h` | Volume, cronômetro, timer, alarme, bateria, rede e mídia |
| `jumplist.h` | Tarefas e arquivos recentes no menu do botão direito |
| `lyrics.h` | Letra da música (busca no LRCLIB) |
| `version.h` | Número da versão (maior.menor.correção) |
| `lang.h` | Textos da interface em cada idioma |
| `glass.h` | Transparência com o papel de parede desfocado |
| `tray.h` | Bandeja de ícones própria |
| `settings.h` | Janela de configurações |

As configurações ficam em `HKEY_CURRENT_USER\Software\VoidBar` e os programas fixados em `%APPDATA%\VoidBar`.

### Por que é leve

- Sem framework: só a API do Windows, GDI e um pouco de GDI+.
- Nada roda à toa: o volume e a bateria chegam por aviso do Windows, a mídia é lida numa thread separada e os timers só existem quando algo precisa se mover.
- A letra só é buscada com o popup aberto, uma vez por música, e a biblioteca de rede só é carregada nessa hora.

## Adicionar um idioma

Todos os textos ficam em [`lang.h`](lang.h), compilados dentro do `.exe` (sem arquivos extras e sem gastar memória a mais). Para adicionar um idioma:

1. Em `LANGUAGES`, acrescente uma linha com o nome do idioma escrito nele mesmo e o código do Windows, por exemplo `X(L"Français", LANG_FRENCH)`.
2. Em `STRINGS`, acrescente a tradução como uma coluna nova no fim de **cada** linha, na mesma ordem de `LANGUAGES`.
3. Compile. Se faltar a tradução em alguma linha, o compilador acusa o erro na hora.

O idioma novo aparece sozinho em **Configurações › Geral** e é escolhido automaticamente quando é o idioma do Windows. Mande um pull request!

## Contribuir

Encontrou um bug ou tem uma ideia? Abra uma [issue](https://github.com/Zw3yy/voidbar/issues) ou um pull request. Para o código continuar leve, evite bibliotecas novas e timers que rodam o tempo todo.

## Créditos

- Letras: [LRCLIB](https://lrclib.net), um serviço gratuito e aberto de letras sincronizadas.
- Ícones da interface: fonte Segoe MDL2 Assets, que já vem com o Windows.

## Licença

[MIT](LICENSE)
