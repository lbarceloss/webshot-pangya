#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <objidl.h>   
#include <ole2.h>     
#include <gdiplus.h>
#include <string>
#include <vector>
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdint>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "gdiplus.lib")

static std::string g_host = "127.0.0.1";
static int         g_port = 4573;
static std::string g_id   = "4484";
static std::string g_nick = "Player";

static std::atomic<bool> g_running{ true };
static std::atomic<bool> g_send{ true };        
static std::atomic<int>  g_intervalMs{ 500 };   
static std::atomic<int>  g_method{ 0 };         
static SOCKET            g_sock = INVALID_SOCKET;

static ULONG_PTR g_gdiplusToken = 0;

// logiznho padrao
static void logf(const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    OutputDebugStringA("\n");
}

// base 64 so para garantir
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static std::string base64(const uint8_t* d, size_t n) {
    std::string out; out.reserve(((n + 2) / 3) * 4);
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        uint32_t v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2];
        out += B64[(v >> 18) & 63]; out += B64[(v >> 12) & 63];
        out += B64[(v >> 6) & 63];  out += B64[v & 63];
    }
    if (i < n) {
        uint32_t v = d[i] << 16;
        if (i + 1 < n) v |= d[i + 1] << 8;
        out += B64[(v >> 18) & 63];
        out += B64[(v >> 12) & 63];
        out += (i + 1 < n) ? B64[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

static void trim(std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    s = (a == std::string::npos) ? "" : s.substr(a, b - a + 1);
}
static void loadConfig() {
    char path[MAX_PATH];
    HMODULE hm = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCSTR)&loadConfig, &hm);
    GetModuleFileNameA(hm, path, MAX_PATH);
    std::string p(path);
    size_t slash = p.find_last_of("\\/");
    std::string ini = (slash == std::string::npos ? "" : p.substr(0, slash + 1)) + "webshot.ini";
    FILE* f = fopen(ini.c_str(), "r");
    if (!f) { logf("[webshot] sem webshot.ini, usando defaults"); return; }
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line); trim(s);
        if (s.empty() || s[0] == '#' || s[0] == ';') continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = s.substr(0, eq), v = s.substr(eq + 1);
        trim(k); trim(v);
        if (k == "host") g_host = v;
        else if (k == "port") g_port = atoi(v.c_str());
        else if (k == "id") g_id = v;
        else if (k == "nick") g_nick = v;
    }
    fclose(f);
    logf("[webshot] config: host=%s port=%d id=%s nick=%s", g_host.c_str(), g_port, g_id.c_str(), g_nick.c_str());
}

// handshake minimo + frames (client->server SEMPRE mascarado; server->client sem mascara)
static bool sendAll(SOCKET s, const char* p, int n) {
    while (n > 0) {
        int k = send(s, p, n, 0);
        if (k <= 0) return false;
        p += k; n -= k;
    }
    return true;
}
static bool wsConnect() {
    struct addrinfo hints{}, * res = nullptr;
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    char portStr[16]; sprintf(portStr, "%d", g_port);
    if (getaddrinfo(g_host.c_str(), portStr, &hints, &res) != 0 || !res) return false;
    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) { freeaddrinfo(res); return false; }
    if (connect(s, res->ai_addr, (int)res->ai_addrlen) != 0) { closesocket(s); freeaddrinfo(res); return false; }
    freeaddrinfo(res);

    // chave aleatoria
    uint8_t key[16]; for (int i = 0; i < 16; i++) key[i] = (uint8_t)(rand() & 0xff);
    std::string secKey = base64(key, 16);
    char req[512];
    int n = sprintf(req,
        "GET / HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n",
        g_host.c_str(), g_port, secKey.c_str());
    if (!sendAll(s, req, n)) { closesocket(s); return false; }

    // le a resposta
    std::string resp; char c;
    while (resp.find("\r\n\r\n") == std::string::npos) {
        int k = recv(s, &c, 1, 0);
        if (k <= 0) { closesocket(s); return false; }
        resp += c;
        if (resp.size() > 4096) break;
    }
    if (resp.find(" 101 ") == std::string::npos) { logf("[webshot] handshake falhou: %.60s", resp.c_str()); closesocket(s); return false; }
    g_sock = s;
    logf("[webshot] WebSocket conectado em ws://%s:%d", g_host.c_str(), g_port);
    return true;
}

static bool wsSendText(const std::string& payload) {
    if (g_sock == INVALID_SOCKET) return false;
    std::vector<uint8_t> f;
    f.push_back(0x81); 
    size_t len = payload.size();
    uint8_t mask = 0x80;
    if (len < 126) {
        f.push_back(mask | (uint8_t)len);
    } else if (len <= 0xFFFF) {
        f.push_back(mask | 126);
        f.push_back((len >> 8) & 0xFF); f.push_back(len & 0xFF);
    } else {
        f.push_back(mask | 127);
        for (int i = 7; i >= 0; i--) f.push_back((uint8_t)((uint64_t)len >> (i * 8)) & 0xFF);
    }
    uint8_t mk[4]; for (int i = 0; i < 4; i++) mk[i] = (uint8_t)(rand() & 0xff);
    f.insert(f.end(), mk, mk + 4);
    size_t hdr = f.size();
    f.resize(hdr + len);
    for (size_t i = 0; i < len; i++) f[hdr + i] = (uint8_t)payload[i] ^ mk[i & 3];
    return sendAll(g_sock, (const char*)f.data(), (int)f.size());
}

