# Ghost · Live Monitor (PangYa Stream Monitor)

Sistema de **espectador ao vivo** pro PangYa: o GM vê a tela dos players em tempo real
numa página web. Reconstrução do "Stream Monitor" (o `stream_monitor.php` original só
tinha o front; aqui está o sistema **completo e funcional**).

```
   [Cliente PangYa]                  [Relay Node]                [GM no navegador]
   pangya_webshot.dll  --frames-->   relay/server.js  --frames--> Ghost Live Monitor
   (captura a tela)     <-comandos--  (porta 4573)     <-comandos-- (foco/toggle/pausa)
```

- **Cliente**: DLL injetada no `ProjectG.exe` que captura a janela (PrintWindow/BitBlt),
  encoda JPEG (GDI+) e manda por **WebSocket**.
- **Relay**: servidor Node (`ws`) que repassa os frames pros viewers e roteia os comandos
  do GM de volta pro cliente certo.
- **Viewer**: página web (WebSocket) que mostra o mosaico ao vivo + foco.

---

## 📁 Estrutura da pasta

```
PangyaWebShot/
├─ README.md                 <- este guia
│
├─ pangya_webshot.cpp        CLIENTE: código-fonte da DLL capturadora
├─ pangya_webshot.dll        CLIENTE: DLL pré-compilada (x86)  <-- é ESTA que se injeta
├─ webshot.ini               CLIENTE: config (host/port/id/nick) — fica ao lado da DLL
├─ build.bat                 CLIENTE: recompila a DLL (precisa do Visual Studio)
├─ host_test.c / build_test.bat   teste do WS sem o jogo (opcional)
│
├─ relay/                    RELAY (Node) + VIEWER web de teste
│  ├─ server.js              o servidor relay (protocolo documentado no topo)
│  ├─ test_viewer.html       viewer web estilo "Ghost" (servido em http://host:4573/)
│  ├─ test_capturer.js       capturador FALSO (testa o relay sem o jogo)
│  ├─ test_viewer.js         viewer CLI (testa o relay sem navegador)
│  ├─ package.json
│  └─ node_modules/          já inclui o 'ws' (roda sem `npm install`)
│
└─ viewer-php/
   └─ stream_monitor.php     viewer de PRODUÇÃO (do painel GM). Ver "Fase 3".
```

---

## ▶️ Como rodar (passo a passo)

### 1. Subir o relay
Precisa do **Node.js** instalado. O `node_modules` já vem junto, então:
```
cd relay
node server.js
```
Deve mostrar: `Viewer de teste: http://127.0.0.1:4573/`
(Config opcional por env: `WEBSHOT_PORT`, `WEBSHOT_HOST`.)

### 2. Configurar o cliente
Edite **`webshot.ini`** (fica na mesma pasta da DLL):
```
host=127.0.0.1      # onde o relay está ouvindo
port=4573
id=4484             # identificador único do stream (ex.: UID do player)
nick=Sexappeal      # nome que aparece no viewer
```

### 3. Injetar a DLL no jogo
Com o **ProjectG.exe aberto e logado**, injete `pangya_webshot.dll` no processo.
A injeção é um **LoadLibrary comum**, então qualquer injetor serve. Opções:
- **PangyaConsole** (nosso terminal): conecte e digite `webshot` — ele injeta a DLL
  do caminho padrão `C:\Users\lbarc\Desktop\PangyaWebShot\pangya_webshot.dll`
  (ou `webshot <caminho>`).
- Qualquer injetor de DLL (Process Hacker, Extreme Injector, etc.) mirando `ProjectG.exe`.

> A DLL lê o `webshot.ini` da **própria pasta** ao carregar. Ela captura a janela do
> jogo e começa a enviar frames automaticamente.

### 4. Ver ao vivo
Abra no navegador:
```
http://127.0.0.1:4573/
```
A tela do jogo aparece no mosaico **# Ao vivo**.

**Controles no viewer:** clique = focar · **ALT+clique** = alterna captura (DirectX/GDI) ·
**SHIFT+clique** = pausa/retoma o envio.

---

## 🧪 Testar sem o jogo (só o pipeline)
Em terminais separados, dentro de `relay/`:
```
node server.js                              # 1) relay
node test_capturer.js 4484 Sexappeal        # 2) capturador falso (JPEG 1x1)
```
Abra `http://127.0.0.1:4573/` — deve aparecer um "player" no mosaico.

---

## 🔧 Recompilar a DLL
Precisa do **Visual Studio** (build tools C++, x86). Ajuste o caminho do `vcvarsall.bat`
no topo do `build.bat` se sua versão do VS for diferente, e rode:
```
build.bat
```
Gera `pangya_webshot.dll` (x86). Logs da DLL saem no **DebugView** (Sysinternals),
prefixo `[webshot]`.

> ⚠️ Se o jogo estiver com a DLL injetada, o arquivo fica **travado** e o build falha —
> feche o `ProjectG.exe` antes de recompilar.

### Ajustar qualidade × FPS
No `pangya_webshot.cpp`, no laço principal:
```cpp
int quality = (interval >= 1000) ? 55 : (interval <= 100 ? 90 : 82);   // 1..100
int targetW = (interval >= 1000) ? 480 : (interval <= 100 ? 1152 : 854); // largura px
```
Menos `quality`/`targetW` = mais FPS, menos nitidez. E vice-versa.

---

## 🌐 Fase 3 — usar o viewer de produção (`stream_monitor.php`)
O `.php` original aponta pra um host fixo. Basta trocar 1 linha pra usar este relay:
```js
const HOST_WEBSHOT = 'superss.ga';   // troque pelo host do seu relay (ex.: 'localhost')
const PORT_WEBSHOT = 4573;
```
Serve o `.php` pelo seu painel GM (Apache/PHP) com o relay rodando e pronto.

---

## ❓ Problemas comuns
- **Tela preta no viewer**: ALT+clique na miniatura pra alternar pro modo BitBlt. Se
  continuar preta, a janela é DirectX puro → precisaria de hook de D3D Present (evolução futura).
- **Não conecta / não registra**: veja os logs `[webshot]` no DebugView. Confirme host/port
  do `webshot.ini` batendo com o relay, e o firewall liberando a porta 4573.
- **Reinjetei e não mudou**: o Windows não recarrega uma DLL já carregada. Feche e reabra
  o jogo antes de injetar de novo.

---

## 📡 Protocolo (resumo)
Documentação completa no cabeçalho de `relay/server.js`. Em resumo:
- **Cliente → relay**: `REGISTER {id,nickname}`, `FRAME {id,nickname,frame(base64)}`
- **Relay → viewer**: `{id,nickname,frame,type:0}` (frame) / `{id,type:3,close:true}` (saiu)
- **Viewer → relay**: `FOCUS-4/10`, `MINI-FRAME`, `TOGGLE-SEND-FRAMES`, `TOGGLE-CAPTURE`, `CLOSE`
- **Relay → cliente**: `RATE {value:4|10|"mini"}`, `TOGGLE-SEND`, `TOGGLE-CAPTURE`, `CLOSE`