// le UM frame de texto do server
static bool recvExact(SOCKET s, uint8_t* p, int n) {
    while (n > 0) { int k = recv(s, (char*)p, n, 0); if (k <= 0) return false; p += k; n -= k; }
    return true;
}
static std::string wsRecvText() {
    uint8_t h[2];
    if (!recvExact(g_sock, h, 2)) return std::string("\x01CLOSE");
    uint8_t opcode = h[0] & 0x0F;
    bool masked = (h[1] & 0x80) != 0;
    uint64_t len = h[1] & 0x7F;
    if (len == 126) { uint8_t e[2]; if (!recvExact(g_sock, e, 2)) return ""; len = (e[0] << 8) | e[1]; }
    else if (len == 127) { uint8_t e[8]; if (!recvExact(g_sock, e, 8)) return ""; len = 0; for (int i = 0; i < 8; i++) len = (len << 8) | e[i]; }
    uint8_t mk[4] = { 0,0,0,0 };
    if (masked && !recvExact(g_sock, mk, 4)) return "";
    std::string payload; payload.resize((size_t)len);
    if (len && !recvExact(g_sock, (uint8_t*)&payload[0], (int)len)) return "";
    if (masked) for (size_t i = 0; i < payload.size(); i++) payload[i] ^= mk[i & 3];
    if (opcode == 0x8) return std::string("\x01CLOSE");
    if (opcode == 0x9) { /* ping -> ignora (poderia mandar pong) */ return std::string("\x01PING"); }
    return payload;
}

// aqui e que captura a TELA-SENA o cara morreu porra porra silvio santos morreu apra de zuar FDP
static HWND findGameWindow() {
    struct EnumData { DWORD pid; HWND best; RECT bestRect; } ed{ GetCurrentProcessId(), nullptr, {} };
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* e = (EnumData*)lp;
        DWORD pid = 0; GetWindowThreadProcessId(hwnd, &pid);
        if (pid != e->pid) return TRUE;
        if (!IsWindowVisible(hwnd)) return TRUE;
        if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE; // so top-level
        RECT r; GetClientRect(hwnd, &r);
        int w = r.right - r.left, h = r.bottom - r.top;
        if (w < 200 || h < 150) return TRUE;
        int bw = e->bestRect.right - e->bestRect.left, bh = e->bestRect.bottom - e->bestRect.top;
        if (!e->best || (long)w * h > (long)bw * bh) { e->best = hwnd; e->bestRect = r; }
        return TRUE;
        }, (LPARAM)&ed);
    return ed.best;
}

static int getJpegEncoderClsid(CLSID* clsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<uint8_t> buf(size);
    auto* info = (Gdiplus::ImageCodecInfo*)buf.data();
    Gdiplus::GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; i++)
        if (wcscmp(info[i].MimeType, L"image/jpeg") == 0) { *clsid = info[i].Clsid; return (int)i; }
    return -1;
}


static bool captureJpeg(HWND hwnd, int quality, int targetW, std::vector<uint8_t>& out) {
    RECT wr; GetWindowRect(hwnd, &wr);
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    if (w <= 0 || h <= 0) return false;

    HDC hdcWin = GetWindowDC(hwnd);            
    HDC hdcMem = CreateCompatibleDC(hdcWin);
    HBITMAP hbm = CreateCompatibleBitmap(hdcWin, w, h);
    HGDIOBJ old = SelectObject(hdcMem, hbm);

    BOOL ok = FALSE;
    if (g_method.load() == 0) {
        ok = PrintWindow(hwnd, hdcMem, 2);
    }
    if (!ok) {
        ok = BitBlt(hdcMem, 0, 0, w, h, hdcWin, 0, 0, SRCCOPY);
    }

    bool result = false;
    if (ok) {
        CLSID clsid;
        if (getJpegEncoderClsid(&clsid) >= 0) {
            // reescala p/ targetW (mantendo proporcao) -> JPEG menor e mais rapido
            int tw = (targetW > 0 && targetW < w) ? targetW : w;
            int th = (tw == w) ? h : (int)((long long)h * tw / w);

            Gdiplus::Bitmap src(hbm, nullptr);
            Gdiplus::Bitmap dst(tw, th, PixelFormat24bppRGB);
            {
                Gdiplus::Graphics g(&dst);
                g.SetInterpolationMode(Gdiplus::InterpolationModeLowQuality); // rapido
                g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                g.DrawImage(&src, 0, 0, tw, th);
            }

            IStream* stream = nullptr;
            if (CreateStreamOnHGlobal(nullptr, TRUE, &stream) == S_OK) {
                Gdiplus::EncoderParameters ep; ep.Count = 1;
                ep.Parameter[0].Guid = Gdiplus::EncoderQuality;
                ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
                ep.Parameter[0].NumberOfValues = 1;
                ULONG q = (ULONG)quality; ep.Parameter[0].Value = &q;
                if (dst.Save(stream, &clsid, &ep) == Gdiplus::Ok) {
                    HGLOBAL hg = nullptr; GetHGlobalFromStream(stream, &hg);
                    SIZE_T sz = GlobalSize(hg);
                    void* ptr = GlobalLock(hg);
                    if (ptr && sz > 0) { out.assign((uint8_t*)ptr, (uint8_t*)ptr + sz); result = true; }
                    GlobalUnlock(hg);
                }
                stream->Release();
            }
        }
    }
    SelectObject(hdcMem, old);
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    ReleaseDC(hwnd, hdcWin);
    return result;
}

static void recvThread() {
    while (g_running.load() && g_sock != INVALID_SOCKET) {
        std::string m = wsRecvText();
        if (m.size() && m[0] == '\x01') { // controle interno
            if (m == std::string("\x01CLOSE")) { g_running.store(false); break; }
            continue; // PING etc
        }
        if (m.empty()) continue;
        if (m.find("\"CLOSE\"") != std::string::npos) { g_running.store(false); break; }
        if (m.find("\"TOGGLE-SEND\"") != std::string::npos) { g_send.store(!g_send.load()); logf("[webshot] send=%d", (int)g_send.load()); }
        else if (m.find("\"TOGGLE-CAPTURE\"") != std::string::npos) { g_method.store(g_method.load() ^ 1); logf("[webshot] method=%d", g_method.load()); }
        else if (m.find("\"RATE\"") != std::string::npos) {
            if (m.find("\"mini\"") != std::string::npos) g_intervalMs.store(1000);
            else if (m.find(":10") != std::string::npos) g_intervalMs.store(100);
            else if (m.find(":4") != std::string::npos) g_intervalMs.store(250);
            logf("[webshot] intervalo=%dms", g_intervalMs.load());
        }
    }
}

static std::string jsonEscape(const std::string& s) {
    std::string o; for (char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if ((unsigned char)c < 0x20) {} else o += c; } return o;
}

static DWORD WINAPI mainThread(LPVOID) {
    loadConfig();
    WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
    Gdiplus::GdiplusStartupInput gsi; Gdiplus::GdiplusStartup(&g_gdiplusToken, &gsi, nullptr);

    // tenta conectar (reconecta se cair)
    while (g_running.load()) {
        if (!wsConnect()) { Sleep(3000); continue; }

        std::string reg = "{\"type\":\"REGISTER\",\"id\":\"" + jsonEscape(g_id) + "\",\"nickname\":\"" + jsonEscape(g_nick) + "\"}";
        wsSendText(reg);

        std::thread rt(recvThread);

        HWND hwnd = nullptr;
        int missWin = 0;
        while (g_running.load() && g_sock != INVALID_SOCKET) {
            int interval = g_intervalMs.load();
            if (g_send.load()) {
                if (!hwnd || !IsWindow(hwnd)) hwnd = findGameWindow();
                if (hwnd) {
                    missWin = 0;
                    // mini (1000ms): leve | normal/focus4 (250-500ms): bom | focus10 (100ms): HD
                    // qualidade e resolucao subidas a pedido (mais nitidez, custa FPS/banda)
                    int quality = (interval >= 1000) ? 55 : (interval <= 100 ? 90 : 82);
                    int targetW = (interval >= 1000) ? 480 : (interval <= 100 ? 1152 : 854);
                    std::vector<uint8_t> jpg;
                    if (captureJpeg(hwnd, quality, targetW, jpg)) {
                        std::string b = base64(jpg.data(), jpg.size());
                        std::string msg = "{\"type\":\"FRAME\",\"id\":\"" + jsonEscape(g_id) +
                            "\",\"nickname\":\"" + jsonEscape(g_nick) + "\",\"frame\":\"" + b + "\"}";
                        if (!wsSendText(msg)) break; // socket morreu
                    }
                } else if (++missWin > 20) { /* janela sumiu ha muito tempo */ }
            }
            Sleep(interval);
        }

        if (g_sock != INVALID_SOCKET) { closesocket(g_sock); g_sock = INVALID_SOCKET; }
        if (rt.joinable()) rt.join();
        if (g_running.load()) Sleep(2000);
    }

    Gdiplus::GdiplusShutdown(g_gdiplusToken);
    WSACleanup();
    return 0;
}

BOOL APIENTRY DllMain(HMODULE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        CreateThread(nullptr, 0, mainThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running.store(false);
        if (g_sock != INVALID_SOCKET) { closesocket(g_sock); g_sock = INVALID_SOCKET; }
    }
    return TRUE;
}
